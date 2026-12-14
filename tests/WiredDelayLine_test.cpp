/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "core/WiredDelayLine.h"
#include "core/WiredMemory.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>

using namespace opendj;

namespace
{
    // Runs JUCE's line and the wired one through the same pushes, pops and
    // changes of delay, the way the echo, the flanger and the dry delay use
    // them, and counts the samples that differ at all.
    template <typename Interpolation>
    int differencesFromJuce()
    {
        const juce::dsp::ProcessSpec spec { 48000.0, 512, 2 };
        const auto maximum = 48000 * 4;

        juce::dsp::DelayLine<float, Interpolation> reference { 1 };
        WiredDelayLine<Interpolation> wired;

        reference.setMaximumDelayInSamples (maximum);
        reference.prepare (spec);
        wired.setMaximumDelayInSamples (maximum);
        wired.prepare (spec);

        REQUIRE (wired.getMaximumDelayInSamples() == reference.getMaximumDelayInSamples());

        juce::Random random (61);
        auto differences = 0;
        auto feedbackReference = 0.0f, feedbackWired = 0.0f;

        // More than twice round the line, so it wraps, with the delay moving
        // by fractions of a sample as a swept echo's does.
        for (int i = 0; i < 3 * maximum; ++i)
        {
            if (i % 4096 == 0)
            {
                const auto delay = random.nextFloat() * (float) maximum;
                reference.setDelay (delay);
                wired.setDelay (delay);
            }

            if (i == maximum + 123)
            {
                reference.reset();
                wired.reset();
            }

            const auto input = random.nextFloat() * 2.0f - 1.0f;

            for (int channel = 0; channel < 2; ++channel)
            {
                const auto fromReference = reference.popSample (channel);
                const auto fromWired = wired.popSample (channel);
                differences += fromReference != fromWired ? 1 : 0;

                reference.pushSample (channel, input + 0.5f * fromReference);
                wired.pushSample (channel, input + 0.5f * fromWired);
            }

            // A delay given with the pop, as the flanger gives it, and a
            // second read that leaves the read position where it was.
            const auto swept = 100.0f + 50.0f * std::sin ((float) i * 0.001f);
            const auto sweptReference = reference.popSample (0, swept, false);
            const auto sweptWired = wired.popSample (0, swept, false);
            differences += sweptReference != sweptWired ? 1 : 0;
            feedbackReference += sweptReference;
            feedbackWired += sweptWired;
        }

        differences += feedbackReference != feedbackWired ? 1 : 0;
        return differences;
    }
}

TEST_CASE ("the wired delay line gives what JUCE's gives sample for sample", "[effects][memory]")
{
    CHECK (differencesFromJuce<juce::dsp::DelayLineInterpolationTypes::Linear>() == 0);
    CHECK (differencesFromJuce<juce::dsp::DelayLineInterpolationTypes::None>() == 0);
}

TEST_CASE ("wired memory starts at zero and clears", "[memory]")
{
    WiredFloats memory;
    REQUIRE (memory.data() == nullptr);

    memory.allocate (4 * 48000 * 2);
    REQUIRE (memory.size() == (size_t) 4 * 48000 * 2);

    auto allZero = true;

    for (size_t i = 0; i < memory.size(); ++i)
        allZero = allZero && memory.data()[i] == 0.0f;

    CHECK (allZero);

    for (size_t i = 0; i < memory.size(); ++i)
        memory.data()[i] = (float) i;

    memory.clear();
    CHECK (memory.data()[0] == 0.0f);
    CHECK (memory.data()[memory.size() - 1] == 0.0f);

    WiredFloats moved (std::move (memory));
    CHECK (memory.data() == nullptr);
    CHECK (moved.size() == (size_t) 4 * 48000 * 2);

    moved.release();
    CHECK (moved.data() == nullptr);
    CHECK_FALSE (moved.isLocked());
}

#if JUCE_MAC
// A Mac locks memory for any program without being asked to allow it, and
// this is the system the fix is for, so there it must be locked.
TEST_CASE ("the echoes' memory is locked in on a Mac", "[effects][memory]")
{
    WiredDelayLine<juce::dsp::DelayLineInterpolationTypes::Linear> echo;
    echo.setMaximumDelayInSamples (4 * 192000);
    echo.prepare ({ 192000.0, 512, 2 });
    CHECK (echo.isLocked());

    // Prepared again, as a change of buffer size or rate does, it is still.
    echo.prepare ({ 48000.0, 64, 2 });
    CHECK (echo.isLocked());
}
#endif
