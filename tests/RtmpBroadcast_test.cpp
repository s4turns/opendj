/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "stream/RtmpBroadcaster.h"
#include "stream/RtmpConnection.h"

#include <cmath>
#include <cstdlib>
#include <vector>

using opendj::RtmpSettings;
using opendj::RtmpBroadcaster;

namespace
{
    RtmpSettings usable()
    {
        RtmpSettings settings;
        settings.server = "rtmp://a.rtmp.youtube.com/live2";
        settings.streamKey = "abcd-efgh-ijkl-mnop";
        settings.streamTitle = "OpenDJ live";
        return settings;
    }

    /** The same search `RtmpConnection::launch` actually runs, not a second
        copy of it: a test that checked bare "ffmpeg" on PATH while the real
        code looks harder than that would drift the moment a machine has more
        than one ffmpeg installed, which is exactly the situation this search
        exists to handle. `diagnostic` is why, if it came back empty; the
        tests below WARN with it and skip, the same judgement call the
        Icecast `[.live]` test makes about a server that is not there. */
    juce::String findCapableFfmpeg (juce::String& diagnostic)
    {
        return opendj::RtmpConnection::findFfmpeg (diagnostic);
    }

    /** ffprobe lives next to the ffmpeg that was found, which may be a full path
        that is not on PATH; a bare "ffprobe" would miss it the same way. */
    juce::String siblingFfprobe (const juce::String& ffmpegPath)
    {
        if (! ffmpegPath.containsChar (juce::File::getSeparatorChar()))
            return "ffprobe";

        const auto sibling = juce::File (ffmpegPath).getSiblingFile ("ffprobe" + juce::File (ffmpegPath).getFileExtension());
        return sibling.existsAsFile() ? sibling.getFullPathName() : juce::String ("ffprobe");
    }

    /** Waits for something to become true, rather than sleeping and hoping.
        The same helper `Broadcast_test.cpp` uses. */
    bool waitFor (std::function<bool()> condition, int timeoutMs = 5000)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;

        while (juce::Time::getMillisecondCounter() < deadline)
        {
            if (condition())
                return true;

            juce::Thread::sleep (25);
        }

        return false;
    }
}

//==============================================================================
// ffmpeg's stderr, with a stand-in for ffmpeg so no real one is needed.

#if ! JUCE_WINDOWS

/** ffmpeg prints warnings for as long as it runs. When nothing read them once
    the broadcast was live, its stderr pipe filled, ffmpeg blocked on that write
    and stopped reading its stdin, and `send` waited on a reader that was
    waiting on it. That was the loopback test's stall on about half of runs,
    and it depended on how much ffmpeg happened to print.

    This makes the flood certain rather than likely: a shell script that
    answers the capability checks like ffmpeg, confirms the connection, prints
    megabytes of warnings, and only then reads its stdin. POSIX only, because
    the stand-in is a shell script and Windows has nothing to run it with. The
    pipe itself is no longer the reason: Windows has one too now. It drains it
    from a thread of its own rather than from whoever happens to be writing,
    so the deadlock reproduced here cannot form there in the same way. */
