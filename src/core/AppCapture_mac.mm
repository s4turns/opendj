/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/AppCapture.h"

#import <AppKit/AppKit.h>
#import <CoreAudio/AudioHardware.h>
#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>

#include <dlfcn.h>
#include <unistd.h>

#include <mutex>

/*  A Core Audio process tap (#66). The tap is a mix of what the chosen
    processes play; it is heard through a private aggregate device made only
    for it, which runs on the clock of the system's output device, and whose
    input is the tap. Neither the tap nor the device appears anywhere else,
    and both go when OpenDJ closes it.

    The processes are found again every second, so a browser that starts a
    new helper for a new tab is still heard whole. Written without ARC, as
    the rest of the build is. */

namespace opendj::appcapture
{

namespace
{
    // Process taps came in 14.2; 14.4 is the first where macOS asks for the
    // system-audio permission rather than refusing quietly.
    bool tapsAvailable()
    {
        if (@available (macOS 14.4, *))
            return true;

        return false;
    }

    template <typename Value>
    bool getProperty (AudioObjectID object, AudioObjectPropertySelector selector, Value& value,
                      AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal)
    {
        const AudioObjectPropertyAddress address { selector, scope, kAudioObjectPropertyElementMain };
        auto size = (UInt32) sizeof (Value);
        return AudioObjectGetPropertyData (object, &address, 0, nullptr, &size, &value) == noErr;
    }

