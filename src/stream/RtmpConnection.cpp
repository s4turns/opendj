/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "stream/RtmpConnection.h"
#include "stream/OwnedProcess.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include <cerrno>
 #include <csignal>
 #include <fcntl.h>
 #include <poll.h>
 #include <spawn.h>
 #include <sys/wait.h>
 #include <unistd.h>

 extern char** environ;
#endif

namespace opendj
{

namespace
{
    constexpr int connectTimeoutMs = 8000;   // ffmpeg starting a codec and a TLS handshake is slower than an Icecast socket
    // How long one write to ffmpeg's stdin pipe is allowed to sit before it
    // is treated as dead rather than merely slow. Measured directly: ffmpeg
    // pauses reading its own stdin for a few seconds at a time under real
    // CPU contention, most often right after it starts, since its first
    // keyframe and the RTMP handshake are competing for the same core as
    // whatever else the machine is doing. A short timeout here does not make
    // the pipe faster; it just turns an ordinary stall into a full
    // reconnect, which is far more expensive than the stall itself, since a
    // reconnect means killing ffmpeg and paying its startup cost all over
    // again. This is deliberately more patient than `IcecastConnection`'s
    // socket timeout for that reason.
    constexpr int sendTimeoutMs = 10000;
    constexpr int stopGraceMs = 4000;   // flushing an encoder is heavier than closing a socket

    /** Characters that would otherwise end the ffmpeg filter expression early
        or mean something else once they got there. Dropped rather than
        precisely escaped: a stream title is decoration, not data that has to
        survive intact, and the honest, simple answer for `:`, `'`, `\` and
        `%` inside a filtergraph is to keep them out rather than to get their
        escaping exactly right. */
    juce::String sanitiseForDrawtext (const juce::String& title)
    {
        auto cleaned = title;

        for (auto ch : { juce::juce_wchar (':'), juce::juce_wchar ('\''), juce::juce_wchar ('\\'),
                        juce::juce_wchar ('%'), juce::juce_wchar ('[') , juce::juce_wchar (']') })
            cleaned = cleaned.replaceCharacter (ch, ' ');

        cleaned = cleaned.trim();
        return cleaned.isEmpty() ? juce::String ("OpenDJ") : cleaned;
    }

    /** Probe the installed ffmpeg rather than assuming which encoders and
        filters it was built with. Homebrew's minimal build has libx264 but
        omits drawtext, so a title must be optional even with H.264 available. */
    bool ffmpegHasFeature (const juce::String& executable, const juce::StringArray& listOptions,
                           const juce::String& feature)
    {
        juce::ChildProcess probe;

        juce::StringArray command { executable, "-hide_banner" };
        command.addArray (listOptions);

        if (! probe.start (command, juce::ChildProcess::wantStdOut))
            return false;

        const auto output = probe.readAllProcessOutput();
        probe.waitForProcessToFinish (5000);
        return output.contains (feature);
    }

    /** The font `drawtext` should use, already escaped for a filtergraph, or
        empty to let ffmpeg find one itself. On Linux and macOS fontconfig does
        that. The Windows builds of ffmpeg carry fontconfig with no config file
        to read, and there `drawtext` without a font file does not fail
        cleanly: measured with ffmpeg 8.1.2, it prints "Cannot load default
        config file" and crashes. So Windows names a font it ships with. */
    juce::String titleFontFile()
    {
       #if JUCE_WINDOWS
        const auto fonts = juce::File (juce::SystemStats::getEnvironmentVariable ("WINDIR", "C:\\Windows"))
                               .getChildFile ("Fonts");

        for (const auto* name : { "segoeui.ttf", "arial.ttf" })
            if (const auto font = fonts.getChildFile (name); font.existsAsFile())
                return font.getFullPathName().replaceCharacter ('\\', '/').replace (":", "\\:");
       #endif

        return {};
    }