TEST_CASE ("a broadcast keeps flowing while ffmpeg floods its stderr", "[rtmp]")
{
    const auto script = juce::File::createTempFile (".sh");

    // Put back however the test ends, a failed assertion included, so a
    // stand-in is never left on disk or in the environment for later tests.
    struct Restore
    {
        juce::File file;
        juce::String previous { juce::SystemStats::getEnvironmentVariable ("OPENDJ_RTMP_FFMPEG", {}) };

        ~Restore()
        {
            if (previous.isNotEmpty())
                ::setenv ("OPENDJ_RTMP_FFMPEG", previous.toRawUTF8(), 1);
            else
                ::unsetenv ("OPENDJ_RTMP_FFMPEG");

            file.deleteFile();
        }
    } restore { script };

    // Unix line endings. JUCE writes "\r\n" by default, and "#!/bin/sh\r" is
    // not an interpreter the kernel can find.
    REQUIRE (script.replaceWithText (
        "#!/bin/sh\n"
        "case \"$*\" in\n"
        "  *-encoders*) echo ' V....D libx264              stand-in'; exit 0 ;;\n"
        // Launching probes for this too. Falling through would land in the
        // read below with whatever stdin the tests were started with, and one
        // that never closes hangs the probe, and the test, for good.
        "  *-filters*)  echo ' T.C drawtext              stand-in'; exit 0 ;;\n"
        "  *-version*)  echo 'ffmpeg version stand-in'; exit 0 ;;\n"
        "  *-h*long*)   exit 0 ;;\n"
        "esac\n"
        "echo \"Output #0, flv, to 'rtmp://stand-in':\" >&2\n"
        // Some audio is read before the flood starts, so the flood arrives
        // once the broadcast is running, which is when nothing used to read
        // stderr. Flooding straight away would be soaked up by the wait for
        // confirmation instead, and the test would pass either way.
        "head -c 100000 > /dev/null\n"
        "i=0\n"
        "while [ $i -lt 5000 ]; do\n"
        "  echo '[flv @ 0x0] Non-monotonic DTS; previous 1, current 0; changing to 2. "
        "This may result in incorrect timestamps in the output file.' >&2\n"
        "  i=$((i + 1))\n"
        "done\n"
        "exec cat > /dev/null\n", false, false, "\n"));
    REQUIRE (script.setExecutePermission (true));

    ::setenv ("OPENDJ_RTMP_FFMPEG", script.getFullPathName().toRawUTF8(), 1);

    // The search has to pick the stand-in. Falling through to a real ffmpeg
    // would test something else entirely and fail for an unrelated reason.
    juce::String diagnostic;
    REQUIRE (opendj::RtmpConnection::findFfmpeg (diagnostic) == script.getFullPathName());

    {
        opendj::RtmpConnection connection;
        juce::String error;

        REQUIRE (connection.launch (usable(), 48000.0, error));

        const auto confirmed = connection.waitForConfirmation (error);
        INFO (error);
        REQUIRE (confirmed);

        // Three seconds of 48 kHz stereo 16-bit, far more than one pipe
        // buffer, while the script is still printing. Unfixed, the first write
        // to block sat out the whole ten second send timeout and failed.
        std::vector<char> chunk (4096, 0);
        const int chunks = 3 * 48000 * 2 * 2 / (int) chunk.size();
        const auto startedMs = juce::Time::getMillisecondCounter();
        auto allSent = true;

        for (int i = 0; i < chunks && allSent; ++i)
            allSent = connection.send (chunk.data(), (int) chunk.size());

        const auto elapsedMs = juce::Time::getMillisecondCounter() - startedMs;

        REQUIRE (allSent);
        REQUIRE (connection.isConnected());
        REQUIRE (elapsedMs < 5000);
    }
}

#endif

//==============================================================================
// The ffmpeg command line, and the settings it is built from, with no process
// anywhere near either.

TEST_CASE ("the server and key join into one ffmpeg output URL", "[rtmp]")
{
    auto settings = usable();
    REQUIRE (settings.fullUrl() == "rtmp://a.rtmp.youtube.com/live2/abcd-efgh-ijkl-mnop");

    // A trailing slash on the server or a leading one on the key is a typo
    // either platform's dashboard practically invites, and both are absorbed
    // rather than turned into a URL with two slashes in the middle.
    settings.server = "rtmp://a.rtmp.youtube.com/live2/";
    settings.streamKey = "/abcd-efgh-ijkl-mnop";
    REQUIRE (settings.fullUrl() == "rtmp://a.rtmp.youtube.com/live2/abcd-efgh-ijkl-mnop");
}

TEST_CASE ("settings that cannot work are refused before ffmpeg is started", "[rtmp]")
{
    REQUIRE (usable().validate().isEmpty());

    auto noServer = usable();
    noServer.server = "   ";
    REQUIRE (noServer.validate().isNotEmpty());

    auto badScheme = usable();
    badScheme.server = "http://a.rtmp.youtube.com/live2";
    REQUIRE (badScheme.validate().isNotEmpty());

    auto noKey = usable();
    noKey.streamKey = "";
    REQUIRE (noKey.validate().isNotEmpty());

    // rtmps is just as valid as rtmp: some targets, and some ffmpeg builds,
    // want the TLS form.
    auto tls = usable();
    tls.server = "rtmps://a.rtmp.youtube.com/live2";
    REQUIRE (tls.validate().isEmpty());
}

TEST_CASE ("the ffmpeg arguments carry both tracks and the target URL", "[rtmp]")
{
    const auto args = opendj::buildFfmpegArguments (usable(), 48000.0);
    const auto joined = args.joinIntoString (" ");

    // The audio track: raw PCM on stdin, at the device's own rate.
    REQUIRE (args.contains ("pipe:0"));
    REQUIRE (joined.contains ("-ar 48000"));

    // Unprobed, or ffmpeg waits for five seconds of audio before it connects.
    REQUIRE (joined.contains ("-analyzeduration 0 -probesize 32 -i pipe:0"));
    REQUIRE (joined.contains ("-ac 2"));

    // The video track: ffmpeg's own colour source and text filter, not a
    // file OpenDJ rendered and shipped.
    REQUIRE (joined.contains ("lavfi"));
    REQUIRE (joined.contains ("color=c="));
    REQUIRE (joined.contains ("drawtext"));
    REQUIRE (joined.contains ("OpenDJ live"));

   #if JUCE_WINDOWS
    // Without one, ffmpeg's Windows builds crash in drawtext rather than
    // failing with a message, so the font is always named there.
    REQUIRE (joined.contains ("fontfile='"));
   #endif

    // Both encoders, and where it is all going.
    REQUIRE (args.contains ("libx264"));
    REQUIRE (args.contains ("aac"));
    REQUIRE (args.contains (usable().fullUrl()));
}

