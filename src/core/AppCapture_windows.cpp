/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/AppCapture.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif

#include <windows.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <tlhelp32.h>
#include <winver.h>

#include <algorithm>
#include <atomic>
#include <map>

#if defined (_MSC_VER)
 #pragma comment (lib, "mmdevapi.lib")
 #pragma comment (lib, "ole32.lib")
 #pragma comment (lib, "version.lib")
#endif

/*  WASAPI process loopback (#66): a capture client that hears one process
    and every process it started, which is how a browser is heard whole, its
    sound coming from a child. Windows mixes the tree, converts it to the
    format asked for, and hands it over in packets.

    Nothing comes while the app is quiet, so the capture thread hands over
    silence when a packet is late, and the endpoint keeps its clock. When the
    app's top process exits the thread stops handing over anything, the
    endpoint counts it lost, and opening it again finds the app's new
    process, if there is one. */

namespace opendj::appcapture
{

namespace
{
    /** Process loopback came in build 20348: Windows 11, and the Server
        release before it. */
    bool loopbackAvailable()
    {
        using RtlGetVersionFunction = LONG (WINAPI*) (OSVERSIONINFOW*);
        static const auto build = []
        {
            OSVERSIONINFOW info {};
            info.dwOSVersionInfoSize = sizeof (info);

            if (auto* ntdll = GetModuleHandleW (L"ntdll.dll"))
                if (auto function = reinterpret_cast<RtlGetVersionFunction> (
                        reinterpret_cast<void*> (GetProcAddress (ntdll, "RtlGetVersion"))))
                    if (function (&info) == 0)
                        return (DWORD) info.dwBuildNumber;

            return (DWORD) 0;
        }();

        return build >= 20348;
    }

    template <typename Interface>
    struct Com
    {
        Com() = default;
        Com (const Com&) = delete;
        Com& operator= (const Com&) = delete;
        ~Com() { reset(); }

        void reset()
        {
            if (pointer != nullptr)
                pointer->Release();

            pointer = nullptr;
        }

        Interface* operator->() const { return pointer; }
        Interface** out() { reset(); return &pointer; }
        explicit operator bool() const { return pointer != nullptr; }

        Interface* pointer = nullptr;
    };

    /** COM on the calling thread, undone only if it was done here. */
    struct ComScope
    {
        ComScope() : result (CoInitializeEx (nullptr, COINIT_MULTITHREADED)) {}
        ~ComScope() { if (SUCCEEDED (result)) CoUninitialize(); }
        HRESULT result;
    };

    juce::String hex (HRESULT result)
    {
        return "0x" + juce::String::toHexString ((int) result).paddedLeft ('0', 8);
    }

    std::vector<ProcessEntry> snapshotProcesses()
    {
        std::vector<ProcessEntry> processes;
        const auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);

        if (snapshot == INVALID_HANDLE_VALUE)
            return processes;

        PROCESSENTRY32W entry {};
        entry.dwSize = sizeof (entry);

        for (auto more = Process32FirstW (snapshot, &entry); more; more = Process32NextW (snapshot, &entry))
            processes.push_back ({ (int) entry.th32ProcessID, (int) entry.th32ParentProcessID,
                                   juce::String (entry.szExeFile) });

        CloseHandle (snapshot);
        return processes;
    }

    juce::String exeOf (int pid, const std::vector<ProcessEntry>& processes)
    {
        for (const auto& entry : processes)
            if (entry.pid == pid)
                return entry.exeName;

        return {};
    }