    /** Whether a title can be drawn at all. False only on a Windows machine
        missing both fonts above, where the title is left off rather than
        handing ffmpeg a filter it would crash on. */
    bool canDrawTitle (const juce::String& fontFile)
    {
       #if JUCE_WINDOWS
        return fontFile.isNotEmpty();
       #else
        juce::ignoreUnused (fontFile);
        return true;
       #endif
    }

}

//==============================================================================

juce::String RtmpSettings::fullUrl() const
{
    auto trimmedServer = server.trim();

    while (trimmedServer.endsWithChar ('/'))
        trimmedServer = trimmedServer.dropLastCharacters (1);

    auto key = streamKey.trim();

    while (key.startsWithChar ('/'))
        key = key.substring (1);

    return trimmedServer + "/" + key;
}

juce::String RtmpSettings::validate() const
{
    const auto trimmedServer = server.trim();

    if (trimmedServer.isEmpty())
        return "The server address is empty.";

    if (! trimmedServer.startsWithIgnoreCase ("rtmp://") && ! trimmedServer.startsWithIgnoreCase ("rtmps://"))
        return "The server address should start with rtmp:// or rtmps://.";

    if (streamKey.trim().isEmpty())
        return "The stream key is empty.";

    return {};
}

//==============================================================================

juce::StringArray buildFfmpegArguments (const RtmpSettings& settings, double sampleRate,
                                        const juce::String& videoSource, bool drawTitle,
                                        bool setInputQueues)
{
    juce::StringArray args;

    args.add ("-hide_banner");

    // "info", not "error": the line this connects on, `Output #0, flv, to
    // ...`, is printed at info level. Nothing above that is noisy enough to
    // be worth suppressing further.
    args.add ("-loglevel"); args.add ("info");
    args.add ("-nostdin");

    // The one-off lines "info" prints, `Output #0` among them, are what
    // `RtmpConnection::waitForConfirmation` watches for. The stderr pipe is
    // drained on every write for as long as the broadcast runs, so nothing
    // here can fill it; `-nostats` only turns off the periodic progress line
    // ("frame=... time=..."), which would otherwise crowd the real reason for
    // a failure out of the short tail kept for error messages.
    args.add ("-nostats");

    if (settings.liveVideo)
    {
        // The video track: frames this process pushes down a second pipe, as
        // raw RGB with no header, so the size and rate have to be declared
        // here since there is nothing in the stream to read them from.
        // Nothing paces this input either: `RtmpBroadcaster`'s video feeder
        // sends exactly `fps` frames a second of wall time, repeating the
        // last one when nothing new has been drawn, which is what keeps this
        // track's clock and the audio track's clock from drifting apart.
        //
        // Descriptor 3 rather than a second use of stdin, which is taken,
        // and rather than a named pipe on disk, which would need a path,
        // cleanup, and a race against a stale one from a crash. That is about
        // a FIFO in the filesystem and does not reach Windows, where a named
        // pipe is a kernel object with no presence in any directory and no
        // life after its last handle. Which is what the Windows half uses,
        // having no way to hand a child a descriptor of its choosing; it says
        // so where it makes one, and the name arrives here as videoSource.
        //
        // The same generous queue as the audio input, for the same reason
        // given below it: two pipe inputs each block their reader thread,
        // and a queue that fills makes one input stall the other.
        if (setInputQueues)
        {
            args.add ("-thread_queue_size");
            args.add ("64");
        }

        args.add ("-f"); args.add ("rawvideo");
        args.add ("-pixel_format"); args.add ("rgb24");
        args.add ("-video_size");
        args.add (juce::String (settings.liveVideoWidth) + "x" + juce::String (settings.liveVideoHeight));
        args.add ("-framerate"); args.add (juce::String (settings.fps));
        args.add ("-i"); args.add (videoSource);
    }
    else
    {
        // The video track: a plain colour with the stream title drawn on it
        // by ffmpeg's own filters, looped forever from a single generated
        // frame. `-re` paces it to real time; nothing else here would, since
        // a colour source has no natural rate of its own the way the audio
        // pipe does.
        //
        // Two frames a second, not one: measured directly, one frame a
        // second combined with libx264's default lookahead meant the encoder
        // would not emit anything at all until around ten real seconds had
        // passed, since it waits for several frames of lookahead before the
        // first one comes out and each frame here takes a full second to
        // arrive. A picture that never changes does not need many frames a
        // second, but it needs enough that the encoder is not sitting there
        // waiting on real time for frames that carry no new information
        // anyway.
        juce::String videoFilter;
        videoFilter << "color=c=0x1a1a2e:s=" << settings.videoWidth << "x" << settings.videoHeight << ":r=2";

        if (const auto fontFile = titleFontFile(); drawTitle && canDrawTitle (fontFile))
        {
            videoFilter << ",drawtext=";

            if (fontFile.isNotEmpty())
                videoFilter << "fontfile='" << fontFile << "':";

            videoFilter << "text='" << sanitiseForDrawtext (settings.streamTitle) << "'"
                        << ":fontcolor=white:fontsize=36:x=(w-text_w)/2:y=(h-text_h)/2";
        }

        args.add ("-f"); args.add ("lavfi");
        args.add ("-re");
        args.add ("-i"); args.add (videoFilter);
    }

    // The audio track: raw interleaved 16-bit PCM on stdin, at whatever rate
    // the audio device is actually running. Nothing paces this input; the
    // writer feeding it already does, at the rate the audio thread hands over
    // blocks, which is what real time means here.
    args.add ("-f"); args.add ("s16le");
    args.add ("-ar"); args.add (juce::String ((int) sampleRate));
    args.add ("-ac"); args.add ("2");

    // ffmpeg's default queue between the thread reading an input and the
    // thread processing it holds only eight packets, a fraction of a second
    // of audio. With video arriving twice a second, that queue empties into
    // a muxer that only wants to advance that slowly, backs up, and then
    // stalls the read from stdin entirely until a video frame lets it drain,
    // which is what was actually behind the audio thread's FIFO overflowing:
    // ffmpeg's own stdin reads were the slow end, not this process's writes.
    // A much larger queue here decouples the two, the standard fix for
    // exactly this pairing of a fast audio input and a slow video one.
    //
    // Only until ffmpeg 9, which has no such option for an input and refuses
    // to start when it is given one.
    if (setInputQueues)
    {
        args.add ("-thread_queue_size");
        args.add ("4096");
    }

    // No probing. By default ffmpeg reads up to five seconds of an input
    // before it opens its outputs, and it prints `Output #0`, the line
    // `waitForConfirmation` waits for, only after that. The format, rate and
    // channel count are all given above, so there is nothing to find out.
    // Measured: given a quarter second of silence and a pipe left open, it
    // never connected at all; with probing off it connected in a third of a
    // second. In the app the audio device eventually supplies the five
    // seconds, so a broadcast only started slowly; a test that waits for
    // confirmation before sending more failed every time.
    args.add ("-analyzeduration"); args.add ("0");
    args.add ("-probesize"); args.add ("32");

    args.add ("-i"); args.add ("pipe:0");

    // No `-shortest`. It used to be here on the reasoning that it could only
    // help, but it never stopped ffmpeg (a looped colour source has no end to
    // compare against; `Process::stop` sends a signal instead), and in ffmpeg
    // 8 it does real harm: it holds every stream back until the others catch
    // up, and audio arriving ahead of a real-time video track means nothing
    // is encoded and the audio pipe stops being read. Measured with the
    // loopback test's own pattern, a quarter second, a pause, then eight
    // seconds at once: with it, no frames at all in ten seconds, until the
    // send timeout killed ffmpeg; without it, all eight seconds went through.
    // That was the loopback test's "stall".

    args.add ("-map"); args.add ("0:v");
    args.add ("-map"); args.add ("1:a");

    // The visuals are drawn at one size, and a broadcast may be set to
    // another, smaller for a slow upload say. ffmpeg scales them on the way
    // to the encoder, and only when it has to.
    if (settings.liveVideo
        && (settings.liveVideoWidth != settings.videoWidth || settings.liveVideoHeight != settings.videoHeight))
    {
        args.add ("-vf");
        args.add ("scale=" + juce::String (settings.videoWidth) + ":" + juce::String (settings.videoHeight));
    }

    args.add ("-c:v"); args.add ("libx264");
    args.add ("-preset"); args.add ("veryfast");
    args.add ("-pix_fmt"); args.add ("yuv420p");

    // No B-frames either way. Against the still card they buy nothing; against
    // live visuals they would buy a little compression, but every one is a
    // frame libx264 holds back before it can emit anything, and this whole
    // corner of the design is written to keep startup and glass-to-glass
    // delay short rather than to save a few kilobits.
    args.add ("-bf"); args.add ("0");

    if (settings.liveVideo)
    {
        // Real motion, so the encoder gets to do its job; `zerolatency`
        // turns off the frame lookahead that would otherwise add most of a
        // second before the first packet came out.
        args.add ("-tune"); args.add ("zerolatency");

        // A key frame every two seconds, which is what both YouTube and
        // Twitch ask for in their ingest guidelines and what lets a viewer
        // who joins mid-set see a picture within a couple of seconds.
        args.add ("-g"); args.add (juce::String (settings.fps * 2));
        args.add ("-keyint_min"); args.add (juce::String (settings.fps * 2));
    }
    else
    {
        // A still frame has nothing for motion estimation to do, and this
        // tuning says so rather than spending encoder time discovering it
        // every frame.
        args.add ("-tune"); args.add ("stillimage");

        // A key frame every two seconds of the 2 fps source, four frames.
        // The old fifty frames was twenty-five seconds, and YouTube rejects
        // anything over four ("Please use a keyframe frequency of four
        // seconds or less") and warns viewers of buffering. A still picture
        // makes the extra key frames nearly free.
        args.add ("-g"); args.add ("4");
    }

    // Key frames by timestamp as well as by count, so the interval YouTube
    // measures stays at two seconds even if frames arrive slower than the
    // nominal rate and a frame-counted GOP would stretch to many more.
    args.add ("-force_key_frames"); args.add ("expr:gte(t,n_forced*2)");

    args.add ("-b:v"); args.add (juce::String (settings.videoBitrateKbps) + "k");

    // Without a cap and a buffer, bitrate mode averages over the whole stream
    // and lets a burst of visualiser motion overshoot what the ingest wants,
    // while the quiet stretches starve; `zerolatency` has no lookahead to
    // smooth that. A buffer of two seconds at the target rate is constant
    // bitrate in the sense YouTube asks for, and gives the encoder room to
    // spend bits on the frames that need them. High profile is the one
    // every ingest decodes and it compresses better than the default.
    args.add ("-maxrate"); args.add (juce::String (settings.videoBitrateKbps) + "k");
    args.add ("-bufsize"); args.add (juce::String (settings.videoBitrateKbps * 2) + "k");
    args.add ("-profile:v"); args.add ("high");

    args.add ("-c:a"); args.add ("aac");
    args.add ("-b:a"); args.add (juce::String (settings.audioBitrateKbps) + "k");
    args.add ("-ar"); args.add ("44100");

    // A video frame every second is far rarer than an AAC frame (roughly
    // forty-three a second), and ffmpeg's muxer interleaves by holding
    // packets until it can write them in timestamp order across streams. The
    // default queue depth was not enough to bridge that gap: audio packets
    // backed up faster than a once-a-second video frame could clear them,
    // and once the queue is deep enough ffmpeg errors out rather than
    // stalling forever. This asks for a queue that can actually hold a
    // second's worth of audio.
    args.add ("-max_muxing_queue_size"); args.add ("1024");

    args.add ("-f"); args.add ("flv");
    args.add (settings.fullUrl());

    return args;
}

//==============================================================================
#if JUCE_WINDOWS

/** The Windows half: an anonymous pipe wired to the child's stdin via
    inheritable handles, and `CreateProcess` in place of `posix_spawn`. Same
    shape as the POSIX half below; only the operating system calls differ.
    Verified with the loopback test on Windows 11 and ffmpeg 8.1.2. ffmpeg's
    stderr goes to this process's own rather than a pipe, so confirmation is
    only "still running" here; see `stderrSawConnectSignal`. */
class RtmpConnection::Process
{
public:
    ~Process() { stop(); }