TEST_CASE ("a title with filter-breaking characters is cleaned rather than sent broken", "[rtmp]")
{
    auto settings = usable();
    settings.streamTitle = "Set: 'Live' 100% [take 2]";

    const auto args = opendj::buildFfmpegArguments (settings, 44100.0);
    const auto joined = args.joinIntoString (" ");

    // The exact replacement is not the point; not breaking ffmpeg's filter
    // syntax is. None of the characters that would end the expression early
    // should reach it.
    REQUIRE (! joined.contains ("Set:"));
    REQUIRE (! joined.contains ("100%"));
    REQUIRE (! joined.contains ("[take"));
    REQUIRE (joined.contains ("drawtext"));
}

TEST_CASE ("a blank title falls back to something rather than an empty filter", "[rtmp]")
{
    auto settings = usable();
    settings.streamTitle = "   ";

    const auto args = opendj::buildFfmpegArguments (settings, 44100.0);
    REQUIRE (args.joinIntoString (" ").contains ("text='OpenDJ'"));
}

TEST_CASE ("a broadcast keeps its video track when ffmpeg has no text filter", "[rtmp]")
{
    const auto args = opendj::buildFfmpegArguments (usable(), 48000.0, "pipe:3", false);
    const auto joined = args.joinIntoString (" ");

    REQUIRE (joined.contains ("color=c="));
    REQUIRE (! joined.contains ("drawtext"));
    REQUIRE (args.contains ("libx264"));
    REQUIRE (args.contains ("aac"));
    REQUIRE (args.contains (usable().fullUrl()));
}

TEST_CASE ("visuals of another size than the broadcast are scaled to it by ffmpeg", "[rtmp]")
{
    auto settings = usable();
    settings.liveVideo = true;
    settings.liveVideoWidth = 1920;
    settings.liveVideoHeight = 1080;
    settings.videoWidth = 1280;
    settings.videoHeight = 720;

    // The frames come in at the visuals' size and leave at the broadcast's.
    const auto scaled = opendj::buildFfmpegArguments (settings, 48000.0).joinIntoString (" ");
    REQUIRE (scaled.contains ("-video_size 1920x1080"));
    REQUIRE (scaled.contains ("-vf scale=1280:720"));

    // The same size needs nothing in between.
    settings.videoWidth = 1920;
    settings.videoHeight = 1080;
    const auto same = opendj::buildFfmpegArguments (settings, 48000.0).joinIntoString (" ");
    REQUIRE (same.contains ("-video_size 1920x1080"));
    REQUIRE_FALSE (same.contains ("-vf"));

    // And the still card is drawn at the broadcast's size to begin with.
    settings.liveVideo = false;
    settings.videoWidth = 1280;
    settings.videoHeight = 720;
    const auto still = opendj::buildFfmpegArguments (settings, 48000.0).joinIntoString (" ");
    REQUIRE (still.contains ("s=1280x720"));
    REQUIRE_FALSE (still.contains ("-vf"));
    REQUIRE_FALSE (still.contains ("-video_size"));
}

TEST_CASE ("an option ffmpeg 9 refuses to start with is left out for it", "[rtmp]")
{
    for (const auto liveVideo : { false, true })
    {
        auto settings = usable();
        settings.liveVideo = liveVideo;

        auto with = opendj::buildFfmpegArguments (settings, 48000.0);
        const auto without = opendj::buildFfmpegArguments (settings, 48000.0, "pipe:3", true, false);

        REQUIRE (with.contains ("-thread_queue_size"));
        REQUIRE_FALSE (without.contains ("-thread_queue_size"));

        // And its value with it, and nothing else.
        for (int i = with.indexOf ("-thread_queue_size"); i >= 0; i = with.indexOf ("-thread_queue_size"))
            with.removeRange (i, 2);

        REQUIRE (with == without);
    }
}

TEST_CASE ("writing while offline is harmless", "[rtmp]")
{
    RtmpBroadcaster broadcaster;
    juce::AudioBuffer<float> block (2, 256);
    block.clear();

    // The audio thread calls this every block whether or not anybody is
    // broadcasting, so it has to be free and silent when nobody is.
    broadcaster.write (block, block.getNumSamples());

    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::offline);
    REQUIRE (broadcaster.getDroppedSamples() == 0);
    REQUIRE (broadcaster.getBytesSent() == 0);
    REQUIRE (broadcaster.getStatusMessage().isEmpty());
}