    /** What the program calls itself, "Google Chrome" for chrome.exe, or its
        file name without the extension. */
    juce::String describeProgram (int pid, const juce::String& exeName)
    {
        juce::String name = exeName.upToLastOccurrenceOf (".", false, false);

        if (const auto process = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD) pid))
        {
            wchar_t path[MAX_PATH * 2] {};
            auto size = (DWORD) (sizeof (path) / sizeof (path[0]));

            if (QueryFullProcessImageNameW (process, 0, path, &size))
            {
                DWORD ignored = 0;

                if (const auto bytes = GetFileVersionInfoSizeW (path, &ignored); bytes > 0)
                {
                    juce::HeapBlock<char> data (bytes, true);

                    struct Translation { WORD language, codePage; };
                    Translation* translations = nullptr;
                    UINT translationBytes = 0;

                    if (GetFileVersionInfoW (path, 0, bytes, data.get())
                        && VerQueryValueW (data.get(), L"\\VarFileInfo\\Translation",
                                           reinterpret_cast<void**> (&translations), &translationBytes)
                        && translationBytes >= sizeof (Translation))
                    {
                        const auto key = juce::String::formatted ("\\StringFileInfo\\%04x%04x\\FileDescription",
                                                                  translations[0].language, translations[0].codePage);
                        wchar_t* description = nullptr;
                        UINT length = 0;

                        if (VerQueryValueW (data.get(), key.toWideCharPointer(), reinterpret_cast<void**> (&description), &length)
                            && description != nullptr && length > 1)
                            name = juce::String (description).trim();
                    }
                }
            }

            CloseHandle (process);
        }

        return name.isNotEmpty() ? name : exeName;
    }

    struct Session
    {
        int pid = 0;
        bool playing = false;
    };

    /** Every process with an audio session on any output, and whether it is
        playing now. */
    std::vector<Session> audioSessions()
    {
        std::vector<Session> sessions;
        ComScope com;

        Com<IMMDeviceEnumerator> enumerator;

        if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof (IMMDeviceEnumerator), reinterpret_cast<void**> (enumerator.out()))))
            return sessions;

        Com<IMMDeviceCollection> devices;

        if (FAILED (enumerator->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, devices.out())))
            return sessions;

        UINT numDevices = 0;
        devices->GetCount (&numDevices);

        for (UINT d = 0; d < numDevices; ++d)
        {
            Com<IMMDevice> device;
            Com<IAudioSessionManager2> manager;
            Com<IAudioSessionEnumerator> list;

            if (FAILED (devices->Item (d, device.out()))
                || FAILED (device->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                             reinterpret_cast<void**> (manager.out())))
                || FAILED (manager->GetSessionEnumerator (list.out())))
                continue;

            int numSessions = 0;
            list->GetCount (&numSessions);

            for (int s = 0; s < numSessions; ++s)
            {
                Com<IAudioSessionControl> control;
                Com<IAudioSessionControl2> control2;

                if (FAILED (list->GetSession (s, control.out()))
                    || FAILED (control->QueryInterface (__uuidof (IAudioSessionControl2), reinterpret_cast<void**> (control2.out()))))
                    continue;

                DWORD pid = 0;

                if (control2->IsSystemSoundsSession() == S_OK || FAILED (control2->GetProcessId (&pid)) || pid == 0)
                    continue;

                AudioSessionState state = AudioSessionStateInactive;
                control->GetState (&state);
                sessions.push_back ({ (int) pid, state == AudioSessionStateActive });
            }
        }

        return sessions;
    }

    juce::String ownExe()
    {
        wchar_t path[MAX_PATH * 2] {};
        GetModuleFileNameW (nullptr, path, (DWORD) (sizeof (path) / sizeof (path[0])));
        return juce::File (juce::String (path)).getFileName().toLowerCase();
    }

    //==============================================================================

    /** Hands the activated client back from whatever thread Windows calls it
        on; agile, so that thread may be any. */
    class Activation final : public IActivateAudioInterfaceCompletionHandler,
                             public IAgileObject
    {
    public:
        Activation() : done (CreateEventW (nullptr, TRUE, FALSE, nullptr)) {}
        ~Activation() { CloseHandle (done); }

        ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG) ++references; }

        ULONG STDMETHODCALLTYPE Release() override
        {
            const auto left = --references;

            if (left == 0)
                delete this;

            return (ULONG) left;
        }

        HRESULT STDMETHODCALLTYPE QueryInterface (REFIID id, void** object) override
        {
            if (object == nullptr)
                return E_POINTER;

            if (id == __uuidof (IUnknown) || id == __uuidof (IActivateAudioInterfaceCompletionHandler))
                *object = static_cast<IActivateAudioInterfaceCompletionHandler*> (this);
            else if (id == __uuidof (IAgileObject))
                *object = static_cast<IAgileObject*> (this);
            else
            {
                *object = nullptr;
                return E_NOINTERFACE;
            }

            AddRef();
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE ActivateCompleted (IActivateAudioInterfaceAsyncOperation* operation) override
        {
            HRESULT activated = E_FAIL;
            IUnknown* unknown = nullptr;

            if (SUCCEEDED (operation->GetActivateResult (&activated, &unknown)) && SUCCEEDED (activated) && unknown != nullptr)
                result = unknown->QueryInterface (__uuidof (IAudioClient), reinterpret_cast<void**> (&client));
            else
                result = FAILED (activated) ? activated : E_FAIL;

            if (unknown != nullptr)
                unknown->Release();

            SetEvent (done);
            return S_OK;
        }

        HANDLE done;
        HRESULT result = E_PENDING;
        IAudioClient* client = nullptr;     // handed to whoever waited, who releases it

    private:
        std::atomic<long> references { 1 };
    };

    //==============================================================================

    class LoopbackBackend final : public Backend
    {
    public:
        LoopbackBackend (const juce::String& id, const juce::String& name) : appId (id), appName (name) {}

        ~LoopbackBackend() override
        {
            stop();
            release();
        }

        juce::Array<double> availableRates() const override
        {
            // Windows converts to whatever is asked, so the master's is.
            return { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
        }

        juce::String open (double& sampleRate, int& blockSize) override
        {
            release();

            if (! loopbackAvailable())
                return whyNotSupported();

            const auto everything = appId == getEverythingId();
            const auto target = everything ? (int) GetCurrentProcessId() : findTarget();

            if (target == 0)
                return appName + " is not running";

            if (! everything)
                process = OpenProcess (SYNCHRONIZE, FALSE, (DWORD) target);

            AUDIOCLIENT_ACTIVATION_PARAMS parameters {};
            parameters.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
            parameters.ProcessLoopbackParams.TargetProcessId = (DWORD) target;
            parameters.ProcessLoopbackParams.ProcessLoopbackMode = everything ? PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE
                                                                              : PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
            PROPVARIANT activation {};
            activation.vt = VT_BLOB;
            activation.blob.cbSize = sizeof (parameters);
            activation.blob.pBlobData = reinterpret_cast<BYTE*> (&parameters);

            ComScope com;
            auto* handler = new Activation();
            Com<IActivateAudioInterfaceAsyncOperation> operation;
            auto result = ActivateAudioInterfaceAsync (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof (IAudioClient),
                                                       &activation, handler, operation.out());

            if (SUCCEEDED (result))
                result = WaitForSingleObject (handler->done, 5000) == WAIT_OBJECT_0 ? handler->result : E_FAIL;

            client = handler->client;
            handler->client = nullptr;
            handler->Release();

            if (FAILED (result) || client == nullptr)
            {
                release();
                return "Windows would not let OpenDJ hear " + appName + " (" + hex (result) + ")";
            }

            // Asked for, since a loopback client has no mix format of its own.
            rate = sampleRate > 0.0 ? sampleRate : 48000.0;
            WAVEFORMATEX format {};
            format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            format.nChannels = 2;
            format.nSamplesPerSec = (DWORD) juce::roundToInt (rate);
            format.wBitsPerSample = 32;
            format.nBlockAlign = (WORD) (format.nChannels * format.wBitsPerSample / 8);
            format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

            constexpr REFERENCE_TIME twentyMilliseconds = 200000;
            result = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                         AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK
                                           | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                         twentyMilliseconds, 0, &format, nullptr);

            if (SUCCEEDED (result))
            {
                packetReady = CreateEventW (nullptr, FALSE, FALSE, nullptr);
                result = client->SetEventHandle (packetReady);
            }

            if (SUCCEEDED (result))
                result = client->GetService (__uuidof (IAudioCaptureClient), reinterpret_cast<void**> (&capture));

            if (FAILED (result) || capture == nullptr)
            {
                release();
                return "Could not listen to " + appName + " (" + hex (result) + ")";
            }

            sampleRate = rate;
            blockSize = juce::jmax (64, juce::roundToInt (rate / 100.0));
            scratchSize = juce::jmax (16384, blockSize * 16);
            left.allocate ((size_t) scratchSize, true);
            right.allocate ((size_t) scratchSize, true);
            return {};
        }

        void start (Sink& sinkToUse) override
        {
            if (client == nullptr || worker != nullptr)
                return;

            sink = &sinkToUse;

            if (FAILED (client->Start()))
                return;

            worker = std::make_unique<Worker> (*this);
            worker->startRealtimeThread (juce::Thread::RealtimeOptions().withPriority (8));
        }

        void stop() override
        {
            if (worker != nullptr)
            {
                worker->signalThreadShouldExit();
                worker->stopThread (2000);
                worker.reset();

                if (client != nullptr)
                    client->Stop();
            }

            sink = nullptr;
        }

    private:
        /** The top of the app's tree: one playing, if any is. */
        int findTarget() const
        {
            const auto processes = snapshotProcesses();
            int quiet = 0;

            for (const auto& session : audioSessions())
            {
                const auto root = rootOfSameProgram (session.pid, processes);

                if (exeOf (root, processes).toLowerCase() != appId)
                    continue;

                if (session.playing)
                    return root;

                if (quiet == 0)
                    quiet = root;
            }

            if (quiet != 0)
                return quiet;

            // Running with no sound open yet: its tree is heard once it has.
            for (const auto& entry : processes)
                if (entry.exeName.toLowerCase() == appId && rootOfSameProgram (entry.pid, processes) == entry.pid)
                    return entry.pid;

            return 0;
        }

        void release()
        {
            if (capture != nullptr)
                capture->Release();

            if (client != nullptr)
                client->Release();

            if (packetReady != nullptr)
                CloseHandle (packetReady);

            if (process != nullptr)
                CloseHandle (process);

            capture = nullptr;
            client = nullptr;
            packetReady = nullptr;
            process = nullptr;
        }

        void deliver (const float* interleaved, int frames, bool silent)
        {
            while (frames > 0)
            {
                const auto chunk = juce::jmin (frames, scratchSize);

                if (silent || interleaved == nullptr)
                {
                    juce::FloatVectorOperations::clear (left.get(), chunk);
                    juce::FloatVectorOperations::clear (right.get(), chunk);
                }
                else
                {
                    for (int i = 0; i < chunk; ++i)
                    {
                        left[i] = interleaved[2 * i];
                        right[i] = interleaved[2 * i + 1];
                    }

                    interleaved += 2 * chunk;
                }

                const float* stereo[] = { left.get(), right.get() };
                sink->deliver (stereo, chunk);
                frames -= chunk;
            }
        }

        void run (juce::Thread& thread)
        {
            ComScope com;
            auto delivered = juce::Time::getMillisecondCounterHiRes();

            while (! thread.threadShouldExit())
            {
                // The app gone: nothing more, and the endpoint sees it stop.
                if (process != nullptr && WaitForSingleObject (process, 0) == WAIT_OBJECT_0)
                    return;

                // Quiet apps send nothing. As much silence as time has gone
                // by keeps the clock, and the ring as full as it was.
                if (WaitForSingleObject (packetReady, 15) != WAIT_OBJECT_0)
                {
                    const auto now = juce::Time::getMillisecondCounterHiRes();
                    const auto frames = juce::jmin (scratchSize, (int) ((now - delivered) * 0.001 * rate));

                    if (frames > 0)
                    {
                        deliver (nullptr, frames, true);
                        delivered += frames * 1000.0 / rate;
                    }

                    continue;
                }

                UINT32 waiting = 0;

                while (SUCCEEDED (capture->GetNextPacketSize (&waiting)) && waiting > 0)
                {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;

                    if (FAILED (capture->GetBuffer (&data, &frames, &flags, nullptr, nullptr)))
                        break;

                    deliver (reinterpret_cast<const float*> (data), (int) frames, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
                    capture->ReleaseBuffer (frames);
                }

                delivered = juce::Time::getMillisecondCounterHiRes();
            }
        }

        struct Worker final : juce::Thread
        {
            explicit Worker (LoopbackBackend& b) : juce::Thread ("OpenDJ app capture"), owner (b) {}
            void run() override { owner.run (*this); }
            LoopbackBackend& owner;
        };

        juce::String appId, appName;
        IAudioClient* client = nullptr;
        IAudioCaptureClient* capture = nullptr;
        HANDLE packetReady = nullptr, process = nullptr;
        Sink* sink = nullptr;
        juce::HeapBlock<float> left, right;
        double rate = 48000.0;
        int scratchSize = 0;
        std::unique_ptr<Worker> worker;
    };
}

