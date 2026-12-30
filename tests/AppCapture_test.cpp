/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "core/AppCapture.h"
#include "core/DeviceEndpoint.h"

#include <cmath>
#include <iostream>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

using namespace opendj;
using namespace opendj::appcapture;

TEST_CASE ("a browser's helpers are one app, playing if any of them is", "[appcapture]")
{
    const std::vector<ProcessInfo> processes {
        { 10, "com.brave.Browser", "Brave Browser", false },
        { 11, "com.brave.Browser", "Brave Browser", true },     // the helper that plays
        { 20, "com.apple.Safari", "Safari", false },
        { 30, {}, {}, true },                                    // a daemon: no app
        { 40, "me.interdo.opendj", "OpenDJ", true },             // ourselves
        { 50, "com.apple.Music", "Music", true },
    };

    const auto apps = groupByOwner (processes, "me.interdo.opendj");

    REQUIRE (apps.size() == 3);

    // Playing first, then by name.
    CHECK (apps[0].id == "com.brave.Browser");
    CHECK (apps[0].playing);
    CHECK (apps[1].id == "com.apple.Music");
    CHECK (apps[2].id == "com.apple.Safari");
    CHECK_FALSE (apps[2].playing);
}

TEST_CASE ("an app with no name is called by its id", "[appcapture]")
{
    const auto apps = groupByOwner ({ { 1, "org.example.player", {}, false } }, {});

    REQUIRE (apps.size() == 1);
    CHECK (apps[0].name == "org.example.player");
}

TEST_CASE ("a process tree is captured from the top of its program", "[appcapture]")
{
    const std::vector<ProcessEntry> processes {
        { 4, 1, "explorer.exe" },
        { 100, 4, "chrome.exe" },          // the browser
        { 110, 100, "chrome.exe" },        // its audio service
        { 120, 110, "chrome.exe" },
        { 200, 4, "Spotify.exe" },
        { 300, 300, "loop.exe" },          // its own parent
        { 400, 401, "a.exe" },             // ids reused into a loop
        { 401, 400, "A.EXE" },
    };

    CHECK (rootOfSameProgram (120, processes) == 100);
    CHECK (rootOfSameProgram (110, processes) == 100);
    CHECK (rootOfSameProgram (100, processes) == 100);
    CHECK (rootOfSameProgram (200, processes) == 200);
    CHECK (rootOfSameProgram (300, processes) == 300);
    CHECK (rootOfSameProgram (999, processes) == 999);

    const auto looped = rootOfSameProgram (400, processes);
    CHECK ((looped == 400 || looped == 401));
}

TEST_CASE ("JACK ports are grouped by app, devices and monitors left out", "[appcapture]")
{
    const std::vector<PortInfo> ports {
        { "Built-in Audio Analog Stereo:capture_FL", true },
        { "Built-in Audio Analog Stereo:monitor_FL", false },
        { "Firefox:output_FR", false },
        { "Firefox:output_FL", false },
        { "OpenDJ:out_1", false },
        { "OpenDJ aux:spare", false },
        { "OpenDJ-alike:out_0", false },     // someone else's
        { "mpv:out_0", false },
        { "a:b:output_FL", false },          // a colon in the client's name
    };

    const auto apps = groupPorts (ports, "OpenDJ");

    REQUIRE (apps.size() == 4);
    CHECK (apps[0].id == "a:b");
    CHECK (apps[1].id == "Firefox");
    CHECK (apps[2].id == "mpv");
    CHECK (apps[3].id == "OpenDJ-alike");

    const auto firefox = portsOfClient (ports, "Firefox");
    REQUIRE (firefox.size() == 2);
    CHECK (firefox[0] == "Firefox:output_FL");      // left before right
    CHECK (firefox[1] == "Firefox:output_FR");

    CHECK (portsOfClient (ports, "Built-in Audio Analog Stereo").isEmpty());
}

namespace
{
    /** Two sides of a tone, as if heard from an app. */
    struct ToneBackend final : Backend
    {
        juce::String open (double& sampleRate, int& blockSize) override
        {
            sampleRate = 44100.0;
            blockSize = 256;
            return failWith;
        }

        void start (Sink& s) override { sink = &s; }
        void stop() override { sink = nullptr; ++stops; }