//==============================================================================
// Against a real ffmpeg subprocess, but not a real YouTube or Twitch: a
// second ffmpeg stands in as the RTMP receiver, on loopback, the same way
// `Broadcast_test.cpp`'s `FakeServer` stands in for Icecast.

TEST_CASE ("ffmpeg that cannot be reached fails with a reason, not a hang", "[rtmp][network]")
{
    juce::String diagnostic;

    const auto ffmpegPath = findCapableFfmpeg (diagnostic);

    if (ffmpegPath.isEmpty())
    {
        WARN (diagnostic);
        return;
    }

    RtmpSettings settings;
    settings.server = "rtmp://127.0.0.1:1/live";   // nothing listens on port 1
    settings.streamKey = "test";

    RtmpBroadcaster broadcaster;
    juce::String error;

    REQUIRE (! broadcaster.start (settings, 48000.0, error));
    REQUIRE (error.isNotEmpty());
    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::failed);
    REQUIRE (broadcaster.getStatusMessage().contains (error));
}

/** Needs no account, only a capable ffmpeg, so it runs by default and skips
    with a warning where there is none. It was hidden for a while because it
    failed most runs, and that turned out to be three separate faults, each
    real outside the test too: ffmpeg's stderr filling up with nobody reading
    it, ffmpeg probing five seconds of audio before connecting, and
    `-shortest` holding back every stream while audio ran ahead of the
    video. See the broadcasting notes in ROADMAP.md.

        opendj-tests "[rtmp-loopback]" */