    bool start (const juce::String& executable, const juce::StringArray& arguments,
                bool withVideoPipe, juce::String& error)
    {
        // The video pipe, where there is one, was made by createVideoPipe
        // before these arguments were built, since ffmpeg is told its name in
        // them. Nothing about it is inherited: ffmpeg opens it by name.
        juce::ignoreUnused (withVideoPipe);

        SECURITY_ATTRIBUTES sa {};
        sa.nLength = sizeof (SECURITY_ATTRIBUTES);
        sa.bInheritHandle = TRUE;

        HANDLE stdinRead = nullptr, stdinWrite = nullptr;

        if (! CreatePipe (&stdinRead, &stdinWrite, &sa, 0))
        {
            error = "Could not create a pipe for ffmpeg.";
            return false;
        }

        // The write end is ours; the child must not inherit it, or its own
        // copy keeps the pipe open after we close ours and disconnect never
        // finishes.
        SetHandleInformation (stdinWrite, HANDLE_FLAG_INHERIT, 0);

        HANDLE stderrRead = nullptr, stderrWrite = nullptr;

        if (! CreatePipe (&stderrRead, &stderrWrite, &sa, 0))
        {
            CloseHandle (stdinRead);
            CloseHandle (stdinWrite);
            error = "Could not create a pipe for ffmpeg.";
            return false;
        }

        // Ours to read, the same way round as the stdin pipe above.
        SetHandleInformation (stderrRead, HANDLE_FLAG_INHERIT, 0);

        juce::String commandLine = "\"" + executable + "\"";

        for (const auto& arg : arguments)
            commandLine << " \"" << arg.replace ("\"", "\\\"") << "\"";

        STARTUPINFOW startInfo {};
        startInfo.cb = sizeof (STARTUPINFOW);
        startInfo.dwFlags = STARTF_USESTDHANDLES;
        startInfo.hStdInput = stdinRead;

        // ffmpeg says everything on stderr, and what it says is how a
        // broadcast is known to have connected, so that goes into a pipe of
        // its own. Its stdout carries nothing here and goes to NUL, which is
        // what the POSIX half does with /dev/null.
        auto* nul = CreateFileW (L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &sa, OPEN_EXISTING, 0, nullptr);

        startInfo.hStdOutput = nul != INVALID_HANDLE_VALUE ? nul : stderrWrite;
        startInfo.hStdError = stderrWrite;

        PROCESS_INFORMATION processInfo {};
        auto commandLineBuffer = commandLine.toUTF16();

        const auto launched = CreateProcessW (nullptr, const_cast<LPWSTR> (commandLineBuffer.getAddress()),
                                              nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                              nullptr, nullptr, &startInfo, &processInfo);

        CloseHandle (stdinRead);
        CloseHandle (stderrWrite);

        if (nul != INVALID_HANDLE_VALUE)
            CloseHandle (nul);

        if (! launched)
        {
            CloseHandle (stdinWrite);
            CloseHandle (stderrRead);
            error = "Could not start ffmpeg. Is it installed and on PATH?";
            return false;
        }

        processHandle = processInfo.hProcess;
        CloseHandle (processInfo.hThread);
        stdinHandle = stdinWrite;
        stderrHandle = stderrRead;

        // A thread of its own rather than the POSIX half's draining from
        // whoever happens to be writing. Windows has no poll over a pipe and
        // an anonymous one cannot be read without blocking, so the read that
        // would have been interleaved gets a thread instead. It matters for
        // the same reason: ffmpeg prints for as long as it runs, and once
        // nobody empties its stderr it blocks on that write and stops reading
        // the audio we are sending it -- two processes each waiting on the
        // other.
        stderrReader = std::thread ([this] { readStderr(); });

        return true;
    }