    std::vector<AudioObjectID> processObjects()
    {
        const AudioObjectPropertyAddress address { kAudioHardwarePropertyProcessObjectList,
                                                   kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        UInt32 size = 0;

        if (AudioObjectGetPropertyDataSize (kAudioObjectSystemObject, &address, 0, nullptr, &size) != noErr)
            return {};

        std::vector<AudioObjectID> objects (size / sizeof (AudioObjectID));

        if (objects.empty()
            || AudioObjectGetPropertyData (kAudioObjectSystemObject, &address, 0, nullptr, &size, objects.data()) != noErr)
            return {};

        objects.resize (size / sizeof (AudioObjectID));
        return objects;
    }

    /** The process that answers for another: the app for an XPC helper, such
        as Safari's for its media process. Not public, so looked up and done
        without where it is missing. */
    pid_t responsibleFor (pid_t pid)
    {
        using Function = pid_t (*) (pid_t);
        static const auto function = (Function) dlsym (RTLD_DEFAULT, "responsibility_get_pid_responsible_for_pid");

        if (function == nullptr)
            return pid;

        const auto responsible = function (pid);
        return responsible > 0 ? responsible : pid;
    }

    juce::String toJuce (NSString* text)
    {
        return text != nil ? juce::String::fromUTF8 ([text UTF8String]) : juce::String();
    }

    struct Process
    {
        AudioObjectID object = kAudioObjectUnknown;
        ProcessInfo info;
    };

    /** Every process with sound open, and the app each belongs to. */
    std::vector<Process> audioProcesses()
    {
        std::vector<Process> processes;

        @autoreleasepool
        {
            for (auto object : processObjects())
            {
                pid_t pid = 0;
                UInt32 running = 0;

                if (! getProperty (object, kAudioProcessPropertyPID, pid))
                    continue;

                getProperty (object, kAudioProcessPropertyIsRunningOutput, running);

                Process process;
                process.object = object;
                process.info.pid = (int) pid;
                process.info.playing = running != 0;

                // An app the Dock shows, or the one responsible for this helper.
                for (auto candidate : { pid, responsibleFor (pid) })
                {
                    auto* app = [NSRunningApplication runningApplicationWithProcessIdentifier: candidate];

                    if (app != nil && app.activationPolicy == NSApplicationActivationPolicyRegular && app.bundleIdentifier != nil)
                    {
                        process.info.ownerId = toJuce (app.bundleIdentifier);
                        process.info.ownerName = toJuce (app.localizedName);
                        break;
                    }
                }

                processes.push_back (process);
            }
        }

        return processes;
    }

    juce::String ownBundleId()
    {
        @autoreleasepool
        {
            return toJuce ([[NSBundle mainBundle] bundleIdentifier]);
        }
    }

    juce::String describe (OSStatus status)
    {
        // Most Core Audio errors are four characters.
        const auto code = (uint32_t) status;
        char text[5] = { (char) (code >> 24), (char) (code >> 16), (char) (code >> 8), (char) code, 0 };

        for (int i = 0; i < 4; ++i)
            if (text[i] < 32 || text[i] > 126)
                return juce::String ((int) status);

        return "'" + juce::String (text) + "'";
    }

    //==============================================================================

    class TapBackend final : public Backend
    {
    public:
        TapBackend (const juce::String& id, const juce::String& name) : appId (id), appName (name) {}

        ~TapBackend() override
        {
            stop();
            destroy();
        }

        juce::String open (double& sampleRate, int& blockSize) override
        {
            if (@available (macOS 14.4, *))
            {
                destroy();

                @autoreleasepool
                {
                    tapped = matchingObjects();

                    // macOS runs no IO for a tap of nothing, so the endpoint
                    // would see a device that never calls back. Refused
                    // instead, and tried again until the app plays.
                    if (tapped.empty() && ! everything())
                        return appName + " is not running";
                    description = everything() ? [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses: objectArray (tapped)]
                                               : [[CATapDescription alloc] initStereoMixdownOfProcesses: objectArray (tapped)];
                    description.name = @"OpenDJ aux";
                    description.privateTap = YES;
                    description.muteBehavior = CATapUnmuted;

                    if (const auto status = AudioHardwareCreateProcessTap (description, &tap); status != noErr)
                    {
                        destroy();
                        return "macOS would not let OpenDJ hear " + appName + " (" + describe (status) + ")";
                    }

                    AudioStreamBasicDescription format {};

                    if (! getProperty (tap, kAudioTapPropertyFormat, format) || format.mSampleRate <= 0.0)
                    {
                        destroy();
                        return "The tap on " + appName + " has no format";
                    }

                    tapRate = format.mSampleRate;

                    AudioObjectID output = kAudioObjectUnknown;
                    CFStringRef outputUid = nullptr;

                    if (! getProperty (kAudioObjectSystemObject, kAudioHardwarePropertyDefaultSystemOutputDevice, output)
                        || ! getProperty (output, kAudioDevicePropertyDeviceUID, outputUid) || outputUid == nullptr)
                    {
                        destroy();
                        return "There is no output device for the tap to run on";
                    }

                    // The output device gives the aggregate its clock; the
                    // tap is its input.
                    auto* outputUidString = (NSString*) outputUid;
                    NSDictionary* settings = @{
                        @kAudioAggregateDeviceNameKey: @"OpenDJ aux",
                        @kAudioAggregateDeviceUIDKey: [[NSUUID UUID] UUIDString],
                        @kAudioAggregateDeviceMainSubDeviceKey: outputUidString,
                        @kAudioAggregateDeviceIsPrivateKey: @YES,
                        @kAudioAggregateDeviceIsStackedKey: @NO,
                        @kAudioAggregateDeviceTapAutoStartKey: @YES,
                        @kAudioAggregateDeviceSubDeviceListKey: @[ @{ @kAudioSubDeviceUIDKey: outputUidString } ],
                        @kAudioAggregateDeviceTapListKey: @[ @{ @kAudioSubTapDriftCompensationKey: @YES,
                                                                @kAudioSubTapUIDKey: [description.UUID UUIDString] } ]
                    };

                    const auto status = AudioHardwareCreateAggregateDevice ((CFDictionaryRef) settings, &aggregate);
                    CFRelease (outputUid);

                    if (status != noErr)
                    {
                        destroy();
                        return "Could not make a device to hear " + appName + " through (" + describe (status) + ")";
                    }
                }

                UInt32 frames = 512;
                getProperty (aggregate, kAudioDevicePropertyBufferFrameSize, frames);

                Float64 aggregateRate = 0.0;
                getProperty (aggregate, kAudioDevicePropertyNominalSampleRate, aggregateRate);

                sampleRate = aggregateRate > 0.0 ? aggregateRate : tapRate;
                blockSize = (int) juce::jmax (1u, frames);
                ioFrames = blockSize;

                scratchSize = juce::jmax (8192, blockSize * 8);
                left.allocate ((size_t) scratchSize, true);
                right.allocate ((size_t) scratchSize, true);

                if (const auto status = AudioDeviceCreateIOProcID (aggregate, ioProc, this, &proc); status != noErr)
                {
                    destroy();
                    return "Could not listen to the device for " + appName + " (" + describe (status) + ")";
                }

                return {};
            }

            return "Hearing another application needs macOS 14.4 or later";
        }

        void start (Sink& sinkToUse) override
        {
            if (aggregate == kAudioObjectUnknown || proc == nullptr || running)
                return;

            sink.store (&sinkToUse);

            if (AudioDeviceStart (aggregate, proc) == noErr)
            {
                running = true;
                watcher = std::make_unique<Watcher> (*this);
                watcher->startThread (juce::Thread::Priority::low);
            }
        }

        void stop() override
        {
            watcher.reset();

            if (running)
            {
                // Returns once the IOProc has run for the last time.
                AudioDeviceStop (aggregate, proc);
                running = false;
            }

            sink.store (nullptr);
        }

    private:
        bool everything() const { return appId == getEverythingId(); }

        static NSArray<NSNumber*>* objectArray (const std::vector<AudioObjectID>& objects)
        {
            auto* array = [NSMutableArray arrayWithCapacity: objects.size()];

            for (auto object : objects)
                [array addObject: [NSNumber numberWithUnsignedInt: object]];

            return array;
        }

        /** For one app, its processes; for everything, OpenDJ's own, which
            are left out. */
        std::vector<AudioObjectID> matchingObjects() const
        {
            const auto own = ownBundleId();
            std::vector<AudioObjectID> objects;

            for (const auto& process : audioProcesses())
            {
                const auto ours = process.info.pid == (int) getpid() || (own.isNotEmpty() && process.info.ownerId == own);

                if (everything() ? ours : (! ours && process.info.ownerId == appId))
                    objects.push_back (process.object);
            }

            std::sort (objects.begin(), objects.end());
            return objects;
        }

        /** A helper started or gone since the last look: the tap is told. */
        void refresh()
        {
            if (@available (macOS 14.4, *))
            {
                auto now = matchingObjects();

                if (now == tapped || description == nil)
                    return;

                @autoreleasepool
                {
                    description.processes = objectArray (now);
                    const AudioObjectPropertyAddress address { kAudioTapPropertyDescription,
                                                               kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
                    CATapDescription* value = description;

                    if (AudioObjectSetPropertyData (tap, &address, 0, nullptr, sizeof (value), &value) == noErr)
                        tapped = std::move (now);
                }
            }
        }

        void destroy()
        {
            if (@available (macOS 14.4, *))
            {
                if (proc != nullptr && aggregate != kAudioObjectUnknown)
                    AudioDeviceDestroyIOProcID (aggregate, proc);

                if (aggregate != kAudioObjectUnknown)
                    AudioHardwareDestroyAggregateDevice (aggregate);

                if (tap != kAudioObjectUnknown)
                    AudioHardwareDestroyProcessTap (tap);

                [description release];
            }

            proc = nullptr;
            aggregate = tap = kAudioObjectUnknown;
            description = nil;
            tapped.clear();
        }

        static OSStatus ioProc (AudioObjectID, const AudioTimeStamp*, const AudioBufferList* input, const AudioTimeStamp*,
                                AudioBufferList*, const AudioTimeStamp*, void* context)
        {
            static_cast<TapBackend*> (context)->heard (input);
            return noErr;
        }

        void heard (const AudioBufferList* input) noexcept
        {
            auto* target = sink.load();

            if (target == nullptr)
                return;

            // A tap with nothing to hear, an app not running, hands over
            // empty buffers. Silence is delivered instead, a block of it, so
            // the endpoint still has the clock and does not count it lost.
            if (input == nullptr || input->mNumberBuffers == 0 || input->mBuffers[input->mNumberBuffers - 1].mData == nullptr
                || input->mBuffers[input->mNumberBuffers - 1].mDataByteSize == 0)
            {
                deliverSilence (*target);
                return;
            }

            // The tap's stream comes after any inputs the output device has,
            // so it is the last buffer: two channels interleaved, or a pair
            // of buffers of one channel each.
            const auto& last = input->mBuffers[input->mNumberBuffers - 1];
            const auto channels = (int) juce::jmax (1u, last.mNumberChannels);
            auto frames = (int) (last.mDataByteSize / (sizeof (float) * (size_t) channels));
            frames = juce::jmin (frames, scratchSize);

            if (frames <= 0)
            {
                deliverSilence (*target);
                return;
            }

            const auto* samples = static_cast<const float*> (last.mData);

            if (channels >= 2)
            {
                for (int i = 0; i < frames; ++i)
                {
                    left[i] = samples[i * channels];
                    right[i] = samples[i * channels + 1];
                }
            }
            else if (input->mNumberBuffers >= 2 && input->mBuffers[input->mNumberBuffers - 2].mData != nullptr)
            {
                const auto& before = input->mBuffers[input->mNumberBuffers - 2];
                frames = juce::jmin (frames, (int) (before.mDataByteSize / sizeof (float)));
                juce::FloatVectorOperations::copy (left.get(), static_cast<const float*> (before.mData), frames);
                juce::FloatVectorOperations::copy (right.get(), samples, frames);
            }
            else
            {
                juce::FloatVectorOperations::copy (left.get(), samples, frames);
                juce::FloatVectorOperations::copy (right.get(), samples, frames);
            }

            const float* stereo[] = { left.get(), right.get() };
            target->deliver (stereo, frames);
        }

        void deliverSilence (Sink& target) noexcept
        {
            const auto frames = juce::jmin (ioFrames, scratchSize);
            juce::FloatVectorOperations::clear (left.get(), frames);
            juce::FloatVectorOperations::clear (right.get(), frames);
            const float* stereo[] = { left.get(), right.get() };
            target.deliver (stereo, frames);
        }

        struct Watcher final : juce::Thread
        {
            explicit Watcher (TapBackend& b) : juce::Thread ("OpenDJ app capture"), owner (b) {}
            ~Watcher() override { stopThread (2000); }

            void run() override
            {
                while (! threadShouldExit())
                {
                    wait (1000);

                    if (! threadShouldExit())
                        owner.refresh();
                }
            }

            TapBackend& owner;
        };

        juce::String appId, appName;
        AudioObjectID tap = kAudioObjectUnknown, aggregate = kAudioObjectUnknown;
        AudioDeviceIOProcID proc = nullptr;
        CATapDescription* description = nil;
        std::vector<AudioObjectID> tapped;
        std::atomic<Sink*> sink { nullptr };
        juce::HeapBlock<float> left, right;
        int scratchSize = 0, ioFrames = 512;
        double tapRate = 48000.0;
        bool running = false;
        std::unique_ptr<Watcher> watcher;
    };
}

//==============================================================================

bool isSupported()
{
    return tapsAvailable();
}

juce::String whyNotSupported()
{
    return tapsAvailable() ? juce::String() : "Hearing another application needs macOS 14.4 or later";
}

std::vector<App> listApps()
{
    if (! tapsAvailable())
        return {};

    std::vector<ProcessInfo> infos;

    for (const auto& process : audioProcesses())
        if (process.info.pid != (int) getpid())
            infos.push_back (process.info);

    return groupByOwner (infos, ownBundleId());
}

juce::String displayNameOf (const juce::String& appId)
{
    if (appId == getEverythingId())
        return "Every other application";

    for (const auto& app : listApps())
        if (app.id == appId)
            return app.name;

    // Not running: the name it has in the Finder.
    @autoreleasepool
    {
        auto* bundleId = [NSString stringWithUTF8String: appId.toRawUTF8()];

        if (bundleId != nil)
            if (auto* url = [[NSWorkspace sharedWorkspace] URLForApplicationWithBundleIdentifier: bundleId])
                if (auto* path = url.path)
                    return toJuce ([[[NSFileManager defaultManager] displayNameAtPath: path] stringByDeletingPathExtension]);
    }

    return appId;
}

std::unique_ptr<juce::AudioIODevice> createDevice (const juce::String& appId, const juce::String& displayName)
{
    return std::make_unique<CaptureDevice> (displayName, std::make_unique<TapBackend> (appId, displayName));
}

} // namespace opendj::appcapture