TEST_CASE ("a broadcast reaches ffmpeg's own receiver with a video track and an audio track",
          "[rtmp-loopback][rtmp][network]")
{
    juce::String diagnostic;

    const auto ffmpegPath = findCapableFfmpeg (diagnostic);

    if (ffmpegPath.isEmpty())
    {
        WARN (diagnostic);
        return;
    }

    // A random high port, not port 0: ffmpeg's own `-listen` has to be told
    // what to bind, so nothing here can ask the system for a free one the
    // way `Broadcast_test.cpp`'s loopback socket does.
    const auto port = 19000 + (int) juce::Random::getSystemRandom().nextInt (10000);
    const auto url = "rtmp://127.0.0.1:" + juce::String (port) + "/live/test";

    const auto outFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("opendj-rtmp-test-"
                                           + juce::String (juce::Random::getSystemRandom().nextInt())
                                           + ".flv");
    outFile.deleteFile();

    juce::ChildProcess receiver;
    const juce::StringArray receiverArgs { ffmpegPath, "-hide_banner", "-loglevel", "error", "-y",
                                           "-listen", "1", "-f", "flv", "-i", url,
                                           "-c", "copy", outFile.getFullPathName() };
    REQUIRE (receiver.start (receiverArgs));

    // Stopped however the test ends. A failed assertion leaves the scope
    // early, and a receiver still listening after that holds the test runner's
    // output pipe open, so the run never reports that it failed.
    struct StopOnExit
    {
        juce::ChildProcess& process;
        ~StopOnExit() { if (process.isRunning()) process.kill(); }
    } stopReceiver { receiver };

    // Given a moment to bind and start listening before the broadcaster
    // tries to reach it, the same allowance the manual protocol check this
    // test is modelled on needed.
    juce::Thread::sleep (700);

    RtmpSettings settings;
    settings.server = "rtmp://127.0.0.1:" + juce::String (port) + "/live";
    settings.streamKey = "test";
    settings.streamTitle = "OpenDJ test";
    settings.videoWidth = 320;
    settings.videoHeight = 180;
    settings.videoBitrateKbps = 400;
    settings.audioBitrateKbps = 96;

    RtmpBroadcaster broadcaster;
    juce::String error;
    const auto started = broadcaster.start (settings, 48000.0, error);

    INFO (error);
    REQUIRE (started);
    REQUIRE (error.isEmpty());
    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::live);

    // Eight seconds of tone, handed over the way the audio thread hands it
    // over, paced the same way `Broadcast_test.cpp` paces the Icecast one.
    const int totalBlocks = 750;
    juce::AudioBuffer<float> block (2, 512);
    double phase = 0.0;

    for (int i = 0; i < totalBlocks; ++i)
    {
        for (int sample = 0; sample < block.getNumSamples(); ++sample)
        {
            const auto value = (float) std::sin (phase) * 0.5f;
            phase += juce::MathConstants<double>::twoPi * 440.0 / 48000.0;

            for (int ch = 0; ch < 2; ++ch)
                block.setSample (ch, sample, value);
        }

        broadcaster.write (block, block.getNumSamples());

        if (i % 4 == 3)
            juce::Thread::sleep (1);
    }

    // Handing blocks to `write` is not the same as ffmpeg having them: the
    // video track is paced to real time on purpose, a live stream cannot be
    // sent faster than real time, and this loop above just handed over eight
    // seconds of audio in a fraction of a second. What actually drains the
    // FIFO into ffmpeg's pipe is the background thread, gated by ffmpeg's own
    // real-time pacing, so this waits for the evidence that it has, the same
    // way `Broadcast_test.cpp` waits for bytes to reach its `FakeServer`
    // rather than assuming the write loop already delivered them.
    //
    // A working run gets there in about fifteen seconds, most of it libx264
    // waiting for its lookahead frames at two a second. Sixty is generous
    // without letting a real stall run on for minutes.
    const auto pcmBytesWritten = (juce::int64) totalBlocks * block.getNumSamples() * 2 /* channels */ * 2 /* bytes per sample */;
    REQUIRE (waitFor ([&]
    {
        return broadcaster.getBytesSent() >= pcmBytesWritten * 9 / 10;
    }, 60000));

    INFO (broadcaster.getStatusMessage());
    REQUIRE (broadcaster.getBytesSent() > 0);
    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::live);

    // Not a zero-drop assertion, unlike the Icecast loopback test: that test
    // stands against a `FakeServer` in this same process with nothing else
    // to wait on, where any drop at all would be this project's own bug.
    // ffmpeg is a real external process, and its first keyframe and its own
    // RTMP handshake genuinely compete for CPU with whatever else the
    // machine is doing at that moment; a startup stall long enough to lose
    // some of eight seconds of audio into a ten second FIFO is the cost that
    // was measured directly, not a hypothetical. What has to hold is the
    // thing this test actually exists to prove: that most of the audio got
    // through, the connection is still live, and what arrived decodes as
    // real H.264 and AAC, checked below.
    const auto totalSamplesWritten = (juce::int64) totalBlocks * block.getNumSamples();
    REQUIRE (broadcaster.getDroppedSamples() < totalSamplesWritten / 2);

    broadcaster.stop();

    // Closing our end of ffmpeg's stdin is its cue to finish encoding and
    // exit, which drops the RTMP connection and is the receiver's own cue to
    // finish its file.
    REQUIRE (receiver.waitForProcessToFinish (8000));

    REQUIRE (outFile.existsAsFile());
    REQUIRE (outFile.getSize() > 1000);

    // What ffmpeg itself thinks is in the file it just wrote, rather than
    // parsing FLV by hand: a video stream, in H.264, and an audio stream, in
    // AAC, which is exactly what the README says YouTube, Twitch and
    // Mixcloud require and Ogg over Icecast cannot provide.
    juce::ChildProcess probe;
    const juce::StringArray probeArgs { siblingFfprobe (ffmpegPath), "-v", "error", "-show_entries",
                                        "stream=codec_type,codec_name", "-of", "csv=p=0",
                                        outFile.getFullPathName() };
    REQUIRE (probe.start (probeArgs));
    const auto probeOutput = probe.readAllProcessOutput();

    INFO (probeOutput);
    REQUIRE (probeOutput.containsIgnoreCase ("video"));
    REQUIRE (probeOutput.containsIgnoreCase ("h264"));
    REQUIRE (probeOutput.containsIgnoreCase ("audio"));
    REQUIRE (probeOutput.containsIgnoreCase ("aac"));

    outFile.deleteFile();
}

//==============================================================================

/** Hidden with the same tag and for the same reasons as the test above; this
    is its sibling with the video track coming from frames this process
    pushes in, the way the visualiser's do, rather than from ffmpeg's own
    colour source. Synthetic frames rather than a real `Visualizer`, on
    purpose: the pipe, the feeder and the encoder are what this exercises,
    and none of them should need a GPU to be proven. The visualiser's own
    tests measure its pixels; `AudioEngine` is what joins the two.

        opendj-tests "[rtmp-loopback]" */
