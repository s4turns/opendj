/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/WiredMemory.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <type_traits>
#include <vector>

namespace opendj
{

/** juce::dsp::DelayLine, sample for sample, in memory that stays in.

    The echoes are fed every sample, even with the knob down, so turning one up
    brings in what just played. Four seconds of line goes round once every four
    seconds, which leaves each page of it alone for nearly all of that, and on a
    Mac short of memory such pages were taken away and the audio thread waited
    for them. JUCE's line keeps its samples where they cannot be locked in, so
    this is the same arithmetic over WiredFloats.

    Only the two kinds of interpolation the engine uses, None and Linear. */
template <typename InterpolationType>
class WiredDelayLine
{
    static_assert (std::is_same_v<InterpolationType, juce::dsp::DelayLineInterpolationTypes::None>
                    || std::is_same_v<InterpolationType, juce::dsp::DelayLineInterpolationTypes::Linear>);

public:
    /** Not on the audio thread once prepared: it allocates. */
    void setMaximumDelayInSamples (int maxDelayInSamples)
    {
        jassert (maxDelayInSamples >= 0);
        totalSize = juce::jmax (4, maxDelayInSamples + 2);
        allocate();
    }

    int getMaximumDelayInSamples() const noexcept { return totalSize - 2; }

    /** Not on the audio thread: it allocates. */
    void prepare (const juce::dsp::ProcessSpec& spec)
    {
        jassert (spec.numChannels > 0);
        numChannels = (int) spec.numChannels;
        writePos.assign ((size_t) numChannels, 0);
        readPos.assign ((size_t) numChannels, 0);
        allocate();
    }

    void reset() noexcept
    {
        std::fill (writePos.begin(), writePos.end(), 0);
        std::fill (readPos.begin(), readPos.end(), 0);
        samples.clear();
    }

    void setDelay (float newDelayInSamples) noexcept
    {
        const auto upperLimit = (float) getMaximumDelayInSamples();
        jassert (juce::isPositiveAndNotGreaterThan (newDelayInSamples, upperLimit));

        delay = juce::jlimit (0.0f, upperLimit, newDelayInSamples);
        delayInt = static_cast<int> (std::floor (delay));
        delayFrac = delay - (float) delayInt;
    }

    float getDelay() const noexcept { return delay; }

    void pushSample (int channel, float sample) noexcept
    {
        line (channel)[writePos[(size_t) channel]] = sample;
        writePos[(size_t) channel] = (writePos[(size_t) channel] + totalSize - 1) % totalSize;
    }

    float popSample (int channel, float delayInSamples = -1.0f, bool updateReadPointer = true) noexcept
    {
        if (delayInSamples >= 0.0f)
            setDelay (delayInSamples);

        const auto result = interpolateSample (channel);

        if (updateReadPointer)
            readPos[(size_t) channel] = (readPos[(size_t) channel] + totalSize - 1) % totalSize;

        return result;
    }

    /** Whether the system agreed to keep the samples in memory. */
    bool isLocked() const noexcept { return samples.isLocked(); }

private:
    void allocate()
    {
        if (numChannels > 0)
            samples.allocate ((size_t) numChannels * (size_t) totalSize);

        reset();
    }

    float* line (int channel) noexcept
    {
        return samples.data() + (size_t) channel * (size_t) totalSize;
    }

    float interpolateSample (int channel) noexcept
    {
        const auto* channelSamples = line (channel);

        if constexpr (std::is_same_v<InterpolationType, juce::dsp::DelayLineInterpolationTypes::None>)
        {
            return channelSamples[(readPos[(size_t) channel] + delayInt) % totalSize];
        }
        else
        {
            auto index1 = readPos[(size_t) channel] + delayInt;
            auto index2 = index1 + 1;

            if (index2 >= totalSize)
            {
                index1 %= totalSize;
                index2 %= totalSize;
            }

            const auto value1 = channelSamples[index1];
            const auto value2 = channelSamples[index2];
            return value1 + delayFrac * (value2 - value1);
        }
    }

    WiredFloats samples;
    std::vector<int> writePos, readPos;
    int numChannels = 0;
    int totalSize = 4;
    float delay = 0.0f, delayFrac = 0.0f;
    int delayInt = 0;
};

} // namespace opendj
