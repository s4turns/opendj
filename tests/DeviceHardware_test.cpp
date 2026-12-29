/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "core/DeviceEndpoint.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <iostream>
#include <thread>

using namespace opendj;

/*  Two real sound cards playing together (#66), for checking by hand: hidden,
    so it never runs unless asked for, and needs the devices named.

        OPENDJ_HW_MASTER="DJ-202 Audio" OPENDJ_HW_OTHER="Built-in Output" \
        OPENDJ_HW_SECONDS=3600 opendj-tests "[.hardware]"

    The master device's callback writes a block of silence into an endpoint on
    the other device, as the engine's does, and every minute the endpoint says
    how often it has run dry, dropped a block or skipped a backlog, each of
    which would be a click, and how far apart it has found the two clocks.
    Silence, so that nobody has to listen to an hour of it: the ring counts
    the same whatever is in it. */

namespace
{
    juce::String environment (const char* name, const juce::String& fallback = {})
    {
        return juce::SystemStats::getEnvironmentVariable (name, fallback);
    }

    struct Feeder final : juce::AudioIODeviceCallback
    {
        explicit Feeder (DeviceEndpoint& e) : endpoint (e) {}

        void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* outputs, int numOutputs,
                                               int numSamples, const juce::AudioIODeviceCallbackContext&) override
        {
            for (int ch = 0; ch < numOutputs; ++ch)
                if (outputs[ch] != nullptr)
                    juce::FloatVectorOperations::clear (outputs[ch], numSamples);

            const auto n = juce::jmin (numSamples, (int) silence.size());
            const float* stereo[] = { silence.data(), silence.data() };
            endpoint.write (stereo, n, DriftRing<>::now());
            ++callbacks;
        }

        void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
        void audioDeviceStopped() override {}

        DeviceEndpoint& endpoint;
        std::vector<float> silence = std::vector<float> (8192, 0.0f);
        std::atomic<long long> callbacks { 0 };
    };
}

TEST_CASE ("two real devices play together for as long as asked", "[.hardware]")
{
    const auto masterName = environment ("OPENDJ_HW_MASTER");
    const auto otherName = environment ("OPENDJ_HW_OTHER");
    const auto typeName = environment ("OPENDJ_HW_TYPE", "CoreAudio");
    const auto seconds = environment ("OPENDJ_HW_SECONDS", "60").getIntValue();

    if (masterName.isEmpty() || otherName.isEmpty())
        SKIP ("OPENDJ_HW_MASTER and OPENDJ_HW_OTHER name the two devices");

    juce::ScopedJuceInitialiser_GUI scoped;
    juce::AudioDeviceManager manager;
    manager.initialise (0, 2, nullptr, false);

    for (auto* type : manager.getAvailableDeviceTypes())
        type->scanForDevices();

    manager.setCurrentAudioDeviceType (typeName, true);
    auto setup = manager.getAudioDeviceSetup();
    setup.outputDeviceName = masterName;
    setup.inputDeviceName = {};
    setup.useDefaultOutputChannels = true;
    REQUIRE (manager.setAudioDeviceSetup (setup, true).isEmpty());

    auto* master = manager.getCurrentAudioDevice();
    REQUIRE (master != nullptr);

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output,
        [&] (const DeviceEndpoint::Choice& choice, DeviceEndpoint::Direction, juce::String& error) -> std::unique_ptr<juce::AudioIODevice>
        {
            for (auto* type : manager.getAvailableDeviceTypes())
                if (type->getTypeName() == choice.typeName)
                    return std::unique_ptr<juce::AudioIODevice> (type->createDevice (choice.deviceName, {}));

            error = "no such type";
            return nullptr;
        });

    endpoint.setMasterFormat (master->getCurrentSampleRate(), master->getCurrentBufferSizeSamples());
    REQUIRE (endpoint.choose ({ typeName, otherName, 0 }).isEmpty());

    Feeder feeder (endpoint);
    manager.addAudioCallback (&feeder);

    std::cout << "master " << master->getName() << " at " << master->getCurrentSampleRate() << " Hz, "
              << master->getCurrentBufferSizeSamples() << " samples; other " << otherName << " at "
              << endpoint.getDeviceSampleRate() << " Hz; " << juce::roundToInt (endpoint.getLatencySeconds() * 1000.0)
              << " ms behind" << std::endl;

    for (int s = 1; s <= seconds; ++s)
    {
        std::this_thread::sleep_for (std::chrono::seconds (1));
        endpoint.checkHealth (DriftRing<>::now());

        if (s % 60 == 0 || s == seconds)
            std::cout << juce::String (s / 60).paddedLeft ('0', 2) << ":" << juce::String (s % 60).paddedLeft ('0', 2)
                      << "  dropouts " << endpoint.getDropouts() << "  drops " << endpoint.getDrops()
                      << "  skips " << endpoint.getSkips() << "  clocks apart "
                      << juce::String (endpoint.getClockCorrection() * 1.0e6, 1) << " ppm"
                      << (endpoint.getState() == DeviceEndpoint::State::running ? "" : "  NOT RUNNING")
                      << std::endl;
    }

    manager.removeAudioCallback (&feeder);
    const auto running = endpoint.getState() == DeviceEndpoint::State::running;
    endpoint.close();

    CHECK (running);
    CHECK (feeder.callbacks.load() > 0);
    CHECK (endpoint.getDropouts() <= 1);       // the first block may find it not yet primed
    CHECK (endpoint.getDrops() == 0);
    CHECK (endpoint.getSkips() == 0);
}