TEST_CASE ("live frames pushed in reach the receiver as a moving video track",
          "[rtmp-loopback][rtmp][network][video]")
{
    juce::String diagnostic;

    const auto ffmpegPath = findCapableFfmpeg (diagnostic);

    if (ffmpegPath.isEmpty())
    {
        WARN (diagnostic);
        return;
    }

    const auto port = 19000 + (int) juce::Random::getSystemRandom().nextInt (10000);
    const auto url = "rtmp://127.0.0.1:" + juce::String (port) + "/live/test";

    const auto outFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("opendj-rtmp-video-test-"
                                           + juce::String (juce::Random::getSystemRandom().nextInt())
                                           + ".flv");
    outFile.deleteFile();

    juce::ChildProcess receiver;
    const juce::StringArray receiverArgs { ffmpegPath, "-hide_banner", "-loglevel", "error", "-y",
                                           "-listen", "1", "-f", "flv", "-i", url,
                                           "-c", "copy", outFile.getFullPathName() };
    REQUIRE (receiver.start (receiverArgs));

    struct StopOnExit
    {
        juce::ChildProcess& process;
        ~StopOnExit() { if (process.isRunning()) process.kill(); }
    } stopReceiver { receiver };

    juce::Thread::sleep (700);

    RtmpSettings settings;
    settings.server = "rtmp://127.0.0.1:" + juce::String (port) + "/live";
    settings.streamKey = "test";
    settings.videoWidth = 320;
    settings.videoHeight = 180;
    settings.fps = 30;
    settings.videoBitrateKbps = 400;
    settings.audioBitrateKbps = 96;
    settings.liveVideo = true;

    // Pushed at twice the broadcast's size, as the visuals are drawn larger
    // than a broadcast set small, so the file below shows ffmpeg scaling.
    settings.liveVideoWidth = 640;
    settings.liveVideoHeight = 360;

    RtmpBroadcaster broadcaster;
    juce::String error;
    const auto started = broadcaster.start (settings, 48000.0, error);

    INFO (error);
    REQUIRE (started);
    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::live);

    // Four seconds of tone and, alongside it, four seconds of frames at the
    // broadcast's own rate: a bar that sweeps across the picture, so that a
    // receiver getting the same frame over and over would be told apart from
    // one getting real motion. Frames are pushed at about the right rate
    // rather than dumped at once, since the feeder only keeps the newest and
    // dumping them would test nothing but that.
    const auto frameBytes = settings.liveVideoWidth * settings.liveVideoHeight * 3;
    std::vector<unsigned char> frame ((size_t) frameBytes);
    juce::AudioBuffer<float> block (2, 1600);   // one thirtieth of a second at 48 kHz
    double phase = 0.0;
    const int totalFrames = 4 * settings.fps;

    for (int f = 0; f < totalFrames; ++f)
    {
        const auto barX = (f * settings.liveVideoWidth) / totalFrames;

        for (int y = 0; y < settings.liveVideoHeight; ++y)
            for (int x = 0; x < settings.liveVideoWidth; ++x)
            {
                auto* px = frame.data() + ((size_t) y * (size_t) settings.liveVideoWidth + (size_t) x) * 3;
                const auto onBar = std::abs (x - barX) < 8;
                px[0] = onBar ? 255 : 20;
                px[1] = onBar ? 255 : 20;
                px[2] = onBar ? 255 : (unsigned char) (y * 255 / settings.liveVideoHeight);
            }

        broadcaster.pushVideoFrame (frame.data(), frameBytes);

        for (int sample = 0; sample < block.getNumSamples(); ++sample)
        {
            const auto value = (float) std::sin (phase) * 0.5f;
            phase += juce::MathConstants<double>::twoPi * 440.0 / 48000.0;
            block.setSample (0, sample, value);
            block.setSample (1, sample, value);
        }

        broadcaster.write (block, block.getNumSamples());
        juce::Thread::sleep (1000 / settings.fps);
    }

    // Every frame is a full picture down the pipe, so bytes sent is a direct
    // measure of frames delivered; audio is a small fraction on top.
    const auto videoBytesExpected = (juce::int64) totalFrames * frameBytes;
    REQUIRE (waitFor ([&]
    {
        return broadcaster.getBytesSent() >= videoBytesExpected * 8 / 10;
    }, 30000));

    INFO (broadcaster.getStatusMessage());
    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::live);

    // The feeder repeats a frame only when nothing new arrived in time. A
    // loop pushing at the same rate it sends is bound to miss a few slots,
    // and that is fine; most of them being repeats would mean it was not
    // seeing the frames at all.
    INFO ("repeated frames: " << broadcaster.getRepeatedFrames());
    REQUIRE (broadcaster.getRepeatedFrames() < totalFrames / 2);

    broadcaster.stop();
    REQUIRE (receiver.waitForProcessToFinish (8000));
    REQUIRE (outFile.existsAsFile());

    // Size and rate straight from the file, and a frame count: at thirty a
    // second for about four seconds, anything under half of that means the
    // video clock was starving, which is the one thing the feeder exists to
    // prevent.
    juce::ChildProcess probe;
    const juce::StringArray probeArgs { siblingFfprobe (ffmpegPath), "-v", "error", "-select_streams", "v:0",
                                        "-count_frames", "-show_entries",
                                        "stream=codec_name,width,height,nb_read_frames",
                                        "-of", "csv=p=0", outFile.getFullPathName() };
    REQUIRE (probe.start (probeArgs));
    const auto probeOutput = probe.readAllProcessOutput().trim();

    INFO (probeOutput);
    const auto fields = juce::StringArray::fromTokens (probeOutput, ",", "");
    REQUIRE (fields.size() >= 4);
    REQUIRE (fields[0] == "h264");
    REQUIRE (fields[1].getIntValue() == settings.videoWidth);
    REQUIRE (fields[2].getIntValue() == settings.videoHeight);
    REQUIRE (fields[3].getIntValue() >= totalFrames / 2);

    // And that the picture moved: two frames from different points in the
    // file must differ. Decoded by ffmpeg to raw RGB and read back as bytes,
    // since `readAllProcessOutput` is text-shaped and a frame is not.
    juce::ChildProcess decodeEarly, decodeLate;
    const auto decode = [&] (double atSeconds, juce::ChildProcess& process)
    {
        const juce::StringArray args { ffmpegPath, "-v", "error", "-ss", juce::String (atSeconds),
                                       "-i", outFile.getFullPathName(), "-frames:v", "1",
                                       "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1" };
        REQUIRE (process.start (args, juce::ChildProcess::wantStdOut));
        juce::MemoryBlock bytes;
        char buffer[65536];

        for (;;)
        {
            const auto got = process.readProcessOutput (buffer, (int) sizeof (buffer));
            if (got <= 0 && ! process.isRunning()) break;
            if (got > 0) bytes.append (buffer, (size_t) got);
        }

        return bytes;
    };

    const auto first = decode (0.5, decodeEarly);
    const auto second = decode (3.0, decodeLate);
    // Decoded at the broadcast's size, a quarter of what was pushed.
    const auto sentBytes = (size_t) settings.videoWidth * (size_t) settings.videoHeight * 3;
    REQUIRE (first.getSize() == sentBytes);
    REQUIRE (second.getSize() == sentBytes);

    size_t differing = 0;
    for (size_t i = 0; i < first.getSize(); ++i)
        if (std::abs ((int) ((const unsigned char*) first.getData())[i]
                    - (int) ((const unsigned char*) second.getData())[i]) > 32)
            ++differing;

    INFO ("bytes differing between the two frames: " << differing);
    REQUIRE (differing > (size_t) frameBytes / 100);

    outFile.deleteFile();
}

