/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "FakeAudioDevice.h"
#include "core/DeviceEndpoint.h"

#include <cmath>
#include <vector>

using namespace opendj;
using opendj::testing::FakeAudioDevice;

namespace
{
    constexpr double rate = 48000.0;
    constexpr int block = 512;

    /** The master's side: a tone on the left and its negative on the right,
        so a test can tell the two sides apart, written a block at a time. */
    struct Master
    {
        std::vector<float> left = std::vector<float> ((size_t) block);
        std::vector<float> right = std::vector<float> ((size_t) block);
        long long position = 0;

        void writeTo (DeviceEndpoint& endpoint)
        {
            for (int i = 0; i < block; ++i)
            {
                const auto v = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0
                                                        * (double) (position + i) / rate));
                left[(size_t) i] = v;
                right[(size_t) i] = -v;
            }

            position += block;
            const float* stereo[] = { left.data(), right.data() };
            endpoint.write (stereo, block, DriftRing<>::now());
        }
    };

    float loudest (const std::vector<float>& samples)
    {
        float peak = 0.0f;

        for (auto v : samples)
            peak = std::max (peak, std::abs (v));

        return peak;
    }

    /** Master and device taking turns, a block each. */
    void play (DeviceEndpoint& endpoint, Master& master, FakeAudioDevice::Registry& devices, int blocks)
    {
        for (int i = 0; i < blocks; ++i)
        {
            master.writeTo (endpoint);
            devices.tickAll();
        }
    }

    DeviceEndpoint::Choice choice (const juce::String& name, int firstChannel = 0)
    {
        return { "Fake", name, firstChannel };
    }
}

TEST_CASE ("an output endpoint plays the master's bus on the pair it was given", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Headset", 4);

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Headset", 2)).isEmpty());
    REQUIRE (endpoint.getState() == DeviceEndpoint::State::running);

    Master master;
    play (endpoint, master, devices, 40);

    auto* device = devices.device ("Headset");
    REQUIRE (device != nullptr);

    const auto left = device->lastPlayed (2, (size_t) block);
    const auto right = device->lastPlayed (3, (size_t) block);
    CHECK (loudest (left) > 0.4f);

    // The sides are where they were: the right is the left turned over.
    float worst = 0.0f;

    for (size_t i = 0; i < left.size(); ++i)
        worst = std::max (worst, std::abs (left[i] + right[i]));

    CHECK (worst < 1.0e-5f);

    // And the device's other outputs were never opened.
    CHECK (device->lastPlayed (0, 16).empty());
    CHECK (device->lastPlayed (1, 16).empty());
    CHECK (endpoint.getDropouts() == 0);
}

TEST_CASE ("an output endpoint folds both sides into a device's last single output", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Speaker", 3);

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Speaker", 2)).isEmpty());

    Master master;
    play (endpoint, master, devices, 40);

    // Left and its negative, halved together, are silence: proof both sides
    // are in it, rather than one of them alone.
    CHECK (loudest (devices.device ("Speaker")->lastPlayed (2, (size_t) block)) < 1.0e-5f);
}

TEST_CASE ("an output endpoint says when its device is not there, and opens it when it is", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);

    const auto error = endpoint.choose (choice ("Headset"));
    CHECK (error.contains ("not connected"));
    CHECK (endpoint.getState() == DeviceEndpoint::State::failed);

    // Writing to it meanwhile goes nowhere, and does no harm.
    Master master;
    master.writeTo (endpoint);

    devices.plugIn ("Headset");
    const auto now = DriftRing<>::now();

    endpoint.checkHealth (now + DeviceEndpoint::retryInterval + 0.1);
    CHECK (endpoint.getState() == DeviceEndpoint::State::running);

    play (endpoint, master, devices, 40);
    CHECK (loudest (devices.device ("Headset")->lastPlayed (0, (size_t) block)) > 0.4f);
}

