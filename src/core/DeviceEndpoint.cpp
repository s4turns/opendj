/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/DeviceEndpoint.h"

#include <cmath>
#include <thread>

namespace opendj
{

namespace
{
    /** The rate to open a device at: the master's when the device offers it,
        so the ring has only drift to take up, and otherwise the one nearest. */
    double chooseSampleRate (juce::AudioIODevice& device, double wanted)
    {
        const auto rates = device.getAvailableSampleRates();

        if (rates.isEmpty())
            return wanted;

        auto best = rates[0];

        for (auto rate : rates)
        {
            if (std::abs (rate - wanted) < 0.5)
                return rate;

            if (std::abs (rate - wanted) < std::abs (best - wanted))
                best = rate;
        }

        return best;
    }

    /** The block size nearest the master's: smaller only adds callbacks, and
        larger adds latency to a bus the DJ is listening to. */
    int chooseBufferSize (juce::AudioIODevice& device, int wanted)
    {
        const auto sizes = device.getAvailableBufferSizes();

        if (sizes.isEmpty())
            return device.getDefaultBufferSize();

        auto best = sizes[0];

        for (auto size : sizes)
            if (std::abs (size - wanted) < std::abs (best - wanted))
                best = size;

        return best;
    }
}

juce::String toString (DevicePlace place)
{
    switch (place)
    {
        case DevicePlace::masterDevice: return "master_device";
        case DevicePlace::ownDevice:    return "own_device";
        case DevicePlace::none:         return "none";
    }

    return "master_device";
}

DevicePlace devicePlaceFromString (const juce::String& name, DevicePlace fallback)
{
    if (name == "master_device") return DevicePlace::masterDevice;
    if (name == "own_device")    return DevicePlace::ownDevice;
    if (name == "none")          return DevicePlace::none;
    return fallback;
}

DeviceEndpoint::DeviceEndpoint (Direction directionToUse, Opener openerToUse)
    : direction (directionToUse), opener (std::move (openerToUse))
{
}

DeviceEndpoint::~DeviceEndpoint()
{
    closeDevice();
}

//==============================================================================

void DeviceEndpoint::setMasterFormat (double sampleRate, int blockSize)
{
    sampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    blockSize = juce::jmax (1, blockSize);

    if (std::abs (sampleRate - masterRate) < 0.5 && blockSize == masterBlock)
        return;

    masterRate = sampleRate;
    masterBlock = blockSize;

    // The ring is built for the master, so a running device is taken through
    // a stop and a start around rebuilding it.
    if (device != nullptr && device->isPlaying())
    {
        closeMasterGate();
        device->stop();
        prepareRing();
        device->start (this);
        openMasterGate();
    }
}

juce::String DeviceEndpoint::choose (const Choice& newChoice)
{
    if (newChoice == choice && (state.load() == State::running || newChoice.isEmpty()))
        return {};

    closeDevice();
    choice = newChoice;
    problem = {};

    if (choice.isEmpty())
    {
        state.store (State::off);
        return {};
    }

    openDevice (DriftRing<>::now());
    return problem;
}

void DeviceEndpoint::close()
{
    closeDevice();
    state.store (State::off);
}

void DeviceEndpoint::checkHealth (double nowSeconds)
{
    const auto current = state.load();

    if (current == State::running)
    {
        // A device that has gone away does not always say so: on some systems
        // its callbacks simply stop. Either way it is closed, and tried again.
        const auto silentFor = nowSeconds - lastCallback.load (std::memory_order_relaxed);

        if (errorReported.exchange (false) || silentFor > silenceBeforeLost)
        {
            closeDevice();
            problem = "\"" + choice.deviceName + "\" stopped";
            state.store (State::lost);
            lastAttempt = nowSeconds;
        }

        return;
    }

    if ((current == State::lost || current == State::failed)
        && nowSeconds - lastAttempt >= retryInterval)
    {
        const auto wasLost = current == State::lost;
        const auto lostProblem = problem;

        if (! openDevice (nowSeconds) && wasLost)
        {
            // Still away: it stays lost, with the reason it was lost.
            state.store (State::lost);
            problem = lostProblem;
        }
    }
}

//==============================================================================

void DeviceEndpoint::prepareRing()
{
    const auto rate = device->getCurrentSampleRate() > 0.0 ? device->getCurrentSampleRate() : masterRate;
    const auto block = juce::jmax (1, device->getCurrentBufferSizeSamples());

    if (direction == Direction::output)
        ring.prepare (2, masterRate, rate, masterBlock, block);
    else
        ring.prepare (2, rate, masterRate, block, masterBlock);

    const auto deviceLatency = direction == Direction::output ? device->getOutputLatencyInSamples()
                                                              : device->getInputLatencyInSamples();
    deviceRate.store (rate);
    latencySeconds.store (ring.getLatencySeconds() + deviceLatency / rate);
}

bool DeviceEndpoint::openDevice (double nowSeconds)
{
    lastAttempt = nowSeconds;

    juce::String error;
    auto opened = opener != nullptr ? opener (choice, direction, error) : nullptr;

    if (opened == nullptr)
    {
        problem = error.isNotEmpty() ? error : "\"" + choice.deviceName + "\" is not connected";
        state.store (State::failed);
        return false;
    }

    const auto playing = direction == Direction::output;
    const auto numChannels = playing ? opened->getOutputChannelNames().size()
                                     : opened->getInputChannelNames().size();

    if (choice.firstChannel >= numChannels)
    {
        problem = "\"" + choice.deviceName + "\" has no " + (playing ? "output " : "input ")
                + juce::String (choice.firstChannel + 1);
        state.store (State::failed);
        return false;
    }

    juce::BigInteger channels;
    channels.setRange (choice.firstChannel, juce::jmin (2, numChannels - choice.firstChannel), true);

    const auto rate = chooseSampleRate (*opened, masterRate);
    const auto block = chooseBufferSize (*opened, masterBlock);
    error = playing ? opened->open ({}, channels, rate, block)
                    : opened->open (channels, {}, rate, block);

    if (error.isNotEmpty() || ! opened->isOpen())
    {
        problem = error.isNotEmpty() ? error : "\"" + choice.deviceName + "\" would not open";
        state.store (State::failed);
        return false;
    }

    device = std::move (opened);
    prepareRing();

    // Room to fold a block, and a margin for a device that hands over more
    // than it said it would.
    foldScratchSize = juce::jmax (4096, juce::jmax (1, device->getCurrentBufferSizeSamples()) * 4);
    foldScratch.allocate ((size_t) foldScratchSize, true);

    lastCallback.store (nowSeconds);
    errorReported.store (false);

    device->start (this);
    openMasterGate();

    problem = {};
    state.store (State::running);
    return true;
}

void DeviceEndpoint::closeDevice()
{
    closeMasterGate();

    if (device != nullptr)
    {
        device->stop();
        device->close();
        device.reset();
    }

    deviceRate.store (0.0);
    latencySeconds.store (0.0);
}

void DeviceEndpoint::closeMasterGate() noexcept
{
    masterGateOpen.store (false, std::memory_order_seq_cst);

    while (masterBusy.load (std::memory_order_seq_cst))
        std::this_thread::yield();
}

void DeviceEndpoint::openMasterGate() noexcept
{
    masterGateOpen.store (true, std::memory_order_seq_cst);
}

//==============================================================================

void DeviceEndpoint::write (const float* const* stereo, int numSamples, double timeSeconds) noexcept
{
    // Marked busy first and the gate read after, both sequentially consistent,
    // so closeMasterGate either sees this write and waits for it, or this
    // write sees the gate shut and leaves the ring alone.
    masterBusy.store (true, std::memory_order_seq_cst);

    if (direction == Direction::output && masterGateOpen.load (std::memory_order_seq_cst))
        ring.write (stereo, 2, numSamples, timeSeconds);

    masterBusy.store (false, std::memory_order_seq_cst);
}

void DeviceEndpoint::read (float* const* stereo, int numSamples, double timeSeconds) noexcept
{
    masterBusy.store (true, std::memory_order_seq_cst);

    if (direction == Direction::input && masterGateOpen.load (std::memory_order_seq_cst))
    {
        ring.readInto (stereo, 2, numSamples, timeSeconds);
    }
    else
    {
        for (int ch = 0; ch < 2; ++ch)
            if (stereo[ch] != nullptr)
                juce::FloatVectorOperations::clear (stereo[ch], numSamples);
    }

    masterBusy.store (false, std::memory_order_seq_cst);
}

void DeviceEndpoint::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                       float* const* outputs, int numOutputs, int numSamples,
                                                       const juce::AudioIODeviceCallbackContext&)
{
    const auto now = DriftRing<>::now();
    lastCallback.store (now, std::memory_order_relaxed);

    if (direction == Direction::input)
    {
        listenIn (inputs, numInputs, numSamples, now);

        // An input device opened with no outputs should be handed none, but
        // whatever it is handed stays silent.
        for (int ch = 0; ch < numOutputs; ++ch)
            if (outputs[ch] != nullptr)
                juce::FloatVectorOperations::clear (outputs[ch], numSamples);

        return;
    }

    playOut (outputs, numOutputs, numSamples, now);
}