    bool isRunning() const
    {
        if (processHandle == nullptr)
            return false;

        DWORD exitCode = 0;
        return GetExitCodeProcess (processHandle, &exitCode) != 0 && exitCode == STILL_ACTIVE;
    }

    bool write (const void* data, size_t numBytes)
    {
        if (stdinHandle == nullptr)
            return false;

        auto* bytes = static_cast<const char*> (data);
        size_t remaining = numBytes;

        while (remaining > 0)
        {
            DWORD written = 0;

            if (! WriteFile (stdinHandle, bytes, (DWORD) remaining, &written, nullptr) || written == 0)
            {
                stop();
                return false;
            }

            bytes += written;
            remaining -= written;
        }

        return true;
    }

    /** The same test the POSIX half makes, and no longer "still running, so
        presumably connected": `Output #0` is what ffmpeg prints once it has
        opened its output URL, and until it appears a broadcast is not live
        however healthy the process looks. A target that refuses the
        connection used to be reported as live on Windows for exactly that
        reason. */
    bool stderrSawConnectSignal() const { return sawConnectSignal.load (std::memory_order_relaxed); }

    juce::String lastDiagnostic() const
    {
        const std::lock_guard<std::mutex> lock (stderrMutex);
        const auto lines = juce::StringArray::fromLines (recent);

        for (int i = lines.size() - 1; i >= 0; --i)
            if (lines[i].trim().isNotEmpty())
                return lines[i].trim();

        return {};
    }

    /** Makes the pipe ffmpeg reads raw frames from, and says how ffmpeg is to
        be told to open it. Called before the arguments are built, because the
        answer goes into them, and before the process starts, because the pipe
        has to be there by the time ffmpeg opens it.

        A named pipe, where POSIX hands the child a second descriptor.
        CreateProcess has no equivalent of posix_spawn's file actions, and the
        one alternative -- smuggling descriptors to the C runtime through the
        reserved block in STARTUPINFO -- has a layout that is undocumented and
        a runtime's own business. The name carries the process id and a counter
        so two broadcasts in one process cannot land on the same one.
    */
    bool createVideoPipe (juce::String& url, juce::String& error)
    {
        static std::atomic<int> nextPipe { 0 };

        const auto name = "\\\\.\\pipe\\opendj-video-"
                            + juce::String ((int) GetCurrentProcessId()) + "-"
                            + juce::String (nextPipe.fetch_add (1));

        SECURITY_ATTRIBUTES attributes {};
        attributes.nLength = sizeof (SECURITY_ATTRIBUTES);
        attributes.bInheritHandle = FALSE;

        videoHandle = CreateNamedPipeW (name.toWideCharPointer(),
                                        PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
                                        PIPE_TYPE_BYTE | PIPE_WAIT,
                                        1, videoPipeBytes, videoPipeBytes, 0, &attributes);

        if (videoHandle == INVALID_HANDLE_VALUE)
        {
            videoHandle = nullptr;
            error = "Could not create a pipe for ffmpeg's video.";
            return false;
        }

        url = name;
        return true;
    }

    bool writeVideo (const void* data, size_t numBytes)
    {
        if (videoHandle == nullptr)
            return false;

        // ffmpeg opens the pipe when it reaches that input, which is after it
        // has started and read its arguments, so waiting for it belongs at the
        // first frame rather than at startup.
        if (! videoConnected && ! connectVideo())
            return false;

        return writeHandle (videoHandle, data, numBytes);
    }

    bool hasVideoPipe() const noexcept { return videoHandle != nullptr; }

    /** Ends ffmpeg now and returns at once, without closing anything. Every
        write to it then fails, which is what frees a thread stuck in one:
        a stalled ffmpeg stops reading its stdin, and a blocked WriteFile has
        no other way out. Safe from any thread. */
    void terminate()
    {
        const std::lock_guard<std::mutex> lock (processMutex);

        if (processHandle != nullptr)
            TerminateProcess (processHandle, 1);
    }

