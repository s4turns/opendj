/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/RealtimeStats.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>

using opendj::AudioCallbackStats;
using opendj::DurationHistogram;

TEST_CASE ("a duration histogram finds its percentiles to within one bin", "[stats]")
{
    // Kept off the stack: five thousand atomic counters are best not there.
    auto histogram = std::make_unique<DurationHistogram>();

    REQUIRE (histogram->summarise().count == 0);

    // 1000 values from 1 to 1000 microseconds.
    for (int i = 1; i <= 1000; ++i)
        histogram->add ((double) i);

    const auto summary = histogram->summarise();
    const auto bin = (double) DurationHistogram::binWidthMicros;

    REQUIRE (summary.count == 1000);
    REQUIRE (summary.max == 1000.0);

    // Upper bin edges, so never under the true value and at most a bin over.
    REQUIRE (summary.p50 >= 500.0);
    REQUIRE (summary.p50 <= 500.0 + bin);
    REQUIRE (summary.p99 >= 990.0);
    REQUIRE (summary.p99 <= 990.0 + bin);
    REQUIRE (summary.p999 >= 999.0);
    REQUIRE (summary.p999 <= 1000.0 + bin);
}

TEST_CASE ("a duration past the last bin is counted, and its maximum kept exactly", "[stats]")
{
    auto histogram = std::make_unique<DurationHistogram>();

    histogram->add (5.0);
    histogram->add (1.0e9);   // a thousand seconds: far past the last bin
    histogram->add (-3.0);    // a clock that went backwards lands in the first

    const auto summary = histogram->summarise();
    REQUIRE (summary.count == 3);
    REQUIRE (summary.max == 1.0e9);
    REQUIRE (summary.p999 == (double) DurationHistogram::numBins * DurationHistogram::binWidthMicros);
}

TEST_CASE ("callback stats count overruns and late starts against the block's own length", "[stats]")
{
    auto stats = std::make_unique<AudioCallbackStats>();

    // 128 samples at 48 kHz is a budget of 2666.7 microseconds.
    constexpr double rate = 48000.0;
    constexpr int block = 128;
    const auto period = 1.0e6 * block / rate;

    auto start = 1000.0;

    const auto callback = [&] (double took, double gapBefore, int length)
    {
        start += gapBefore;
        stats->record (start, start + took, length, rate, block);
    };

    callback (500.0, 0.0, block);          // the first: no interval yet
    callback (500.0, period, block);       // on time
    callback (3000.0, period, block);      // took longer than its budget
    callback (500.0, 2.0 * period, block); // started late
    callback (500.0, period, 64);          // a short block, on time after a full one
    callback (500.0, period / 2.0, 64);    // and the next, on time after a short one

    REQUIRE (stats->callbacks.load() == 6);
    REQUIRE (stats->overruns.load() == 1);
    REQUIRE (stats->lateStarts.load() == 1);
    REQUIRE (stats->blocksOfUnexpectedLength.load() == 2);
    REQUIRE (stats->lastBlockLength.load() == 64);
    REQUIRE (stats->duration.summarise().count == 6);
    REQUIRE (stats->interval.summarise().count == 5);
}