//==============================================================================

bool isSupported()
{
    return loopbackAvailable();
}

juce::String whyNotSupported()
{
    return loopbackAvailable() ? juce::String() : "Hearing another application needs Windows 11";
}

std::vector<App> listApps()
{
    if (! loopbackAvailable())
        return {};

    const auto processes = snapshotProcesses();
    const auto own = (int) GetCurrentProcessId();
    std::vector<ProcessInfo> infos;
    std::map<int, juce::String> names;

    for (const auto& session : audioSessions())
    {
        const auto root = rootOfSameProgram (session.pid, processes);

        if (root == own || session.pid == own)
            continue;

        const auto exe = exeOf (root, processes);

        if (exe.isEmpty())
            continue;

        if (names.find (root) == names.end())
            names[root] = describeProgram (root, exe);

        infos.push_back ({ root, exe.toLowerCase(), names[root], session.playing });
    }

    return groupByOwner (infos, ownExe());
}

juce::String displayNameOf (const juce::String& appId)
{
    if (appId == getEverythingId())
        return "Every other application";

    for (const auto& app : listApps())
        if (app.id == appId)
            return app.name;

    return appId.upToLastOccurrenceOf (".", false, false);
}

std::unique_ptr<juce::AudioIODevice> createDevice (const juce::String& appId, const juce::String& displayName)
{
    return std::make_unique<CaptureDevice> (displayName, std::make_unique<LoopbackBackend> (appId, displayName));
}

} // namespace opendj::appcapture