    void stop()
    {
        if (videoHandle != nullptr)
        {
            // Disconnected before it is closed, so ffmpeg reaches the end of
            // its input rather than a handle that stopped answering.
            if (videoConnected)
                DisconnectNamedPipe (videoHandle);

            CloseHandle (videoHandle);
            videoHandle = nullptr;
            videoConnected = false;
        }

        if (videoEvent != nullptr)
        {
            CloseHandle (videoEvent);
            videoEvent = nullptr;
        }

        if (stdinHandle != nullptr)
        {
            CloseHandle (stdinHandle);
            stdinHandle = nullptr;
        }

        // The reader is sitting in ReadFile; cancelling it is what lets it
        // reach the end of readStderr so it can be joined. The handle is
        // closed after that, not before, because closing a handle another
        // thread is reading is its own kind of trouble.
        if (stderrHandle != nullptr)
            CancelIoEx (stderrHandle, nullptr);

        if (stderrReader.joinable())
            stderrReader.join();

        if (stderrHandle != nullptr)
        {
            CloseHandle (stderrHandle);
            stderrHandle = nullptr;
        }

        // Taken out from under the lock, so `terminate` either gets there
        // first or finds nothing, and never a handle that is being closed.
        HANDLE process = nullptr;

        {
            const std::lock_guard<std::mutex> lock (processMutex);
            process = processHandle;
            processHandle = nullptr;
        }

        if (process != nullptr)
        {
            WaitForSingleObject (process, (DWORD) stopGraceMs);

            DWORD exitCode = 0;

            if (GetExitCodeProcess (process, &exitCode) != 0 && exitCode == STILL_ACTIVE)
                TerminateProcess (process, 1);

            CloseHandle (process);
        }
    }

private:
    /** Waits for ffmpeg to open its end. Overlapped, because a broadcast whose
        ffmpeg never arrives has to give up rather than hold the feeder thread
        for good. */
    bool connectVideo()
    {
        if (videoEvent == nullptr)
        {
            videoEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);

            if (videoEvent == nullptr)
                return false;
        }

        OVERLAPPED overlapped {};
        overlapped.hEvent = videoEvent;
        ResetEvent (videoEvent);

        if (ConnectNamedPipe (videoHandle, &overlapped) != 0)
        {
            videoConnected = true;
            return true;
        }

        const auto reason = GetLastError();

        // Already there: it opened the pipe between the call above and this
        // line, which is the ordinary case rather than a rare one.
        if (reason == ERROR_PIPE_CONNECTED)
        {
            videoConnected = true;
            return true;
        }

        if (reason != ERROR_IO_PENDING)
            return false;

        if (WaitForSingleObject (videoEvent, (DWORD) sendTimeoutMs) != WAIT_OBJECT_0)
        {
            CancelIo (videoHandle);
            return false;
        }

        DWORD ignored = 0;

        if (GetOverlappedResult (videoHandle, &overlapped, &ignored, FALSE) == 0)
            return false;

        videoConnected = true;
        return true;
    }

    /** An overlapped write under one deadline for the whole thing, which is
        the discipline the POSIX side follows and for the same reason: a
        blocking write of more than a pipe's worth returns only once all of it
        has been read, so a plain WriteFile would leave the send deadline
        governing nothing, and a stalled ffmpeg would hold the feeder thread
        for as long as it liked. */
    bool writeHandle (HANDLE handle, const void* data, size_t numBytes)
    {
        auto* bytes = static_cast<const char*> (data);
        size_t remaining = numBytes;

        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) sendTimeoutMs;

        while (remaining > 0)
        {
            const auto now = juce::Time::getMillisecondCounter();

            if (now >= deadline)
            {
                stop();
                return false;
            }

            OVERLAPPED overlapped {};
            overlapped.hEvent = videoEvent;
            ResetEvent (videoEvent);

            DWORD written = 0;

            if (WriteFile (handle, bytes, (DWORD) remaining, &written, &overlapped) == 0)
            {
                if (GetLastError() != ERROR_IO_PENDING)
                {
                    stop();
                    return false;
                }

                if (WaitForSingleObject (videoEvent, deadline - now) != WAIT_OBJECT_0)
                {
                    CancelIo (handle);
                    stop();
                    return false;
                }

                if (GetOverlappedResult (handle, &overlapped, &written, FALSE) == 0)
                {
                    stop();
                    return false;
                }
            }

            if (written == 0)
            {
                stop();
                return false;
            }

            bytes += written;
            remaining -= written;
        }

        return true;
    }

    /** Reads ffmpeg's stderr until it ends, which is when ffmpeg exits or
        stop() cancels the read. Everything is kept, because the last line of
        it is what a failed broadcast is explained with. */
    void readStderr()
    {
        char buffer[1024];

        for (;;)
        {
            DWORD read = 0;

            if (ReadFile (stderrHandle, buffer, sizeof (buffer), &read, nullptr) == 0 || read == 0)
                return;

            const std::lock_guard<std::mutex> lock (stderrMutex);
            recent += juce::String::fromUTF8 (buffer, (int) read);

            // Latched rather than tested against the tail later, because what
            // ffmpeg prints after it would otherwise push it out of anything
            // bounded that was kept.
            if (recent.contains ("Output #0"))
                sawConnectSignal.store (true, std::memory_order_relaxed);
        }
    }

    /** Several frames' worth at 1080p, so a feeder that runs briefly early
        does not end up waiting on ffmpeg for want of somewhere to put them. */
    static constexpr DWORD videoPipeBytes = 8 * 1024 * 1024;

    HANDLE processHandle = nullptr;
    std::mutex processMutex;
    HANDLE stdinHandle = nullptr;
    HANDLE stderrHandle = nullptr;
    HANDLE videoHandle = nullptr;
    HANDLE videoEvent = nullptr;
    bool videoConnected = false;

    std::thread stderrReader;
    mutable std::mutex stderrMutex;
    juce::String recent;
    std::atomic<bool> sawConnectSignal { false };
};

#else

/** The POSIX half: `posix_spawn` rather than `fork`, because forking a
    process with JUCE's audio and message threads already running and then
    doing anything beyond `exec` in the child is asking for a deadlock on a
    lock some other thread held at the moment of the fork. `posix_spawn` does
    the fork-then-exec entirely inside the C library, off the record. */
class RtmpConnection::Process
{
public:
    ~Process() { stop(); }