TEST_CASE ("an output endpoint whose device stops calling back is lost, and comes back by itself", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Headset");

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Headset")).isEmpty());

    Master master;
    play (endpoint, master, devices, 20);

    // Unplugged: no more callbacks, and no longer listed.
    devices.unplug ("Headset");
    const auto now = DriftRing<>::now();

    // The master keeps writing, as it would, and is never held up.
    for (int i = 0; i < 400; ++i)
        master.writeTo (endpoint);

    endpoint.checkHealth (now + DeviceEndpoint::silenceBeforeLost + 0.1);
    CHECK (endpoint.getState() == DeviceEndpoint::State::lost);
    CHECK (endpoint.getProblem().contains ("stopped"));
    CHECK (devices.device ("Headset") == nullptr);     // closed

    // Still away at the next try: still lost, for the same reason.
    endpoint.checkHealth (now + 5.0);
    CHECK (endpoint.getState() == DeviceEndpoint::State::lost);
    CHECK (endpoint.getProblem().contains ("stopped"));

    devices.plugIn ("Headset");
    endpoint.checkHealth (now + 8.0);
    CHECK (endpoint.getState() == DeviceEndpoint::State::running);

    play (endpoint, master, devices, 40);
    CHECK (loudest (devices.device ("Headset")->lastPlayed (0, (size_t) block)) > 0.4f);
}

TEST_CASE ("an output endpoint whose device reports an error is lost", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Headset");

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Headset")).isEmpty());

    devices.device ("Headset")->reportError();
    endpoint.checkHealth (DriftRing<>::now());
    CHECK (endpoint.getState() == DeviceEndpoint::State::lost);
}

TEST_CASE ("an output endpoint keeps playing when the master changes its rate", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Headset", 2, 48000.0, 256);

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Headset")).isEmpty());

    Master master;
    play (endpoint, master, devices, 20);

    // The master reopened at 44.1 kHz: the device is restarted around a new
    // ring, and is the same device, not reopened.
    endpoint.setMasterFormat (44100.0, block);
    CHECK (devices.opens == 1);
    CHECK (endpoint.getState() == DeviceEndpoint::State::running);

    for (int i = 0; i < 80; ++i)
    {
        master.writeTo (endpoint);
        devices.tickAll();
        devices.tickAll();      // a 256 sample device calls back twice a block
    }

    CHECK (loudest (devices.device ("Headset")->lastPlayed (0, 256)) > 0.4f);
}

TEST_CASE ("choosing the device an output endpoint already plays on does not reopen it", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Headset");

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Headset")).isEmpty());
    REQUIRE (endpoint.choose (choice ("Headset")).isEmpty());
    CHECK (devices.opens == 1);

    // An empty choice closes it.
    endpoint.choose ({});
    CHECK (endpoint.getState() == DeviceEndpoint::State::off);
    CHECK (devices.device ("Headset") == nullptr);
}

TEST_CASE ("closing an output endpoint keeps what was chosen", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Headset");

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::output, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Headset", 0)).isEmpty());

    endpoint.close();
    CHECK (endpoint.getState() == DeviceEndpoint::State::off);
    CHECK (devices.device ("Headset") == nullptr);
    CHECK (endpoint.getChoice().deviceName == "Headset");

    // And a closed endpoint is not retried behind anyone's back.
    endpoint.checkHealth (DriftRing<>::now() + 60.0);
    CHECK (endpoint.getState() == DeviceEndpoint::State::off);
}

//==============================================================================
// Listening in.

namespace
{
    /** The master's side of an input endpoint: reads a block, as the
        engine's callback would, and keeps it. */
    struct Listener
    {
        std::vector<float> left = std::vector<float> ((size_t) block);
        std::vector<float> right = std::vector<float> ((size_t) block);

        void readFrom (DeviceEndpoint& endpoint)
        {
            float* stereo[] = { left.data(), right.data() };
            endpoint.read (stereo, block, DriftRing<>::now());
        }
    };

    void listen (DeviceEndpoint& endpoint, Listener& master, FakeAudioDevice::Registry& devices, int blocks)
    {
        for (int i = 0; i < blocks; ++i)
        {
            devices.tickAll();
            master.readFrom (endpoint);
        }
    }
}

