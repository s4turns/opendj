/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/DriftRing.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <functional>
#include <memory>

namespace opendj
{

/** A bus played on a device of its own, such as the headphones on a laptop's
    jack while the master goes out of a controller (#66).

    The engine's own device stays the one whose callback does the work. This
    one is fed from that callback through a DriftRing and runs on its own
    clock: the master writes a block whenever it renders one, and this
    device's callback reads whatever it needs, resampled to its own rate.
    Neither waits for the other. If this device stalls, goes away or is
    unplugged, the ring fills and the master's writes are dropped, and the
    master carries on exactly as before.

    Choosing, opening and closing happen on the message thread. A timer there
    calls checkHealth, which notices a device that has stopped calling back
    and tries again every couple of seconds until it returns, so unplugging
    the headphones and plugging them back in brings them back by itself. */
class DeviceEndpoint final : private juce::AudioIODeviceCallback
{
public:
    /** Which device, and the first of the two outputs to play on. */
    struct Choice
    {
        juce::String typeName, deviceName;
        int firstChannel = 0;

        bool isEmpty() const noexcept { return deviceName.isEmpty(); }

        bool operator== (const Choice& other) const noexcept
        {
            return typeName == other.typeName && deviceName == other.deviceName
                && firstChannel == other.firstChannel;
        }
    };

    enum class State
    {
        off,        // nothing chosen
        running,
        lost,       // chosen, and it was playing, but has stopped calling back or gone away
        failed      // chosen, and could not be opened; tried again from checkHealth
    };

    /** Makes a device from a type name and a device name, or answers null and
        says why. Given to the endpoint so tests can hand it a device of their
        own; the engine's looks the name up among its device manager's types. */
    using Opener = std::function<std::unique_ptr<juce::AudioIODevice> (const Choice&, juce::String& error)>;

    explicit DeviceEndpoint (Opener opener);
    ~DeviceEndpoint() override;

    /** Replaces how devices are opened, for the next one. */
    void setOpener (Opener newOpener) { opener = std::move (newOpener); }

    //==========================================================================
    // The message thread.

    /** The rate and block size the master renders at, which the ring is built
        for. Restarts the device if one is running. */
    void setMasterFormat (double sampleRate, int blockSize);

    /** Plays on this device from now on, or on none with an empty choice.
        Returns why it could not be opened, or an empty string; a device that
        could not be opened is still the choice, and is tried again. */
    juce::String choose (const Choice& choice);

    Choice getChoice() const { return choice; }

    /** Closes the device but keeps the choice, for shutting down: what was
        chosen is still there to be saved. */
    void close();
    State getState() const noexcept { return state.load (std::memory_order_relaxed); }

    /** Why the device is not playing, when it is not. */
    juce::String getProblem() const { return problem; }

    /** Notices a device that has stopped calling back, and retries one that
        is lost or failed. From a timer, a few times a second. */
    void checkHealth (double nowSeconds);

    /** How much later than the master this device plays: the ring, and the
        device's own output latency. */
    double getLatencySeconds() const noexcept { return latencySeconds.load (std::memory_order_relaxed); }

    /** The times the device ran dry and played silence. */
    int getDropouts() const noexcept { return ring.getUnderruns(); }

    /** The rate this device opened at, or 0 with none. */
    double getDeviceSampleRate() const noexcept { return deviceRate.load (std::memory_order_relaxed); }

    //==========================================================================
    // The master's audio thread.

    /** Hands the endpoint a block of a stereo bus. Never waits: while the
        device is being changed, or with none, the block is simply not sent. */
    void write (const float* const* stereo, int numSamples, double timeSeconds) noexcept;

    /** How long a device may go without calling back before it counts as
        lost, and how long to wait between attempts to open it again. */
    static constexpr double silenceBeforeLost = 1.0;
    static constexpr double retryInterval = 2.0;

private:
    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                           float* const* outputs, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void audioDeviceError (const juce::String& errorMessage) override;

    bool openDevice (double nowSeconds);
    void closeDevice();

    /** Keeps the master's writes out of the ring while it is rebuilt. Waits
        only for a write already under way, a few microseconds at most. */
    void stopWriter() noexcept;
    void startWriter() noexcept;

    Opener opener;
    Choice choice;
    std::unique_ptr<juce::AudioIODevice> device;
    juce::String problem;

    double writerRate = 48000.0;
    int writerBlock = 512;
    double lastAttempt = -1.0e9;

    DriftRing<> ring;

    // The device's callback's alone, sized when it opens: room to fold two
    // channels into one for a device with a single output.
    juce::HeapBlock<float> foldScratch;
    int foldScratchSize = 0;
    int playChannels = 0;       // 1 or 2, of the device's outputs from choice.firstChannel

    std::atomic<bool> accepting { false }, writing { false };
    std::atomic<State> state { State::off };
    std::atomic<double> lastCallback { 0.0 };
    std::atomic<bool> errorReported { false };
    std::atomic<double> latencySeconds { 0.0 };
    std::atomic<double> deviceRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeviceEndpoint)
};

} // namespace opendj