    bool start (const juce::String& executable, const juce::StringArray& arguments,
                bool withVideoPipe, juce::String& error)
    {
        // Writing to a pipe nobody is reading from raises SIGPIPE, which
        // kills the whole application by default. Every process using pipes
        // has to opt out of that once; this is as good a place as any.
        static const bool sigpipeIgnored = [] { ::signal (SIGPIPE, SIG_IGN); return true; }();
        juce::ignoreUnused (sigpipeIgnored);

        int stdinPipe[2];
        int stderrPipe[2];
        int videoPipe[2] { -1, -1 };

        if (::pipe (stdinPipe) != 0)
        {
            error = "Could not create a pipe for ffmpeg.";
            return false;
        }

        if (::pipe (stderrPipe) != 0)
        {
            ::close (stdinPipe[0]); ::close (stdinPipe[1]);
            error = "Could not create a pipe for ffmpeg.";
            return false;
        }

        if (withVideoPipe && ::pipe (videoPipe) != 0)
        {
            ::close (stdinPipe[0]); ::close (stdinPipe[1]);
            ::close (stderrPipe[0]); ::close (stderrPipe[1]);
            error = "Could not create a pipe for ffmpeg.";
            return false;
        }

        std::vector<juce::String> argStorage;
        argStorage.push_back (executable);

        for (const auto& arg : arguments)
            argStorage.push_back (arg);

        std::vector<char*> argv;

        for (auto& arg : argStorage)
            argv.push_back (const_cast<char*> (arg.toRawUTF8()));

        argv.push_back (nullptr);

        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init (&actions);

        // The child's stdin is our end of the pipe it reads audio from; the
        // child's stderr is our end of the pipe we read its diagnostics from.
        posix_spawn_file_actions_adddup2 (&actions, stdinPipe[0], STDIN_FILENO);
        posix_spawn_file_actions_adddup2 (&actions, stderrPipe[1], STDERR_FILENO);
        posix_spawn_file_actions_addclose (&actions, stdinPipe[1]);
        posix_spawn_file_actions_addclose (&actions, stderrPipe[0]);

        // And descriptor 3 is where it reads video, if there is any. Last,
        // deliberately: the two pipes above were opened first and one of
        // them is very likely to be sitting on 3 in this process, and these
        // actions run in order in the child, so by the time 3 is overwritten
        // here whatever was on it has already been copied where it belongs.
        if (withVideoPipe)
        {
            posix_spawn_file_actions_adddup2 (&actions, videoPipe[0], 3);
            posix_spawn_file_actions_addclose (&actions, videoPipe[1]);
        }

        const auto devNull = ::open ("/dev/null", O_WRONLY);

        if (devNull >= 0)
            posix_spawn_file_actions_adddup2 (&actions, devNull, STDOUT_FILENO);

        pid_t spawnedPid = 0;
        const auto rc = ::posix_spawnp (&spawnedPid, executable.toRawUTF8(), &actions, nullptr, argv.data(), environ);

        posix_spawn_file_actions_destroy (&actions);
        ::close (stdinPipe[0]);
        ::close (stderrPipe[1]);

        if (withVideoPipe)
            ::close (videoPipe[0]);

        if (devNull >= 0)
            ::close (devNull);

        if (rc != 0)
        {
            ::close (stdinPipe[1]);
            ::close (stderrPipe[0]);

            if (withVideoPipe)
                ::close (videoPipe[1]);

            error = "Could not start ffmpeg. Is it installed and on PATH? (" + juce::String (::strerror (rc)) + ")";
            return false;
        }

        child.adopt (spawnedPid);
        stdinFd = stdinPipe[1];
        stderrFd = stderrPipe[0];
        videoFd = videoPipe[1];

        // Non-blocking, all three. The stderr pipe is drained a little at a
        // time from whichever thread happens to poll it, never waited on.
        // The two we write to are non-blocking for a less obvious reason: a
        // blocking write of more bytes than the pipe holds does not return
        // until every one of them has been read, whatever `poll` said a
        // moment earlier, and a video frame is many times the size of a
        // pipe. Left blocking, `writeTo`'s deadline governed nothing for
        // video, and a stalled ffmpeg held the feeder for as long as it
        // liked. Non-blocking, a write returns what fitted and the poll loop
        // does the rest, with the deadline actually checked in between.
        ::fcntl (stderrFd, F_SETFL, O_NONBLOCK);
        ::fcntl (stdinFd, F_SETFL, O_NONBLOCK);

        if (videoFd >= 0)
            ::fcntl (videoFd, F_SETFL, O_NONBLOCK);

        return true;
    }

    bool isRunning() { return child.isRunning(); }

    bool write (const void* data, size_t numBytes)      { return writeTo (stdinFd, data, numBytes); }
    /** Nothing to make here, unlike the Windows half: the descriptor ffmpeg
        reads video from is fixed and known before anything is opened, so the
        pipe itself is made in start() along with the other two. This only
        says what to call it in the arguments. */
    bool createVideoPipe (juce::String& url, juce::String&)
    {
        url = "pipe:3";
        return true;
    }

    bool writeVideo (const void* data, size_t numBytes) { return writeTo (videoFd, data, numBytes); }

    bool hasVideoPipe() const noexcept { return videoFd >= 0; }

    /** Asks ffmpeg to end and returns at once; see the Windows half. Its
        exit closes the pipes, which fails any write a thread is stuck in. */
    void terminate() { child.signal (SIGTERM); }

private:
    /** One routine for both pipes, because the discipline it follows -- a
        single deadline, stderr drained on every wait -- is what keeps either
        of them from deadlocking against ffmpeg, and it would be no less
        necessary written out twice. Two threads write two different pipes
        through here at once when video is live; they share nothing but the
        stderr drain, which is guarded. */
    bool writeTo (int fd, const void* data, size_t numBytes)
    {
        if (fd < 0)
            return false;

        auto* bytes = static_cast<const char*> (data);
        size_t remaining = numBytes;

        // One deadline for the whole write rather than one per poll, so an
        // ffmpeg that keeps printing but never reads its stdin still times out.
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) sendTimeoutMs;