//==============================================================================

/** Against a real target, which no automated run can assume exists, let
    alone one this project has any way to reach: neither YouTube nor Twitch
    can be tested against in this repository's CI, or by the author, because
    both require a live creator account and a key that identifies it.

    Hidden by the leading dot in the tag, so a normal run skips it, exactly
    like Icecast's `[.live]` test. To use one, point it at any RTMP target you
    control, such as your own YouTube "Stream now" or Twitch dashboard:

        OPENDJ_RTMP_SERVER=rtmp://a.rtmp.youtube.com/live2 \
        OPENDJ_RTMP_KEY=xxxx-xxxx-xxxx-xxxx \
        opendj-tests "[.live]"

    The loopback test above proves the protocol, the codecs and the pipe
    against something that always behaves correctly. This is the only thing
    that can prove a real platform accepts what ffmpeg sends it, which is the
    part genuinely unverified without one. */
TEST_CASE ("a real RTMP target accepts the broadcast", "[.live]")
{
    const auto server = juce::SystemStats::getEnvironmentVariable ("OPENDJ_RTMP_SERVER", {});
    const auto key = juce::SystemStats::getEnvironmentVariable ("OPENDJ_RTMP_KEY", {});

    if (server.isEmpty() || key.isEmpty())
    {
        WARN ("Set OPENDJ_RTMP_SERVER and OPENDJ_RTMP_KEY to run this.");
        return;
    }

    RtmpSettings settings;
    settings.server = server;
    settings.streamKey = key;
    settings.streamTitle = "OpenDJ live test";

    RtmpBroadcaster broadcaster;
    juce::String error;

    INFO ("connecting to " << settings.server);
    REQUIRE (broadcaster.start (settings, 48000.0, error));
    REQUIRE (error.isEmpty());

    // Ten seconds, paced, so a viewer could actually join and see it.
    juce::AudioBuffer<float> block (2, 512);
    double phase = 0.0;

    for (int i = 0; i < 940; ++i)
    {
        for (int sample = 0; sample < block.getNumSamples(); ++sample)
        {
            const auto value = (float) std::sin (phase) * 0.4f;
            phase += juce::MathConstants<double>::twoPi * 440.0 / 48000.0;

            for (int ch = 0; ch < 2; ++ch)
                block.setSample (ch, sample, value);
        }

        broadcaster.write (block, block.getNumSamples());

        if (i % 4 == 3)
            juce::Thread::sleep (10);
    }

    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::live);
    REQUIRE (broadcaster.getBytesSent() > 10000);
    REQUIRE (broadcaster.getDroppedSamples() == 0);

    broadcaster.stop();
}