        void play (int numSamples)
        {
            std::vector<float> left ((size_t) numSamples, 0.25f), right ((size_t) numSamples, -0.5f);
            const float* stereo[] = { left.data(), right.data() };

            if (sink != nullptr)
                sink->deliver (stereo, numSamples);
        }

        juce::String failWith;
        Sink* sink = nullptr;
        int stops = 0;
    };

    struct Recorder final : juce::AudioIODeviceCallback
    {
        void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs, float* const*, int numOutputs,
                                               int numSamples, const juce::AudioIODeviceCallbackContext&) override
        {
            channels = numInputs;
            outputs = numOutputs;
            samples += numSamples;

            if (numInputs > 0)
                first = inputs[0][0];

            if (numInputs > 1)
                second = inputs[1][0];
        }

        void audioDeviceAboutToStart (juce::AudioIODevice*) override { ++starts; }
        void audioDeviceStopped() override { ++stopped; }

        int channels = -1, outputs = -1, samples = 0, starts = 0, stopped = 0;
        float first = 0.0f, second = 0.0f;
    };
}

TEST_CASE ("an app is a device of two inputs at the rate it is heard at", "[appcapture]")
{
    auto backend = std::make_unique<ToneBackend>();
    auto* tone = backend.get();
    CaptureDevice device ("Player", std::move (backend));

    CHECK (device.getTypeName() == getTypeName());
    CHECK (device.getInputChannelNames().size() == 2);
    CHECK (device.getOutputChannelNames().isEmpty());

    REQUIRE (device.open (juce::BigInteger (3), {}, 48000.0, 512).isEmpty());
    CHECK (device.isOpen());
    CHECK (std::abs (device.getCurrentSampleRate() - (44100.0)) < 1.0e-6);
    CHECK (device.getCurrentBufferSizeSamples() == 256);
    CHECK (device.getAvailableSampleRates().size() == 1);

    Recorder recorder;
    device.start (&recorder);
    CHECK (recorder.starts == 1);
    CHECK (device.isPlaying());

    tone->play (256);
    CHECK (recorder.channels == 2);
    CHECK (recorder.outputs == 0);
    CHECK (recorder.samples == 256);
    CHECK (std::abs (recorder.first - (0.25f)) < 1.0e-6);
    CHECK (std::abs (recorder.second - (-0.5f)) < 1.0e-6);

    device.stop();
    CHECK (recorder.stopped == 1);
    CHECK_FALSE (device.isPlaying());
    CHECK (tone->stops == 1);

    // Nothing reaches a callback that has been stopped.
    tone->play (256);
    CHECK (recorder.samples == 256);
}

TEST_CASE ("only the side asked for is handed over", "[appcapture]")
{
    auto backend = std::make_unique<ToneBackend>();
    auto* tone = backend.get();
    CaptureDevice device ("Player", std::move (backend));

    REQUIRE (device.open (juce::BigInteger (2), {}, 48000.0, 512).isEmpty());
    Recorder recorder;
    device.start (&recorder);
    tone->play (64);

    CHECK (recorder.channels == 1);
    CHECK (std::abs (recorder.first - (-0.5f)) < 1.0e-6);
    device.close();
}

TEST_CASE ("an app that cannot be heard says why and does not open", "[appcapture]")
{
    auto backend = std::make_unique<ToneBackend>();
    backend->failWith = "Not allowed";
    CaptureDevice device ("Player", std::move (backend));

    CHECK (device.open (juce::BigInteger (3), {}, 48000.0, 512) == "Not allowed");
    CHECK_FALSE (device.isOpen());

    Recorder recorder;
    device.start (&recorder);
    CHECK (recorder.starts == 0);

    CaptureDevice nowhere ("Nothing", nullptr);
    CHECK (nowhere.open (juce::BigInteger (3), {}, 48000.0, 512).isNotEmpty());
}

