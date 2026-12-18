/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace opendj
{

/** A histogram of durations in microseconds, written by one thread and read by
    any other.

    Made for the audio callback: adding a value is a handful of relaxed loads
    and stores on a fixed array, with no lock, no allocation and no
    read-modify-write, since only one thread ever writes. A reader may see a
    count a sample behind another while the writer is mid-way, which is fine
    for statistics and is why there is no attempt to make a reading atomic as
    a whole.

    Bins are binWidthMicros wide; anything past the last bin is counted in the
    last one, and the exact maximum is kept beside the bins. */
class DurationHistogram
{
public:
    static constexpr int binWidthMicros = 10;
    static constexpr int numBins = 5000;   // 50 ms, far past any audio budget

    static_assert (std::atomic<std::uint32_t>::is_always_lock_free);
    static_assert (std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert (std::atomic<double>::is_always_lock_free);

    /** Writer only. */
    void add (double micros) noexcept
    {
        const auto bin = micros <= 0.0 ? 0
                       : micros >= (double) (numBins - 1) * binWidthMicros ? numBins - 1
                       : (int) (micros / binWidthMicros);

        auto& slot = bins[(size_t) bin];
        slot.store (slot.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        count.store (count.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);

        if (micros > maximum.load (std::memory_order_relaxed))
            maximum.store (micros, std::memory_order_relaxed);
    }

    struct Summary
    {
        std::uint64_t count = 0;
        double p50 = 0.0, p95 = 0.0, p99 = 0.0, p999 = 0.0, max = 0.0;
    };

    /** Any thread. A percentile is the upper edge of the bin it falls in, so
        it errs on the slow side by at most one bin width. */
    Summary summarise() const noexcept
    {
        std::array<std::uint32_t, numBins> copy;
        std::uint64_t total = 0;

        for (size_t i = 0; i < copy.size(); ++i)
            total += (copy[i] = bins[i].load (std::memory_order_relaxed));

        Summary summary;
        summary.count = total;
        summary.max = maximum.load (std::memory_order_relaxed);

        if (total == 0)
            return summary;

        const auto at = [&copy, total] (double fraction)
        {
            const auto wanted = (std::uint64_t) ((double) total * fraction);
            std::uint64_t seen = 0;

            for (size_t i = 0; i < copy.size(); ++i)
                if ((seen += copy[i]) > wanted)
                    return (double) ((i + 1) * binWidthMicros);

            return (double) (numBins * binWidthMicros);
        };

        summary.p50 = at (0.50);
        summary.p95 = at (0.95);
        summary.p99 = at (0.99);
        summary.p999 = at (0.999);
        return summary;
    }

private:
    std::array<std::atomic<std::uint32_t>, numBins> bins {};
    std::atomic<std::uint64_t> count { 0 };
    std::atomic<double> maximum { 0.0 };
};

/** What the audio callback measures about itself, for issue #48: how long each
    callback took, how far apart they started, and how often either went past
    the block's own length. Off unless switched on; switched on, it costs two
    clock reads and a few relaxed stores per callback.

    A budget overrun is a callback that took longer than the audio it made, a
    late start one that began more than half of the previous block's length
    after it should have.
    Neither is a device xrun: CoreAudio counts those itself, and the engine
    reports its count beside these. */
class AudioCallbackStats
{
public:
    std::atomic<bool> enabled { false };

    DurationHistogram duration;
    DurationHistogram interval;

    std::atomic<std::uint64_t> overruns { 0 };
    std::atomic<std::uint64_t> lateStarts { 0 };
    std::atomic<std::uint64_t> callbacks { 0 };
    std::atomic<std::uint64_t> blocksOfUnexpectedLength { 0 };
    std::atomic<int> lastBlockLength { 0 };

    /** Writer only: the audio thread, once per callback. */
    void record (double startMicros, double endMicros, int numSamples, double sampleRate,
                 int expectedBlockLength) noexcept
    {
        const auto took = endMicros - startMicros;
        const auto budget = sampleRate > 0.0 ? 1.0e6 * numSamples / sampleRate : 0.0;

        duration.add (took);
        bump (callbacks);

        if (budget > 0.0 && took > budget)
            bump (overruns);

        if (numSamples != expectedBlockLength)
            bump (blocksOfUnexpectedLength);

        lastBlockLength.store (numSamples, std::memory_order_relaxed);

        // The gap since the last callback began is the last block's length,
        // not this one's, when the device hands over blocks of varying length.
        if (previousStart > 0.0)
        {
            const auto gap = startMicros - previousStart;
            interval.add (gap);

            if (previousBudget > 0.0 && gap > 1.5 * previousBudget)
                bump (lateStarts);
        }

        previousStart = startMicros;
        previousBudget = budget;
    }

private:
    double previousStart = 0.0;    // the writer's own
    double previousBudget = 0.0;

    static void bump (std::atomic<std::uint64_t>& counter) noexcept
    {
        counter.store (counter.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }
};

} // namespace opendj