//==============================================================================
// Stopping a stream whose ffmpeg has stopped listening.

namespace
{
    void setFfmpegOverride (const juce::String& value)
    {
       #if JUCE_WINDOWS
        _putenv_s ("OPENDJ_RTMP_FFMPEG", value.toRawUTF8());
       #else
        if (value.isNotEmpty())
            ::setenv ("OPENDJ_RTMP_FFMPEG", value.toRawUTF8(), 1);
        else
            ::unsetenv ("OPENDJ_RTMP_FFMPEG");
       #endif
    }
}

/** Ending a broadcast from the window froze the application when ffmpeg had
    stalled: the audio writer was stuck in a write ffmpeg would never read,
    and `stop` joined that writer before touching ffmpeg. Windows recorded it
    as an application hang, twice.

    The stand-in answers the capability checks, confirms the connection, and
    then never reads its input again, so the pipe fills and the writer blocks,
    which is the state the freeze needed. Stopping must still return promptly. */
TEST_CASE ("stopping a broadcast returns even when ffmpeg has stopped reading", "[rtmp]")
{
   #if JUCE_WINDOWS
    const auto script = juce::File::createTempFile (".bat");
   #else
    const auto script = juce::File::createTempFile (".sh");
   #endif
    const auto previous = juce::SystemStats::getEnvironmentVariable ("OPENDJ_RTMP_FFMPEG", {});

    struct Restore
    {
        juce::File file;
        juce::String previous;
        ~Restore() { setFfmpegOverride (previous); file.deleteFile(); }
    } restore { script, previous };

   #if JUCE_WINDOWS
    REQUIRE (script.replaceWithText (
        "@echo off\r\n"
        "echo %* | findstr /C:\"-encoders\" >nul && (echo  V....D libx264 stand-in& exit /b 0)\r\n"
        "echo %* | findstr /C:\"-filters\" >nul && (echo  T.C drawtext stand-in& exit /b 0)\r\n"
        "echo %* | findstr /C:\"-version\" >nul && (echo ffmpeg version stand-in& exit /b 0)\r\n"
        "echo %* | findstr /C:\"-h long\" >nul && exit /b 0\r\n"
        "echo Output #0, flv, to 'rtmp://stand-in': 1>&2\r\n"
        // One process, no children: a child such as ping would inherit the pipe
        // and keep it open after this one was killed, unlike a real ffmpeg.
        "for /L %%i in (1,1,60000000) do @rem\r\n", false, false, "\r\n"));
   #else
    REQUIRE (script.replaceWithText (
        "#!/bin/sh\n"
        "case \"$*\" in\n"
        "  *-encoders*) echo ' V....D libx264              stand-in'; exit 0 ;;\n"
        "  *-filters*)  echo ' T.C drawtext              stand-in'; exit 0 ;;\n"
        "  *-version*)  echo 'ffmpeg version stand-in'; exit 0 ;;\n"
        "  *-h*long*)   exit 0 ;;\n"
        "esac\n"
        "echo \"Output #0, flv, to 'rtmp://stand-in':\" >&2\n"
        "exec sleep 60\n", false, false, "\n"));
    REQUIRE (script.setExecutePermission (true));
   #endif

    setFfmpegOverride (script.getFullPathName());

    juce::String diagnostic;
    REQUIRE (opendj::RtmpConnection::findFfmpeg (diagnostic) == script.getFullPathName());

    RtmpBroadcaster broadcaster;
    juce::String error;
    REQUIRE (broadcaster.start (usable(), 48000.0, error));

    // Several seconds of audio, well past what the pipe and the writer's
    // FIFO hold, so something is certainly blocked in a write.
    juce::AudioBuffer<float> block (2, 4800);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < block.getNumSamples(); ++i)
            block.setSample (ch, i, (float) std::sin (i * 0.05) * 0.5f);

    for (int i = 0; i < 100; ++i)
    {
        broadcaster.write (block, block.getNumSamples());
        juce::Thread::sleep (5);
    }

    const auto started = juce::Time::getMillisecondCounter();
    broadcaster.stop();
    const auto took = juce::Time::getMillisecondCounter() - started;

    INFO ("stop took " << took << " ms");
    REQUIRE (took < 6000);
    REQUIRE (broadcaster.getState() == RtmpBroadcaster::State::offline);
}