void DeviceEndpoint::listenIn (const float* const* inputs, int numInputs, int numSamples, double now) noexcept
{
    // Packed, like the outputs: the pair chosen is 0 and 1, or 0 alone.
    const float* heard[2] = {};
    auto numHeard = 0;

    for (int ch = 0; ch < numInputs && numHeard < 2; ++ch)
        if (inputs != nullptr && inputs[ch] != nullptr)
            heard[numHeard++] = inputs[ch];

    if (numHeard > 0)
        ring.write (heard, numHeard, numSamples, now);
}

void DeviceEndpoint::playOut (float* const* outputs, int numOutputs, int numSamples, double now) noexcept
{
    // JUCE hands over only the active outputs, packed together, so the pair
    // chosen is 0 and 1 here, or 0 alone on a device with one output from
    // the first chosen.
    float* playing[2] = {};
    auto numPlaying = 0;

    for (int ch = 0; ch < numOutputs && numPlaying < 2; ++ch)
        if (outputs[ch] != nullptr)
            playing[numPlaying++] = outputs[ch];

    if (numPlaying == 2)
    {
        ring.readInto (playing, 2, numSamples, now);
    }
    else if (numPlaying == 1)
    {
        // One output: both sides, halved, as the split output does.
        for (int done = 0; done < numSamples;)
        {
            const auto n = juce::jmin (foldScratchSize, numSamples - done);
            float* both[2] = { playing[0] + done, foldScratch.get() };
            ring.readInto (both, 2, n, now);

            for (int i = 0; i < n; ++i)
                playing[0][done + i] = (playing[0][done + i] + foldScratch[i]) * 0.5f;

            done += n;
        }
    }

    // Anything past the pair is silent, and nothing reaches the driver that
    // is not a number.
    for (int ch = 0; ch < numOutputs; ++ch)
    {
        if (outputs[ch] == nullptr)
            continue;

        if (outputs[ch] != playing[0] && outputs[ch] != playing[1])
        {
            juce::FloatVectorOperations::clear (outputs[ch], numSamples);
            continue;
        }

        for (int i = 0; i < numSamples; ++i)
            if (! std::isfinite (outputs[ch][i]))
                outputs[ch][i] = 0.0f;
    }
}

void DeviceEndpoint::audioDeviceAboutToStart (juce::AudioIODevice*)
{
}

void DeviceEndpoint::audioDeviceStopped()
{
}

void DeviceEndpoint::audioDeviceError (const juce::String&)
{
    errorReported.store (true);
}

} // namespace opendj