TEST_CASE ("an app heard through an endpoint comes out at the master's rate", "[appcapture][endpoint]")
{
    ToneBackend* tone = nullptr;

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::input,
        [&] (const DeviceEndpoint::Choice&, DeviceEndpoint::Direction, juce::String&) -> std::unique_ptr<juce::AudioIODevice>
        {
            auto backend = std::make_unique<ToneBackend>();
            tone = backend.get();
            return std::make_unique<CaptureDevice> ("Player", std::move (backend));
        });

    endpoint.setMasterFormat (48000.0, 512);
    REQUIRE (endpoint.choose ({ getTypeName(), "org.example.player", 0 }).isEmpty());
    REQUIRE (tone != nullptr);
    CHECK (std::abs (endpoint.getDeviceSampleRate() - (44100.0)) < 1.0e-6);

    // Half a second of the app, then half a second of the master reading.
    auto now = 100.0;

    std::vector<float> left (512), right (512);
    float* stereo[] = { left.data(), right.data() };
    auto lastLeft = 0.0f, lastRight = 0.0f;

    for (int block = 0; block < 200; ++block)
    {
        tone->play (256);

        if (block % 2 == 1)
        {
            now += 512.0 / 48000.0;
            endpoint.read (stereo, 512, now);
            lastLeft = left[511];
            lastRight = right[511];
        }
    }

    CHECK (std::abs (lastLeft - 0.25f) < 0.01f);
    CHECK (std::abs (lastRight + 0.5f) < 0.01f);
    endpoint.close();
}

TEST_CASE ("asking this system which apps have sound is safe", "[appcapture]")
{
    juce::ScopedJuceInitialiser_GUI scoped;

    // On a build machine with no sound card the list is empty; anywhere, it
    // is asked without failing, and says why when it cannot be.
    CHECK (isSupported() == whyNotSupported().isEmpty());

    for (const auto& app : listApps())
    {
        CHECK (app.id.isNotEmpty());
        CHECK (app.name.isNotEmpty());
        CHECK (app.id != getEverythingId());
    }

    CHECK (displayNameOf (getEverythingId()) == "Every other application");
}

/*  The real thing, by hand (#66): hears an app for a while and says how loud.

        OPENDJ_HW_APP=com.brave.Browser OPENDJ_HW_SECONDS=10 opendj-tests "[.hardware-app]"

    On macOS the terminal it runs from needs the system-audio permission, or
    the tap hears silence. */
TEST_CASE ("an app on this computer can be heard", "[.hardware-app]")
{
    const auto appId = juce::SystemStats::getEnvironmentVariable ("OPENDJ_HW_APP", {});
    const auto seconds = juce::SystemStats::getEnvironmentVariable ("OPENDJ_HW_SECONDS", "10").getIntValue();

    if (appId.isEmpty())
        SKIP ("OPENDJ_HW_APP names the app");

    if (! isSupported())
        SKIP (whyNotSupported().toStdString());

    juce::ScopedJuceInitialiser_GUI scoped;

    for (const auto& app : listApps())
        std::cout << (app.playing ? "  playing  " : "           ") << app.name << "  (" << app.id << ")" << std::endl;

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::input,
        [] (const DeviceEndpoint::Choice& choice, DeviceEndpoint::Direction, juce::String&)
        {
            return createDevice (choice.deviceName, displayNameOf (choice.deviceName));
        });

    endpoint.setMasterFormat (48000.0, 512);
    const auto error = endpoint.choose ({ getTypeName(), appId, 0 });
    INFO (error);
    REQUIRE (error.isEmpty());

    std::cout << "hearing " << displayNameOf (appId) << " at " << endpoint.getDeviceSampleRate() << " Hz" << std::endl;

    std::vector<float> left (512), right (512);
    float* stereo[] = { left.data(), right.data() };
    double sum = 0.0;
    long long count = 0;
    float peak = 0.0f;
    const auto start = DriftRing<>::now();

    while (DriftRing<>::now() - start < seconds)
    {
        std::this_thread::sleep_for (std::chrono::microseconds (10667));
        endpoint.read (stereo, 512, DriftRing<>::now());

        for (int i = 0; i < 512; ++i)
        {
            sum += left[(size_t) i] * left[(size_t) i] + right[(size_t) i] * right[(size_t) i];
            peak = juce::jmax (peak, std::abs (left[(size_t) i]), std::abs (right[(size_t) i]));
        }

        count += 1024;
        endpoint.checkHealth (DriftRing<>::now());
    }

    const auto rms = std::sqrt (sum / (double) juce::jmax (1LL, count));
    std::cout << "level " << juce::Decibels::gainToDecibels ((float) rms, -120.0f) << " dB RMS, peak "
              << juce::Decibels::gainToDecibels (peak, -120.0f) << " dB, state "
              << (endpoint.getState() == DeviceEndpoint::State::running ? "running" : "not running")
              << ", dropouts " << endpoint.getDropouts() << std::endl;

    CHECK (endpoint.getState() == DeviceEndpoint::State::running);
    endpoint.close();
}
