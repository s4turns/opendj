/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#pragma once

#include "core/DeviceEndpoint.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace opendj::testing
{

/** A sound card that plays only when a test says so: each tick() is one
    callback, and what it was asked to play is kept, by the device's own
    channel numbers. Its inputs hear a tone, a different one on each, at
    full scale times 0.5, 0.4, 0.3 and so on, so a test can tell which input
    reached it. */
class FakeAudioDevice final : public juce::AudioIODevice
{
public:
    struct Registry;

    FakeAudioDevice (Registry& owner, const juce::String& deviceName, int outputs, int inputs, double rate, int block)
        : juce::AudioIODevice (deviceName, "Fake"), registry (owner), numOutputs (outputs), numInputs (inputs),
          sampleRate (rate), blockSize (block)
    {
    }

    ~FakeAudioDevice() override;

    juce::StringArray getOutputChannelNames() override
    {
        juce::StringArray names;

        for (int i = 0; i < numOutputs; ++i)
            names.add ("Out " + juce::String (i + 1));

        return names;
    }

    juce::StringArray getInputChannelNames() override
    {
        juce::StringArray names;

        for (int i = 0; i < numInputs; ++i)
            names.add ("In " + juce::String (i + 1));

        return names;
    }

    /** The level of the tone each input hears. */
    static float levelOfInput (int channel) { return 0.5f - 0.1f * (float) channel; }

    /** What input `channel` hears at sample `n`. */
    static float heardOn (int channel, long long n, double rate)
    {
        return levelOfInput (channel)
             * (float) std::sin (2.0 * juce::MathConstants<double>::pi * (300.0 + 100.0 * channel) * (double) n / rate);
    }
    juce::Array<double> getAvailableSampleRates() override        { return { sampleRate }; }
    juce::Array<int> getAvailableBufferSizes() override           { return { blockSize }; }
    int getDefaultBufferSize() override                           { return blockSize; }

    juce::String open (const juce::BigInteger& inputs, const juce::BigInteger& outputs, double, int) override
    {
        active = outputs;
        activeInputs = inputs;
        opened = true;
        played.assign ((size_t) numOutputs, {});
        return {};
    }

    void close() override                                         { opened = false; }
    bool isOpen() override                                        { return opened; }

    void start (juce::AudioIODeviceCallback* newCallback) override
    {
        if (newCallback != nullptr)
            newCallback->audioDeviceAboutToStart (this);

        callback = newCallback;
    }

    void stop() override
    {
        if (auto* old = std::exchange (callback, nullptr))
            old->audioDeviceStopped();
    }

    bool isPlaying() override                                     { return callback != nullptr; }
    juce::String getLastError() override                          { return {}; }
    int getCurrentBufferSizeSamples() override                    { return blockSize; }
    double getCurrentSampleRate() override                        { return sampleRate; }
    int getCurrentBitDepth() override                             { return 32; }
    juce::BigInteger getActiveOutputChannels() const override     { return active; }
    juce::BigInteger getActiveInputChannels() const override      { return activeInputs; }
    int getOutputLatencyInSamples() override                      { return 0; }
    int getInputLatencyInSamples() override                       { return 0; }

    /** One callback, if the device is running: the active outputs packed
        together, as JUCE hands them over, and kept by channel number. */
    void tick()
    {
        if (callback == nullptr)
            return;

        std::vector<std::vector<float>> buffers;
        std::vector<int> channelNumbers;

        for (int ch = 0; ch < numOutputs; ++ch)
        {
            if (active[ch])
            {
                buffers.emplace_back ((size_t) blockSize, 99.0f);   // anything left unwritten shows
                channelNumbers.push_back (ch);
            }
        }

        std::vector<float*> pointers;

        for (auto& buffer : buffers)
            pointers.push_back (buffer.data());

        std::vector<std::vector<float>> heard;

        for (int ch = 0; ch < numInputs; ++ch)
        {
            if (! activeInputs[ch])
                continue;

            auto& samples = heard.emplace_back ((size_t) blockSize);

            for (int i = 0; i < blockSize; ++i)
                samples[(size_t) i] = heardOn (ch, inputPosition + i, sampleRate);
        }

        inputPosition += blockSize;
        std::vector<const float*> inputPointers;

        for (auto& samples : heard)
            inputPointers.push_back (samples.data());

        callback->audioDeviceIOCallbackWithContext (inputPointers.data(), (int) inputPointers.size(),
                                                    pointers.data(), (int) pointers.size(), blockSize, {});

        for (size_t i = 0; i < buffers.size(); ++i)
        {
            auto& kept = played[(size_t) channelNumbers[i]];
            kept.insert (kept.end(), buffers[i].begin(), buffers[i].end());
        }
    }

    /** As a device that has failed would. */
    void reportError()
    {
        if (callback != nullptr)
            callback->audioDeviceError ("unplugged");
    }

    /** The last `count` samples played on a channel of this device, or none
        if it was never active. */
    std::vector<float> lastPlayed (int channel, size_t count) const
    {
        if (! juce::isPositiveAndBelow (channel, (int) played.size()))
            return {};

        const auto& kept = played[(size_t) channel];
        const auto n = std::min (count, kept.size());
        return { kept.end() - (std::ptrdiff_t) n, kept.end() };
    }

    Registry& registry;
    const int numOutputs, numInputs;
    const double sampleRate;
    const int blockSize;

    juce::BigInteger active, activeInputs;
    long long inputPosition = 0;
    bool opened = false;
    juce::AudioIODeviceCallback* callback = nullptr;
    std::vector<std::vector<float>> played;
};

/** Which fake devices are plugged in, and the one an endpoint has open. */
struct FakeAudioDevice::Registry
{
    struct Plugged
    {
        juce::String name;
        int outputs = 2;
        double rate = 48000.0;
        int block = 512;
        int inputs = 0;
    };

    std::vector<Plugged> plugged;
    std::vector<FakeAudioDevice*> openDevices;
    int opens = 0;

    /** The open device of that name, or null. */
    FakeAudioDevice* device (const juce::String& name) const
    {
        for (auto* d : openDevices)
            if (d->getName() == name)
                return d;

        return nullptr;
    }

    /** One callback of every open device. */
    void tickAll() const
    {
        for (auto* d : std::vector<FakeAudioDevice*> (openDevices))
            d->tick();
    }

    void plugIn (const juce::String& name, int outputs = 2, double rate = 48000.0, int block = 512, int inputs = 0)
    {
        unplug (name);
        plugged.push_back ({ name, outputs, rate, block, inputs });
    }

    /** A device with inputs and nothing to play on. */
    void plugInMic (const juce::String& name, int inputs = 2, double rate = 48000.0, int block = 512)
    {
        plugIn (name, 0, rate, block, inputs);
    }

    void unplug (const juce::String& name)
    {
        std::erase_if (plugged, [&] (const Plugged& p) { return p.name == name; });
    }

    /** What the endpoints open devices with. */
    DeviceEndpoint::Opener opener()
    {
        return [this] (const DeviceEndpoint::Choice& choice, DeviceEndpoint::Direction,
                       juce::String& error) -> std::unique_ptr<juce::AudioIODevice>
        {
            for (const auto& p : plugged)
            {
                if (p.name == choice.deviceName)
                {
                    auto device = std::make_unique<FakeAudioDevice> (*this, p.name, p.outputs, p.inputs, p.rate, p.block);
                    openDevices.push_back (device.get());
                    ++opens;
                    return device;
                }
            }

            error = "\"" + choice.deviceName + "\" is not connected";
            return nullptr;
        };
    }
};

inline FakeAudioDevice::~FakeAudioDevice()
{
    std::erase (registry.openDevices, this);
}

} // namespace opendj::testing