        while (remaining > 0)
        {
            const auto now = juce::Time::getMillisecondCounter();

            if (now >= deadline)
            {
                stop();
                return false;
            }

            // Stderr is watched here as well as stdin, and drained whenever it
            // has anything. ffmpeg goes on printing warnings for as long as it
            // runs, and once nobody reads them its stderr pipe fills, it blocks
            // on that write and stops reading stdin, while this waits for it to
            // read stdin: two idle processes, each waiting on the other. That
            // was the loopback test's intermittent stall.
            pollfd fds[2] { { fd, POLLOUT, 0 }, { stderrFd, POLLIN, 0 } };
            const auto ready = ::poll (fds, 2, (int) (deadline - now));

            if (ready < 0)
            {
                if (errno == EINTR)
                    continue;

                stop();
                return false;
            }

            if ((fds[1].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
                drain();

            // Nothing writable yet. A pipe the child has closed reports an
            // error instead, and the write below turns that into a stop.
            if ((fds[0].revents & (POLLOUT | POLLERR | POLLHUP)) == 0)
                continue;

            const auto written = ::write (fd, bytes, remaining);

            if (written < 0)
            {
                // Full again between the poll and the write, which two
                // threads writing two pipes can arrange. Not an error; back
                // to the poll, whose deadline is still the one that counts.
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                    continue;

                stop();
                return false;
            }

            if (written == 0)
            {
                stop();
                return false;
            }

            bytes += written;
            remaining -= (size_t) written;
        }

        return true;
    }

public:
    /** Reads whatever ffmpeg has printed since the last call, without ever
        waiting for more of it, and keeps the tail of it for an error message.
        `Output #0` is what ffmpeg prints once it has opened its output URL,
        which for the `rtmp` and `rtmps` protocols happens only once the
        handshake has completed; that line is the closest thing to a
        confirmed connection this design has. */
    bool stderrSawConnectSignal()
    {
        drain();
        return sawConnectSignal;
    }

    juce::String lastDiagnostic()
    {
        drain();

        const auto lines = juce::StringArray::fromLines (recent);

        for (int i = lines.size() - 1; i >= 0; --i)
            if (lines[i].trim().isNotEmpty())
                return lines[i].trim();

        return {};
    }

    /** Either of the threads writing can come to this, and both at once. */
    void stop()
    {
        if (const auto fd = stdinFd.exchange (-1); fd >= 0)
            ::close (fd);

        if (const auto fd = videoFd.exchange (-1); fd >= 0)
            ::close (fd);

        // A closed stdin alone is not enough: the video track is a looped
        // colour source with no natural end, and `-shortest` turned out not to
        // stop ffmpeg when only the audio side runs out, measured directly
        // rather than assumed. SIGTERM is what actually reaches ffmpeg's own
        // signal handler, the same one a person hitting Ctrl+C gets, and it
        // flushes and closes the RTMP connection properly before exiting;
        // SIGKILL is only the fallback for a process that does not respond to
        // that at all.
        child.stop (std::chrono::milliseconds (stopGraceMs));

        const std::lock_guard<std::mutex> lock (stderrMutex);

        if (stderrFd >= 0)
        {
            ::close (stderrFd);
            stderrFd = -1;
        }
    }

private:
    void drain()
    {
        // `write` drains from the broadcast's writer thread while
        // `waitForConfirmation` and `lastDiagnostic` drain from whichever
        // thread is starting or reconnecting, so the pipe and the tail are
        // shared between threads and take turns.
        const std::lock_guard<std::mutex> lock (stderrMutex);

        if (stderrFd < 0)
            return;

        char buffer[1024];
        ssize_t read = 0;

        while ((read = ::read (stderrFd, buffer, sizeof (buffer))) > 0)
            recent += juce::String::fromUTF8 (buffer, (int) read);

        // End of file: ffmpeg has closed its stderr or exited. Closed here so
        // `write` stops polling a pipe that would report a hangup forever.
        if (read == 0)
        {
            ::close (stderrFd);
            stderrFd = -1;
        }

        // Noted before the tail is cut, not searched for afterwards: anything
        // ffmpeg prints after `Output #0` in the same read would otherwise
        // push the line out of the tail before anybody looked for it.
        if (! sawConnectSignal && recent.contains ("Output #0"))
            sawConnectSignal = true;

        // Kept short on purpose: this exists to say why a connection failed,
        // not to archive ffmpeg's console.
        constexpr int keepChars = 4096;

        if (recent.length() > keepChars)
            recent = recent.substring (recent.length() - keepChars);
    }

    OwnedProcess child;
    std::atomic<int> stdinFd { -1 };
    std::atomic<int> stderrFd { -1 };
    std::atomic<int> videoFd { -1 };
    juce::String recent;
    std::atomic<bool> sawConnectSignal { false };
    std::mutex stderrMutex;
};

#endif

//==============================================================================

RtmpConnection::RtmpConnection() = default;
RtmpConnection::~RtmpConnection() { disconnect(); }

juce::String RtmpConnection::findFfmpeg (juce::String& diagnostic)
{
    juce::StringArray candidates;

    if (const auto fromEnvironment = juce::SystemStats::getEnvironmentVariable ("OPENDJ_RTMP_FFMPEG", {});
        fromEnvironment.isNotEmpty())
        candidates.add (fromEnvironment);

   #if JUCE_WINDOWS
    candidates.add ("ffmpeg.exe");

    // Where installers put it, for when this process started before the
    // install and its PATH has not caught up: winget's shim and package
    // folder, then the usual manual, Chocolatey and Scoop spots.
    const auto env = [] (const char* name) { return juce::SystemStats::getEnvironmentVariable (name, {}); };

    if (const auto localAppData = env ("LOCALAPPDATA"); localAppData.isNotEmpty())
    {
        const juce::File winget (localAppData);
        candidates.add (winget.getChildFile ("Microsoft\\WinGet\\Links\\ffmpeg.exe").getFullPathName());

        for (const auto& found : winget.getChildFile ("Microsoft\\WinGet\\Packages")
                                     .findChildFiles (juce::File::findFiles, true, "ffmpeg.exe"))
            if (found.getFullPathName().containsIgnoreCase ("FFmpeg"))
                candidates.add (found.getFullPathName());
    }

    if (const auto programFiles = env ("ProgramFiles"); programFiles.isNotEmpty())
        candidates.add (juce::File (programFiles).getChildFile ("ffmpeg\\bin\\ffmpeg.exe").getFullPathName());

    candidates.add ("C:\\ffmpeg\\bin\\ffmpeg.exe");

    if (const auto programData = env ("ProgramData"); programData.isNotEmpty())
        candidates.add (juce::File (programData).getChildFile ("chocolatey\\bin\\ffmpeg.exe").getFullPathName());

    if (const auto profile = env ("USERPROFILE"); profile.isNotEmpty())
        candidates.add (juce::File (profile).getChildFile ("scoop\\shims\\ffmpeg.exe").getFullPathName());
   #else
    candidates.add ("/usr/local/bin/ffmpeg");
    candidates.add ("/opt/homebrew/bin/ffmpeg");
    candidates.add ("/usr/bin/ffmpeg");
    candidates.add ("ffmpeg");
   #endif

    auto sawAny = false;

    for (const auto& candidate : candidates)
    {
        // A bare name is left to PATH; anything else has to exist, since
        // posix_spawnp only falls back to a PATH search when the name it
        // is given contains no slash at all.
        if (candidate.containsChar (juce::File::getSeparatorChar())
            && ! juce::File (candidate).existsAsFile())
            continue;

        juce::ChildProcess versionCheck;

        if (! versionCheck.start (juce::StringArray { candidate, "-version" },
                                  juce::ChildProcess::wantStdOut))
            continue;

        versionCheck.waitForProcessToFinish (5000);
        sawAny = true;

        if (ffmpegHasFeature (candidate, { "-encoders" }, "libx264"))
            return candidate;
    }

    diagnostic = sawAny
        ? juce::String ("Found ffmpeg, but none of it can encode H.264 (no libx264 in any "
                        "copy on PATH or the usual install locations). Install a build that "
                        "can, or set OPENDJ_RTMP_FFMPEG to one that does.")
        : juce::String ("Could not find ffmpeg anywhere. Install it (scripts/setup-windows.ps1 does) "
                        "and restart OpenDJ, or set OPENDJ_RTMP_FFMPEG to its full path.");
    return {};
}

bool RtmpConnection::launch (const RtmpSettings& settings, double sampleRate, juce::String& error)
{
    disconnect();

    if (error = settings.validate(); error.isNotEmpty())
        return false;

    const auto ffmpegPath = findFfmpeg (error);

    if (ffmpegPath.isEmpty())
        return false;

    {
        const std::lock_guard<std::mutex> lock (processMutex);
        process = std::make_unique<Process>();
    }

    // Where ffmpeg is told to read frames from has to be settled before the
    // arguments are built, because it goes into them, and only the platform
    // half knows: a descriptor on POSIX, the name of a pipe on Windows.
    juce::String videoSource ("pipe:3");

    if (settings.liveVideo && ! process->createVideoPipe (videoSource, error))
    {
        disconnect();
        return false;
    }

    const auto drawTitle = ! settings.liveVideo && ffmpegHasFeature (ffmpegPath, { "-filters" }, " drawtext ");

    // ffmpeg 9 still lists an option by this name, but for an output, so it
    // takes the description to tell the two apart.
    const auto setInputQueues = ffmpegHasFeature (ffmpegPath, { "-h", "long" }, "queued packets from the demuxer");
    const auto args = buildFfmpegArguments (settings, sampleRate, videoSource, drawTitle, setInputQueues);

    if (! process->start (ffmpegPath, args, settings.liveVideo, error))
    {
        disconnect();
        return false;
    }

    // Not a confirmed connection, only a process that exists and a pipe it
    // will read from: see `waitForConfirmation`.
    connected.store (true, std::memory_order_relaxed);
    bytesSent.store (0, std::memory_order_relaxed);
    return true;
}

bool RtmpConnection::waitForConfirmation (juce::String& error)
{
    if (process == nullptr)
    {
        error = "ffmpeg was not started.";
        return false;
    }

    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) connectTimeoutMs;

