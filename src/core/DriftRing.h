/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/WiredMemory.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace opendj
{

/** Carries audio from one device's clock to another's (#66).

    Two devices never run at exactly the same rate. Even when both say 48 kHz,
    one crystal is a little fast against the other, commonly by a few parts in
    ten thousand, so a plain buffer between them slowly fills up or runs dry:
    at 0.1% that is a click every few seconds once the slack is gone. Here the
    side that reads resamples what it takes, at the ratio of the two rates, and
    steers that ratio by how full the ring is. Kept a little fuller than one
    block of each side plus some slack, the ring settles where both clocks
    agree, and the steering then holds the ratio both devices really run at.

    One thread writes and one reads, each at its own device's pace, and neither
    ever waits for the other. The writer drops what does not fit. The reader
    plays silence when there is too little, and waits until the ring is back to
    its working level before it plays again, rather than stuttering on every
    block; and when the writer has stalled and then caught up all at once, so
    the ring holds far more than it should, it skips forward to the working
    level instead of slowly playing a backlog late. Both are counted. Running
    dry also widens the slack the working level keeps, by 2 ms each time up
    to 40, since it says the devices' callbacks come less evenly than the
    ring allowed for; the slack is not narrowed again until it is prepared.

    The steering is a small proportional and integral loop on the fill level,
    in seconds. Read at the reader's callbacks the level saws by a writer's
    block, and when the two devices' blocks are of nearly the same length the
    reader catches that saw at a phase that moves only slowly: a swing of ten
    milliseconds coming round every twenty seconds or so, far too slow to
    smooth away, which the loop would follow into a slow wobble of the ratio.
    So both sides say when they run, and the reader adds what the writer has
    been due to write since its last block. What is left is smoothed over
    about a second. The integral ends up holding the
    two clocks' real difference, and the proportional part pulls the level
    back to its target. It may move the ratio by half a percent at most: no
    pair of working devices is further apart than that, and a fault should not
    be steered into a pitch change anyone can hear.

    `Interpolator` is one of JUCE's: the windowed sinc by default, which is
    clean enough for a stream and a recording, or a cheaper one where cost
    matters more than the top octave. */
template <typename Interpolator = juce::Interpolators::WindowedSinc>
class DriftRing
{
public:
    static constexpr int maxChannels = 8;

    /** The most the steering moves the ratio, either way. */
    static constexpr double maxCorrection = 0.005;

    /** Sizes the ring for two devices. Not on either audio thread, and not
        while either side is running. */
    void prepare (int channelsToUse, double writerSampleRate, double readerSampleRate,
                  int writerBlockSize, int readerBlockSize)
    {
        channels = juce::jlimit (1, maxChannels, channelsToUse);
        writerRate = juce::jmax (1.0, writerSampleRate);
        readerRate = juce::jmax (1.0, readerSampleRate);
        nominalRatio = writerRate / readerRate;

        // A block of each side, since the level saws by one of each, and
        // five milliseconds over that for the callbacks' own jitter and for
        // the error the steering allows while it finds the clocks' real
        // difference. All in the writer's samples, which the ring holds.
        const auto writerBlock = juce::jmax (1, writerBlockSize);
        const auto readerBlockInWriterSamples = (int) std::ceil (juce::jmax (1, readerBlockSize) * nominalRatio);
        baseTarget = writerBlock + readerBlockInWriterSamples
                   + (int) std::ceil (Interpolator::getBaseLatency());
        slackStep = (int) std::ceil (0.002 * writerRate);
        maxSlack = (int) std::ceil (0.040 * writerRate);

        capacity = juce::jmax (8192, juce::nextPowerOfTwo ((baseTarget + maxSlack) * 4));
        memory.allocate ((size_t) capacity * (size_t) channels);

        reset();
    }

    /** Empties the ring and forgets the steering. Not while either side runs. */
    void reset() noexcept
    {
        memory.clear();
        written.store (0, std::memory_order_relaxed);
        read.store (0, std::memory_order_relaxed);
        lastWriteTime.store (0.0, std::memory_order_relaxed);
        lastWriteFrames.store (0, std::memory_order_relaxed);
        writeSequence.store (0, std::memory_order_relaxed);

        for (auto& interpolator : interpolators)
            interpolator.reset();

        playing = false;
        smoothedError = 0.0;
        integral = 0.0;
        slack = (int) std::ceil (0.005 * writerRate);
        target.store (baseTarget + slack, std::memory_order_relaxed);
        correction.store (0.0, std::memory_order_relaxed);
        drops.store (0, std::memory_order_relaxed);
        underruns.store (0, std::memory_order_relaxed);
        skips.store (0, std::memory_order_relaxed);
    }

    //==========================================================================
    /** A clock both sides can read, in seconds, for the times passed in. */
    static double now() noexcept
    {
        return juce::Time::getMillisecondCounterHiRes() * 0.001;
    }

    /** The writer's side: puts a block in, written at `timeSeconds` on the
        clock the reader uses too. Whatever does not fit is dropped, and
        counted, so the writer never waits. Channels missing from the block
        are written as silence; extra ones are ignored. */
    void write (const float* const* source, int numSourceChannels, int numFrames, double timeSeconds) noexcept
    {
        if (capacity == 0 || numFrames <= 0)
            return;

        const auto w = written.load (std::memory_order_relaxed);
        const auto r = read.load (std::memory_order_acquire);
        const auto space = (int64_t) capacity - (int64_t) (w - r);

        if (space < numFrames)
        {
            drops.fetch_add (1, std::memory_order_relaxed);
            return;
        }

        const auto start = (int) (w % (uint64_t) capacity);
        const auto first = juce::jmin (numFrames, capacity - start);

        for (int ch = 0; ch < channels; ++ch)
        {
            auto* ring = channelData (ch);
            const auto* in = ch < numSourceChannels ? source[ch] : nullptr;

            if (in != nullptr)
            {
                std::copy (in, in + first, ring + start);
                std::copy (in + first, in + numFrames, ring);
            }
            else
            {
                std::fill (ring + start, ring + start + first, 0.0f);
                std::fill (ring, ring + (numFrames - first), 0.0f);
            }
        }

        // The count and the time of the block that brought it there go out
        // together, under a sequence number that is odd while they change.
        const auto sequence = writeSequence.load (std::memory_order_relaxed);
        writeSequence.store (sequence + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        lastWriteTime.store (timeSeconds, std::memory_order_relaxed);
        lastWriteFrames.store (numFrames, std::memory_order_relaxed);
        written.store (w + (uint64_t) numFrames, std::memory_order_release);
        writeSequence.store (sequence + 2, std::memory_order_release);
    }

    //==========================================================================
    /** The reader's side: fills `numFrames` of every destination channel,
        with silence where there is nothing to play. Destination channels past
        the ring's own are cleared. `timeSeconds` is when this block is read,
        on the writer's clock. */
    void readInto (float* const* destination, int numDestinationChannels, int numFrames, double timeSeconds) noexcept
    {
        if (numFrames <= 0)
            return;

        if (capacity == 0)
        {
            clear (destination, numDestinationChannels, 0, numFrames);
            return;
        }

        // The count and the time of the block that brought it there, read so
        // that they belong together. A write in the middle changes the
        // sequence number, and they are read again; after a few tries the
        // count alone is right, and the time is only a refinement.
        auto w = written.load (std::memory_order_acquire);
        auto writeTime = timeSeconds;
        auto writeFrames = 0;

        for (int attempt = 0; attempt < 4; ++attempt)
        {
            const auto before = writeSequence.load (std::memory_order_acquire);
            const auto t = lastWriteTime.load (std::memory_order_relaxed);
            const auto f = lastWriteFrames.load (std::memory_order_relaxed);
            const auto c = written.load (std::memory_order_relaxed);
            std::atomic_thread_fence (std::memory_order_acquire);

            if ((before & 1u) == 0 && writeSequence.load (std::memory_order_relaxed) == before)
            {
                w = c;
                writeTime = t;
                writeFrames = f;
                break;
            }
        }

        auto r = read.load (std::memory_order_relaxed);
        const auto working = getTarget();
        auto available = (int) juce::jmin<uint64_t> (w - r, (uint64_t) capacity);

        // A stall and a catch-up left a backlog: start again from the working
        // level rather than play it all late. The steering's integral is the
        // clocks' difference, which a stall does not change, so it is kept.
        if (available > working * 3)
        {
            r = w - (uint64_t) working;
            available = working;
            resetInterpolators();
            smoothedError = 0.0;
            skips.fetch_add (1, std::memory_order_relaxed);
        }

        if (! playing)
        {
            if (available < working)
            {
                clear (destination, numDestinationChannels, 0, numFrames);
                read.store (r, std::memory_order_release);
                return;
            }

            playing = true;
            resetInterpolators();
        }

        // What the writer has been due to add since its last block, at most
        // one block's worth: a writer that has stopped is not still writing.
        const auto sinceWrite = juce::jlimit (0.0, writeFrames / writerRate, timeSeconds - writeTime);
        steer (available + sinceWrite * writerRate, numFrames);

        const auto ratio = nominalRatio * (1.0 + correction.load (std::memory_order_relaxed));
        const auto needed = (int) std::ceil (ratio * numFrames) + 2;

        if (available < needed)
        {
            // Run dry: silence until the ring is back at its working level,
            // which now keeps more in hand.
            playing = false;
            underruns.fetch_add (1, std::memory_order_relaxed);
            slack = juce::jmin (maxSlack, slack + slackStep);
            target.store (baseTarget + slack, std::memory_order_relaxed);
            clear (destination, numDestinationChannels, 0, numFrames);
            read.store (r, std::memory_order_release);
            return;
        }

        // In chunks, every channel stepped by the same amount: a channel
        // nobody reads still goes through its interpolator, into scratch, so
        // that it stays in line with the others.
        auto position = r;

        for (int done = 0; done < numFrames;)
        {
            const auto n = juce::jmin ((int) scratch.size(), numFrames - done);
            const auto start = (int) (position % (uint64_t) capacity);
            int used = 0;

            for (int ch = 0; ch < channels; ++ch)
            {
                auto* out = ch < numDestinationChannels && destination[ch] != nullptr
                              ? destination[ch] + done
                              : scratch.data();

                used = interpolators[(size_t) ch].process (ratio, channelData (ch) + start, out,
                                                           n, capacity - start, capacity);
            }

            position += (uint64_t) used;
            done += n;
        }

        clear (destination, numDestinationChannels, channels, numFrames);
        read.store (position, std::memory_order_release);
    }

    //==========================================================================
    /** How many of the writer's samples are waiting. Either thread. */
    int getAvailable() const noexcept
    {
        return (int) (written.load (std::memory_order_acquire) - read.load (std::memory_order_acquire));
    }

    /** The level the steering holds the ring at, in the writer's samples. */
    int getTarget() const noexcept { return target.load (std::memory_order_relaxed); }
    int getCapacity() const noexcept { return capacity; }

    /** What the ring adds to the path, in seconds: its working level, which
        takes in the interpolator's own delay. */
    double getLatencySeconds() const noexcept
    {
        return capacity == 0 ? 0.0 : getTarget() / writerRate;
    }

    /** How far the steering has moved the ratio from the two rates' own, as a
        fraction: positive when the reader takes the writer's samples faster
        than its nominal rate says, because the writer's clock is fast. */
    double getCorrection() const noexcept { return correction.load (std::memory_order_relaxed); }

    /** Blocks the writer had to drop, the times the reader ran dry, and the
        times it skipped a backlog. */
    int getDrops() const noexcept     { return drops.load (std::memory_order_relaxed); }
    int getUnderruns() const noexcept { return underruns.load (std::memory_order_relaxed); }
    int getSkips() const noexcept     { return skips.load (std::memory_order_relaxed); }

private:
    float* channelData (int ch) noexcept { return memory.data() + (size_t) ch * (size_t) capacity; }

    static void clear (float* const* destination, int numDestinationChannels, int fromChannel, int numFrames) noexcept
    {
        for (int ch = fromChannel; ch < numDestinationChannels; ++ch)
            if (destination[ch] != nullptr)
                std::fill (destination[ch], destination[ch] + numFrames, 0.0f);
    }

    void resetInterpolators() noexcept
    {
        for (auto& interpolator : interpolators)
            interpolator.reset();
    }

    /** One step of the loop, once a block, from the level before this block
        is taken. */
    void steer (double level, int numFrames) noexcept
    {
        const auto blockSeconds = numFrames / readerRate;
        // In seconds, so the gains do not depend on the rate.
        const auto error = (level - getTarget()) / writerRate;
        smoothedError += juce::jmin (1.0, blockSeconds) * (error - smoothedError);

        // Critically damped at a tenth of a radian a second: the level comes
        // back over about half a minute, slowly enough that the ratio's
        // movement is far below anything heard, and fast enough that a
        // difference of 0.1% between the clocks costs under 4 ms of level.
        constexpr double naturalFrequency = 0.1;
        constexpr double proportional = 2.0 * naturalFrequency;
        constexpr double integralGain = naturalFrequency * naturalFrequency;

        integral = juce::jlimit (-maxCorrection / integralGain, maxCorrection / integralGain,
                                 integral + smoothedError * blockSeconds);

        correction.store (juce::jlimit (-maxCorrection, maxCorrection,
                                        proportional * smoothedError + integralGain * integral),
                          std::memory_order_relaxed);
    }

    WiredFloats memory;
    int channels = 0;
    int capacity = 0;
    int baseTarget = 0, slackStep = 0, maxSlack = 0;
    std::atomic<int> target { 0 };
    double writerRate = 48000.0, readerRate = 48000.0, nominalRatio = 1.0;

    std::atomic<uint64_t> written { 0 }, read { 0 };
    std::atomic<double> lastWriteTime { 0.0 };
    std::atomic<int> lastWriteFrames { 0 };
    std::atomic<uint32_t> writeSequence { 0 };

    // The reader's alone.
    std::array<Interpolator, (size_t) maxChannels> interpolators;
    std::array<float, 512> scratch {};
    bool playing = false;
    int slack = 0;
    double smoothedError = 0.0, integral = 0.0;

    std::atomic<double> correction { 0.0 };
    std::atomic<int> drops { 0 }, underruns { 0 }, skips { 0 };
};

} // namespace opendj