TEST_CASE ("an input endpoint hands the master what the pair it was given heard", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugInMic ("Interface", 4);

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::input, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("Interface", 2)).isEmpty());
    REQUIRE (endpoint.getState() == DeviceEndpoint::State::running);

    Listener master;
    listen (endpoint, master, devices, 60);

    // Inputs 3 and 4 of the device, by the levels of their tones.
    using Fake = FakeAudioDevice;
    CHECK (std::abs (loudest (master.left) - Fake::levelOfInput (2)) < 0.01f);
    CHECK (std::abs (loudest (master.right) - Fake::levelOfInput (3)) < 0.01f);
    CHECK (endpoint.getDropouts() == 0);
    CHECK (endpoint.getLatencySeconds() > 0.0);
}

TEST_CASE ("an input endpoint on a device's last single input leaves the other side silent", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugInMic ("USB mic", 1);

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::input, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("USB mic")).isEmpty());

    Listener master;
    listen (endpoint, master, devices, 60);

    CHECK (std::abs (loudest (master.left) - FakeAudioDevice::levelOfInput (0)) < 0.01f);
    CHECK (loudest (master.right) < 1.0e-9f);
}

TEST_CASE ("an input endpoint whose device goes away gives the master silence, and comes back", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugInMic ("USB mic");

    DeviceEndpoint endpoint (DeviceEndpoint::Direction::input, devices.opener());
    endpoint.setMasterFormat (rate, block);
    REQUIRE (endpoint.choose (choice ("USB mic")).isEmpty());

    Listener master;
    listen (endpoint, master, devices, 40);
    REQUIRE (loudest (master.left) > 0.4f);

    // Unplugged: the device stops calling back, and the master, reading on,
    // runs the ring dry and hears silence, without waiting for anything.
    devices.unplug ("USB mic");
    const auto now = DriftRing<>::now();

    for (int i = 0; i < 10; ++i)
        master.readFrom (endpoint);

    CHECK (loudest (master.left) < 1.0e-9f);

    endpoint.checkHealth (now + DeviceEndpoint::silenceBeforeLost + 0.1);
    CHECK (endpoint.getState() == DeviceEndpoint::State::lost);
    master.readFrom (endpoint);
    CHECK (loudest (master.left) < 1.0e-9f);

    devices.plugInMic ("USB mic");
    endpoint.checkHealth (now + 5.0);
    CHECK (endpoint.getState() == DeviceEndpoint::State::running);

    listen (endpoint, master, devices, 40);
    CHECK (loudest (master.left) > 0.4f);
}

TEST_CASE ("an endpoint only goes the way it was made to", "[endpoint]")
{
    FakeAudioDevice::Registry devices;
    devices.plugIn ("Both ways", 2, rate, block, 2);

    // Reading from one that plays out gives silence; writing to one that
    // listens in is ignored; and each opens only its own side of the device.
    DeviceEndpoint out (DeviceEndpoint::Direction::output, devices.opener());
    out.setMasterFormat (rate, block);
    REQUIRE (out.choose (choice ("Both ways")).isEmpty());

    Listener master;
    std::fill (master.left.begin(), master.left.end(), 9.0f);
    master.readFrom (out);
    CHECK (loudest (master.left) < 1.0e-9f);
    CHECK (devices.device ("Both ways")->getActiveInputChannels().isZero());
    out.choose ({});

    DeviceEndpoint in (DeviceEndpoint::Direction::input, devices.opener());
    in.setMasterFormat (rate, block);
    REQUIRE (in.choose (choice ("Both ways")).isEmpty());

    Master player;

    for (int i = 0; i < 20; ++i)
    {
        player.writeTo (in);
        devices.tickAll();
    }

    CHECK (devices.device ("Both ways")->getActiveOutputChannels().isZero());
    CHECK (devices.device ("Both ways")->lastPlayed (0, 16).empty());
}