    while (juce::Time::getMillisecondCounter() < deadline)
    {
        if (! process->isRunning())
        {
            const auto diagnostic = process->lastDiagnostic();
            error = diagnostic.isNotEmpty() ? "ffmpeg exited: " + diagnostic
                                            : "ffmpeg exited before it connected.";
            connected.store (false, std::memory_order_relaxed);
            return false;
        }

        if (process->stderrSawConnectSignal())
            return true;

        juce::Thread::sleep (50);
    }

    error = "ffmpeg did not confirm the connection within "
          + juce::String (connectTimeoutMs / 1000) + " seconds.";
    connected.store (false, std::memory_order_relaxed);
    return false;
}

void RtmpConnection::abort()
{
    connected.store (false, std::memory_order_relaxed);

    const std::lock_guard<std::mutex> lock (processMutex);

    if (process != nullptr)
        process->terminate();
}

void RtmpConnection::disconnect()
{
    connected.store (false, std::memory_order_relaxed);

    // Moved out under the lock and destroyed outside it: stopping ffmpeg can
    // take seconds, and `abort` must never wait that long for the lock.
    std::unique_ptr<Process> finished;

    {
        const std::lock_guard<std::mutex> lock (processMutex);
        finished = std::move (process);
    }

    finished.reset();
}

bool RtmpConnection::send (const void* data, int numBytes)
{
    if (process == nullptr || numBytes <= 0 || ! isConnected())
        return false;

    if (! process->write (data, (size_t) numBytes))
    {
        connected.store (false, std::memory_order_relaxed);
        return false;
    }

    bytesSent.fetch_add (numBytes, std::memory_order_relaxed);
    return true;
}

bool RtmpConnection::sendVideoFrame (const void* rgb, int numBytes)
{
    if (process == nullptr || numBytes <= 0 || ! isConnected() || ! process->hasVideoPipe())
        return false;

    // Video counts towards `bytesSent` the same as audio: what that number
    // is for is telling whether ffmpeg is taking anything at all, and a
    // frame it took is as good an answer as a block of samples.
    if (! process->writeVideo (rgb, (size_t) numBytes))
    {
        connected.store (false, std::memory_order_relaxed);
        return false;
    }

    bytesSent.fetch_add (numBytes, std::memory_order_relaxed);
    return true;
}

} // namespace opendj
