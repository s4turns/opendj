/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/TimecodeTracker.h"
#include "TimecodeSignal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using opendj::PlatterMotion;
using opendj::TimecodeCalibration;
using opendj::TimecodeDirection;
using opendj::TimecodeRpm;
using opendj::TimecodeSettings;
using opendj::TimecodeTracker;
using opendj::test::Noise;
using opendj::test::TimecodeSignal;

namespace
{
    /** What a tracker said about each block of a signal, and where each block
        ended, so the answers can be held against where the needle really was. */
    struct Run
    {
        std::vector<PlatterMotion> blocks;
        std::vector<int> ends;

        /** How far the record was said to move, from the end of block `from` to
            the end of block `to`. */
        double movedBetween (size_t from, size_t to) const
        {
            auto total = 0.0;

            for (auto i = from + 1; i <= to; ++i)
                total += blocks[i].secondsMoved;

            return total;
        }

        /** The first block that ends at or after this many seconds. */
        size_t blockAt (double seconds, double sampleRate) const
        {
            const auto sample = (int) std::lround (seconds * sampleRate);

            for (size_t i = 0; i < ends.size(); ++i)
                if (ends[i] >= sample)
                    return i;

            return ends.size() - 1;
        }
    };

    Run track (TimecodeTracker& tracker, const std::vector<float>& left, const std::vector<float>& right, int blockSize)
    {
        Run run;
        const auto numSamples = (int) left.size();

        for (int start = 0; start < numSamples; start += blockSize)
        {
            const auto length = std::min (blockSize, numSamples - start);
            run.blocks.push_back (tracker.process (left.data() + start, right.data() + start, length));
            run.ends.push_back (start + length);
        }

        return run;
    }

    Run track (const TimecodeSignal& signal, double sampleRate, int blockSize, TimecodeSettings settings = {})
    {
        TimecodeTracker tracker;
        tracker.prepare (sampleRate);
        tracker.setSettings (settings);
        return track (tracker, signal.left, signal.right, blockSize);
    }

    /** The furthest the tracker strays from the needle, in seconds, counted from
        where both were at `fromSeconds`. */
    double worstError (const Run& run, const TimecodeSignal& signal, double sampleRate, double fromSeconds)
    {
        const auto first = run.blockAt (fromSeconds, sampleRate);
        const auto truthAtFirst = signal.positions[(size_t) run.ends[first] - 1];
        auto worst = 0.0;

        for (auto i = first + 1; i < run.blocks.size(); ++i)
        {
            const auto truth = signal.positions[(size_t) run.ends[i] - 1] - truthAtFirst;
            worst = std::max (worst, std::abs (truth - run.movedBetween (first, i)));
        }

        return worst;
    }

    /** The same, at the end only. */
    double errorAtEnd (const Run& run, const TimecodeSignal& signal, double sampleRate, double fromSeconds)
    {
        const auto first = run.blockAt (fromSeconds, sampleRate);
        const auto last = run.blocks.size() - 1;
        const auto truth = signal.positions[(size_t) run.ends[last] - 1] - signal.positions[(size_t) run.ends[first] - 1];
        return truth - run.movedBetween (first, last);
    }

    bool presentThroughout (const Run& run, size_t from, size_t to)
    {
        for (auto i = from; i <= to && i < run.blocks.size(); ++i)
            if (! run.blocks[i].present)
                return false;

        return true;
    }

    bool everPresent (const Run& run)
    {
        return std::any_of (run.blocks.begin(), run.blocks.end(), [] (const PlatterMotion& m) { return m.present; });
    }

    /** A cartridge playing a record that is not moving: silence, apart from
        whatever the test adds. */
    struct Pair
    {
        std::vector<float> left, right;
    };

    Pair noisePair (double seconds, double sampleRate, double leftLevel, double rightLevel, std::uint32_t seed)
    {
        Noise noise (seed);
        Pair pair;
        const auto numSamples = (size_t) std::lround (seconds * sampleRate);

        for (size_t i = 0; i < numSamples; ++i)
        {
            pair.left.push_back ((float) (leftLevel * noise.next()));
            pair.right.push_back ((float) (rightLevel * noise.next()));
        }

        return pair;
    }
}

//==============================================================================
// Following a record
//==============================================================================

TEST_CASE ("steady speeds are followed to within a thousandth", "[timecode]")
{
    for (const auto sampleRate : { 22050.0, 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        for (const auto speed : { 1.0, 0.92, 1.08, -1.0, 0.1, 4.0 })
        {
            CAPTURE (sampleRate, speed);

            TimecodeSignal signal ({ .sampleRate = sampleRate });
            signal.play (2.0, speed);

            const auto run = track (signal, sampleRate, 256);
            const auto from = run.blockAt (0.5, sampleRate);
            const auto to = run.blocks.size() - 1;
            const auto seconds = (double) (run.ends[to] - run.ends[from]) / sampleRate;

            REQUIRE (presentThroughout (run, from, to));

            // How far it moved, which is what the deck uses, and the speed it
            // says it had at the end of each block, on average.
            const auto measured = run.movedBetween (from, to) / seconds;
            CHECK (std::abs (measured / speed - 1.0) < 0.001);

            auto totalSpeed = 0.0;
            auto ripple = 0.0;

            for (auto i = from; i <= to; ++i)
            {
                totalSpeed += run.blocks[i].endSpeed;
                ripple = std::max (ripple, std::abs (run.blocks[i].endSpeed / speed - 1.0));
            }

            CHECK (std::abs (totalSpeed / (double) (to - from + 1) / speed - 1.0) < 0.001);

            // From one block to the next the speed moves about. The quieter
            // cycles of the code bend the circle a little each turn, and at a
            // tenth of the speed the turns are slow enough for the follower to
            // pass some of that on. The distance moved is not affected.
            CHECK (ripple < (std::abs (speed) < 0.5 ? 0.05 : 0.002));
        }
    }
}

TEST_CASE ("the speed holds still from block to block through surface noise", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    for (const auto blockSize : { 64, 256, 1024 })
    {
        CAPTURE (blockSize);

        TimecodeSignal signal ({ .sampleRate = sampleRate, .leftGain = 0.8, .signalToNoise = 30.0, .humLoudness = 0.01 });
        signal.play (4.0);

        const auto run = track (signal, sampleRate, blockSize);
        const auto blockSeconds = blockSize / sampleRate;

        auto sumOfSquares = 0.0;
        auto worst = 0.0;
        auto count = 0;

        for (auto i = run.blockAt (1.0, sampleRate); i < run.blocks.size() - 1; ++i)
        {
            const auto deviation = run.blocks[i].secondsMoved / blockSeconds - 1.0;
            sumOfSquares += deviation * deviation;
            worst = std::max (worst, std::abs (deviation));
            ++count;
        }

        const auto rootMeanSquare = std::sqrt (sumOfSquares / count);
        CHECK (rootMeanSquare < 0.002);
        CHECK (worst < 0.006);
    }
}

TEST_CASE ("ten seconds forwards and back again ends where it started", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .leftGain = 0.8, .signalToNoise = 30.0 });
    // Turned round by hand, over a tenth of a second.
    signal.play (0.5);
    signal.play (10.0, 1.03);
    signal.playAt (0.1, [] (double t) { return 1.03 - 2.06 * t / 0.1; });
    signal.play (10.0, -1.03);

    const auto run = track (signal, sampleRate, 256);
    const auto start = run.blockAt (0.5, sampleRate);
    const auto end = run.blocks.size() - 1;

    // Within one cycle of the record.
    const auto back = run.movedBetween (start, end);
    const auto truth = signal.positions[(size_t) run.ends[end] - 1] - signal.positions[(size_t) run.ends[start] - 1];
    CHECK (std::abs (truth) < 0.06);
    CHECK (std::abs (back - truth) < 0.001);
}

TEST_CASE ("a scratch is followed to within five milliseconds", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    // From twice backwards to four times forwards, four times a second. Once with
    // a signal at one level throughout, and once as a cartridge gives it: louder
    // the faster the record, silent at the turn, and upside down going back.
    for (const auto louderWhenFaster : { false, true })
    {
        CAPTURE (louderWhenFaster);

        TimecodeSignal signal ({ .sampleRate = sampleRate, .leftGain = 0.8, .signalToNoise = 30.0,
                                 .louderWhenFaster = louderWhenFaster });
        signal.play (1.0);
        signal.playAt (3.0, [] (double t) { return 1.0 + 3.0 * std::sin (2.0 * std::numbers::pi * 4.0 * t); });
        signal.play (0.5);

        const auto run = track (signal, sampleRate, 256);
        const auto from = run.blockAt (0.9, sampleRate);

        REQUIRE (presentThroughout (run, from, run.blocks.size() - 1));
        CHECK (worstError (run, signal, sampleRate, 0.9) < 0.005);
        CHECK (std::abs (errorAtEnd (run, signal, sampleRate, 0.9)) < 0.002);
    }
}

TEST_CASE ("a long fast scratch drifts by less than half a millisecond a stroke", "[timecode]")
{
    // Where a cartridge's signal fades to nothing as the record turns round, the
    // tracker has to guess, and gets each turn slightly wrong. This bounds how
    // much that adds up to; with a signal that does not fade, there is no drift.
    constexpr double sampleRate = 48000.0;
    constexpr double strokesPerSecond = 8.0;
    constexpr double seconds = 6.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .leftGain = 0.8, .signalToNoise = 30.0, .louderWhenFaster = true });
    signal.play (1.0);
    signal.playAt (seconds, [] (double t) { return 1.0 + 3.0 * std::sin (2.0 * std::numbers::pi * strokesPerSecond * t); });
    signal.play (0.5);

    const auto run = track (signal, sampleRate, 256);
    const auto drift = std::abs (errorAtEnd (run, signal, sampleRate, 0.9));
    const auto turns = 2.0 * strokesPerSecond * seconds;

    CHECK (drift / turns < 0.0005);
}

TEST_CASE ("how the audio is cut into blocks makes no difference", "[timecode]")
{
    constexpr double sampleRate = 44100.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .signalToNoise = 30.0, .louderWhenFaster = true,
                             .dropouts = { { 1.5, 1.51 }, { 2.5, 2.7 } } });
    signal.play (1.0);
    signal.playAt (2.0, [] (double t) { return 1.0 + 2.0 * std::sin (2.0 * std::numbers::pi * 3.0 * t); });
    signal.play (1.0, 0.0);
    signal.play (1.0, 1.0);

    const auto reference = track (signal, sampleRate, 1);
    const auto expected = reference.movedBetween (0, reference.blocks.size() - 1) + reference.blocks.front().secondsMoved;

    for (const auto blockSize : { 64, 256, 1024, 441, 8192, signal.getNumSamples() })
    {
        CAPTURE (blockSize);

        const auto run = track (signal, sampleRate, blockSize);
        const auto moved = run.movedBetween (0, run.blocks.size() - 1) + run.blocks.front().secondsMoved;

        CHECK_THAT (moved, WithinAbs (expected, 1.0e-9));
        CHECK (run.blocks.back().present == reference.blocks.back().present);
        CHECK (run.blocks.back().turning == reference.blocks.back().turning);
        CHECK (run.blocks.back().steady == reference.blocks.back().steady);
    }
}

TEST_CASE ("the code, an imbalance, an offset and hum leave the speed alone", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    const std::vector<TimecodeSignal::Options> cases {
        { .sampleRate = sampleRate },
        { .sampleRate = sampleRate, .leftGain = 0.8 },
        { .sampleRate = sampleRate, .rightGain = 0.8 },
        { .sampleRate = sampleRate, .leftOffset = 0.2, .rightOffset = -0.1 },
        { .sampleRate = sampleRate, .humHz = 50.0, .humLoudness = 0.1 },
        { .sampleRate = sampleRate, .humHz = 60.0, .humLoudness = 0.1 },
        { .sampleRate = sampleRate, .humHz = 25.0, .humLoudness = 0.15 },
        { .sampleRate = sampleRate, .leftGain = 0.8, .signalToNoise = 30.0, .humLoudness = 0.1, .leftOffset = 0.2 },
    };

    for (size_t c = 0; c < cases.size(); ++c)
    {
        CAPTURE (c);

        for (const auto speed : { 1.0, 0.1 })
        {
            CAPTURE (speed);

            TimecodeSignal signal (cases[c]);
            signal.play (2.5, speed);

            const auto run = track (signal, sampleRate, 256);
            const auto from = run.blockAt (0.5, sampleRate);
            const auto to = run.blocks.size() - 1;
            const auto seconds = (double) (run.ends[to] - run.ends[from]) / sampleRate;

            REQUIRE (presentThroughout (run, from, to));
            CHECK (std::abs (run.movedBetween (from, to) / seconds / speed - 1.0) < 0.001);
            CHECK (worstError (run, signal, sampleRate, 0.5) < 0.0005);
        }
    }
}

//==============================================================================
// Telling a record from anything else
//==============================================================================

TEST_CASE ("nothing that is not a control record is taken for one", "[timecode]")
{
    for (const auto sampleRate : { 22050.0, 48000.0, 192000.0 })
    {
        CAPTURE (sampleRate);

        const auto check = [sampleRate] (const Pair& pair, TimecodeTracker::Signal expected)
        {
            TimecodeTracker tracker;
            tracker.prepare (sampleRate);
            const auto run = track (tracker, pair.left, pair.right, 256);

            CHECK (! everPresent (run));
            CHECK (tracker.getSignal() == expected);
        };

        SECTION ("silence")
        {
            check (noisePair (1.0, sampleRate, 0.0, 0.0, 1), TimecodeTracker::Signal::none);
        }

        SECTION ("noise from the input itself, below the gate")
        {
            check (noisePair (1.0, sampleRate, 0.0005, 0.0005, 2), TimecodeTracker::Signal::none);
        }

        SECTION ("white noise")
        {
            for (std::uint32_t seed = 1; seed <= 5; ++seed)
            {
                const auto pair = noisePair (2.0, sampleRate, 0.1, 0.1, seed);
                TimecodeTracker tracker;
                tracker.prepare (sampleRate);
                CHECK (! everPresent (track (tracker, pair.left, pair.right, 256)));
            }
        }

        SECTION ("hum, the same on both channels")
        {
            Pair pair;

            for (int i = 0; i < (int) sampleRate; ++i)
            {
                const auto t = i / sampleRate;
                const auto hum = 0.2 * std::sin (2.0 * std::numbers::pi * 50.0 * t)
                               + 0.05 * std::sin (2.0 * std::numbers::pi * 150.0 * t);
                pair.left.push_back ((float) hum);
                pair.right.push_back ((float) hum);
            }

            check (pair, TimecodeTracker::Signal::sameOnBoth);
        }

        SECTION ("a control record on one channel and nothing on the other")
        {
            TimecodeSignal signal ({ .sampleRate = sampleRate, .rightGain = 0.0 });
            signal.play (1.0);
            check ({ signal.left, signal.right }, TimecodeTracker::Signal::oneChannel);
        }

        SECTION ("a control record on one channel and its noise on the other")
        {
            TimecodeSignal signal ({ .sampleRate = sampleRate, .rightGain = 0.0 });
            signal.play (1.0);
            auto pair = noisePair (1.0, sampleRate, 0.0, 0.01, 3);
            pair.left = signal.left;
            check (pair, TimecodeTracker::Signal::oneChannel);
        }

        SECTION ("a control record through a mono input")
        {
            TimecodeSignal signal ({ .sampleRate = sampleRate });
            signal.play (1.0);
            check ({ signal.left, signal.left }, TimecodeTracker::Signal::sameOnBoth);
        }
    }
}

//==============================================================================
// When the signal comes and goes
//==============================================================================

TEST_CASE ("a speck of dust is carried across", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .signalToNoise = 30.0, .dropouts = { { 1.0, 1.015 } } });
    signal.play (2.0);

    const auto run = track (signal, sampleRate, 64);
    const auto from = run.blockAt (0.5, sampleRate);

    // During the gap the guess is out by a fraction of a cycle; once the signal
    // is back, where the point has got to puts it right.
    CHECK (presentThroughout (run, from, run.blocks.size() - 1));
    CHECK (worstError (run, signal, sampleRate, 0.5) < 0.0005);
    CHECK (std::abs (errorAtEnd (run, signal, sampleRate, 0.5)) < 0.00002);
}

TEST_CASE ("a longer dropout stops the deck, and the record is picked up again", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .signalToNoise = 30.0, .dropouts = { { 1.0, 1.1 } } });
    signal.play (2.0);

    const auto run = track (signal, sampleRate, 64);

    // Gone well before the signal comes back, and back within the time it takes
    // to settle after it does.
    CHECK (! run.blocks[run.blockAt (1.05, sampleRate)].present);
    CHECK (! run.blocks[run.blockAt (1.1, sampleRate)].present);
    CHECK (run.blocks[run.blockAt (1.14, sampleRate)].present);

    // The deck carried on at the old speed for no more than the gate waits.
    const auto during = run.movedBetween (run.blockAt (1.0, sampleRate), run.blockAt (1.1, sampleRate));
    CHECK (during < 0.025);

    // Once back, it follows again with no further error.
    CHECK (worstError (run, signal, sampleRate, 1.2) < 0.0001);
}

TEST_CASE ("a needle drop comes in at full speed once it has settled", "[timecode]")
{
    for (const auto sampleRate : { 22050.0, 48000.0, 192000.0 })
    {
        CAPTURE (sampleRate);

        // A thump as the needle lands, then the record.
        TimecodeSignal signal ({ .sampleRate = sampleRate, .signalToNoise = 30.0 });
        signal.play (1.0, 1.0);

        for (int i = 0; i < (int) (0.003 * sampleRate); ++i)
        {
            signal.left[(size_t) i] += 0.8f;
            signal.right[(size_t) i] -= 0.6f;
        }

        const auto run = track (signal, sampleRate, 64);

        size_t first = 0;

        while (first < run.blocks.size() && ! run.blocks[first].present)
            ++first;

        REQUIRE (first < run.blocks.size());

        const auto arrived = run.ends[first] / sampleRate;
        CHECK (arrived < 0.045);

        // At speed from the first block, not winding up to it.
        CHECK (run.blocks[first].startSpeed > 0.98);
        CHECK (run.blocks[first].endSpeed > 0.98);
        CHECK (run.blocks[first + 1].startSpeed > 0.98);
        CHECK (worstError (run, signal, sampleRate, arrived) < 0.0002);
    }
}

TEST_CASE ("a record held still and let go is followed from the moment it moves", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .signalToNoise = 30.0, .louderWhenFaster = true });
    signal.play (1.0);
    signal.playAt (0.05, [] (double t) { return 1.0 - t / 0.05; });
    signal.play (1.0, 0.0);
    signal.playAt (0.05, [] (double t) { return t / 0.05; });
    signal.play (1.0);

    const auto run = track (signal, sampleRate, 64);

    // Held: no signal, so not present, and after a quarter of a second no longer
    // turning either.
    CHECK (! run.blocks[run.blockAt (1.5, sampleRate)].present);
    CHECK (run.blocks[run.blockAt (1.1, sampleRate)].turning);
    CHECK (! run.blocks[run.blockAt (1.5, sampleRate)].turning);
    CHECK (run.blocks[run.blockAt (1.5, sampleRate)].secondsMoved == 0.0);

    // Let go: followed with hardly anything of the start lost.
    CHECK (run.blocks[run.blockAt (2.08, sampleRate)].present);
    CHECK (worstError (run, signal, sampleRate, 0.9) < 0.002);
}

//==============================================================================
// Turning, steady and the speed for the tempo
//==============================================================================

TEST_CASE ("a record left to play is steady, and its speed is given", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .signalToNoise = 30.0 });
    signal.play (1.5, 1.03);
    signal.play (1.0, 1.2);
    signal.play (1.0, 3.0);

    const auto run = track (signal, sampleRate, 256);

    CHECK (! run.blocks[run.blockAt (0.3, sampleRate)].steady);

    const auto& settled = run.blocks[run.blockAt (1.45, sampleRate)];
    REQUIRE (settled.steady);
    CHECK (settled.steadySpeed > 1.03 * 0.9995);
    CHECK (settled.steadySpeed < 1.03 * 1.0005);

    // A change of more than a tenth stops it being steady at once.
    CHECK (! run.blocks[run.blockAt (1.52, sampleRate)].steady);
    CHECK (run.blocks[run.blockAt (2.45, sampleRate)].steady);
    CHECK_THAT (run.blocks[run.blockAt (2.45, sampleRate)].steadySpeed, WithinRel (1.2, 0.0005));

    // Faster than twice its speed is never steady.
    CHECK (! run.blocks.back().steady);
    CHECK (run.blocks.back().steadySpeed == 0.0);
}

TEST_CASE ("a record played backwards is turning but never steady", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate });
    signal.play (2.0, -1.0);

    const auto run = track (signal, sampleRate, 256);

    CHECK (run.blocks.back().turning);
    CHECK (! run.blocks.back().steady);
}

//==============================================================================
// Settings
//==============================================================================

TEST_CASE ("the plugs the wrong way round are put right by the direction", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .swapped = true });
    signal.play (2.0);

    // Read as it comes, the record runs backwards.
    const auto wrong = track (signal, sampleRate, 256);
    CHECK (wrong.blocks.back().endSpeed < -0.99);

    TimecodeSettings settings;
    settings.direction = TimecodeDirection::anticlockwise;
    const auto right = track (signal, sampleRate, 256, settings);
    CHECK_THAT (right.blocks.back().endSpeed, WithinRel (1.0, 0.001));
}

TEST_CASE ("at 45 the track still plays at its own speed", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    // The record is made for 33, so at 45 its tone is 1.35 times as high.
    TimecodeSignal signal ({ .sampleRate = sampleRate, .carrierHz = 1350.0 });
    signal.play (2.0);

    TimecodeSettings settings;
    settings.carrierHz = opendj::timecodeCarrierAt (TimecodeRpm::fortyFive, 1000.0);
    const auto run = track (signal, sampleRate, 256, settings);

    CHECK_THAT (run.blocks.back().endSpeed, WithinRel (1.0, 0.001));
}

TEST_CASE ("settings out of range are made usable", "[timecode]")
{
    TimecodeTracker tracker;

    TimecodeSettings settings;
    settings.carrierHz = -5.0;
    settings.gateLevel = std::numeric_limits<float>::quiet_NaN();
    tracker.setSettings (settings);

    CHECK (tracker.getSettings().carrierHz == 1000.0);
    CHECK (tracker.getSettings().gateLevel > 0.0f);

    settings.carrierHz = std::numeric_limits<double>::infinity();
    settings.gateLevel = 0.0f;
    tracker.setSettings (settings);

    CHECK (tracker.getSettings().carrierHz == 1000.0);
    CHECK (tracker.getSettings().gateLevel > 0.0f);
}

//==============================================================================
// Input it has to survive
//==============================================================================

TEST_CASE ("samples that are not numbers are a moment's silence", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate });
    signal.play (2.0);

    const auto nan = std::numeric_limits<float>::quiet_NaN();
    const auto infinity = std::numeric_limits<float>::infinity();

    // Single bad samples here and there, and a run of them.
    for (size_t i = 30000; i < signal.left.size(); i += 4801)
        signal.left[i] = nan;

    for (size_t i = 40000; i < signal.right.size(); i += 7001)
        signal.right[i] = -infinity;

    for (size_t i = 60000; i < 60200; ++i)
        signal.left[i] = signal.right[i] = 1.0e30f;

    const auto run = track (signal, sampleRate, 256);

    for (const auto& block : run.blocks)
    {
        REQUIRE (std::isfinite (block.secondsMoved));
        REQUIRE (std::isfinite (block.startSpeed));
        REQUIRE (std::isfinite (block.endSpeed));
        REQUIRE (std::isfinite (block.steadySpeed));
    }

    CHECK (presentThroughout (run, run.blockAt (0.5, sampleRate), run.blocks.size() - 1));
    CHECK (worstError (run, signal, sampleRate, 0.5) < 0.0002);
}

TEST_CASE ("an empty block changes nothing", "[timecode]")
{
    TimecodeTracker tracker;
    tracker.prepare (48000.0);

    const auto empty = tracker.process (nullptr, nullptr, 0);
    CHECK (! empty.present);
    CHECK (empty.secondsMoved == 0.0);

    TimecodeSignal signal ({});
    signal.play (1.0);
    track (tracker, signal.left, signal.right, 512);

    const auto before = tracker.process (nullptr, nullptr, 0);
    CHECK (before.present);
    CHECK (before.secondsMoved == 0.0);
    CHECK_THAT (before.startSpeed, Catch::Matchers::WithinAbs (before.endSpeed, 0.0));

    CHECK (tracker.process (signal.left.data(), signal.right.data(), -3).secondsMoved == 0.0);
}

TEST_CASE ("any sample rate it may be given is usable", "[timecode]")
{
    for (const auto bad : { 0.0, -48000.0, std::numeric_limits<double>::quiet_NaN(), 1.0e12 })
    {
        TimecodeTracker tracker;
        tracker.prepare (bad);

        TimecodeSignal signal ({ .sampleRate = 44100.0 });
        signal.play (1.0);
        const auto run = track (tracker, signal.left, signal.right, 256);

        CHECK (run.blocks.back().present);
        CHECK_THAT (run.blocks.back().endSpeed, WithinRel (1.0, 0.001));
    }
}

TEST_CASE ("reset forgets the record", "[timecode]")
{
    TimecodeTracker tracker;
    tracker.prepare (48000.0);

    TimecodeSignal signal ({});
    signal.play (1.0);
    track (tracker, signal.left, signal.right, 256);

    tracker.reset();

    const std::vector<float> silence (256, 0.0f);
    const auto motion = tracker.process (silence.data(), silence.data(), 256);
    CHECK (! motion.present);
    CHECK (! motion.turning);
    CHECK (motion.secondsMoved == 0.0);
    CHECK (tracker.getSignal() == TimecodeTracker::Signal::none);
}

//==============================================================================
// Meter and scope
//==============================================================================

TEST_CASE ("the meter reads the signal and the scope draws a circle", "[timecode]")
{
    constexpr double sampleRate = 48000.0;

    TimecodeSignal signal ({ .sampleRate = sampleRate, .leftOffset = 0.3 });
    signal.play (1.0);

    TimecodeTracker tracker;
    tracker.prepare (sampleRate);
    track (tracker, signal.left, signal.right, 256);

    // Between the quieter cycles of the code, at three quarters of full size, and
    // the louder ones.
    CHECK (tracker.getLevel() > 0.3f);
    CHECK (tracker.getLevel() < 0.5f);

    std::array<TimecodeTracker::ScopePoint, TimecodeTracker::numScopePoints> points;
    tracker.getScope (points);

    // Every point is near the circle, and the offset is gone.
    auto sumLeft = 0.0;

    for (const auto& point : points)
    {
        const auto radius = std::sqrt (point.left * point.left + point.right * point.right);
        CHECK (radius > 0.2f);
        CHECK (radius < 0.55f);
        sumLeft += point.left;
    }

    CHECK (std::abs (sumLeft / TimecodeTracker::numScopePoints) < 0.1);
}

//==============================================================================
// Calibration
//==============================================================================

namespace
{
    TimecodeCalibration::Result calibrate (const std::vector<float>& left, const std::vector<float>& right,
                                           double sampleRate, TimecodeRpm rpm = TimecodeRpm::thirtyThree)
    {
        TimecodeCalibration calibration;
        calibration.start (sampleRate, rpm);

        for (size_t start = 0; start < left.size() && calibration.isListening(); start += 512)
        {
            const auto length = (int) std::min ((size_t) 512, left.size() - start);
            calibration.process (left.data() + start, right.data() + start, length);
        }

        return calibration.getResult();
    }

    TimecodeCalibration::Result calibrate (const TimecodeSignal::Options& options, double speed = 1.0,
                                           TimecodeRpm rpm = TimecodeRpm::thirtyThree)
    {
        TimecodeSignal signal (options);
        signal.play (2.5, speed);
        return calibrate (signal.left, signal.right, options.sampleRate, rpm);
    }
}

TEST_CASE ("calibration finds each record's tone and direction", "[timecode][calibration]")
{
    for (const auto sampleRate : { 44100.0, 96000.0 })
    {
        for (const auto carrier : { 1000.0, 1300.0, 2000.0 })
        {
            CAPTURE (sampleRate, carrier);

            const auto result = calibrate ({ .sampleRate = sampleRate, .carrierHz = carrier, .leftGain = 0.8,
                                             .signalToNoise = 30.0, .humLoudness = 0.02 });

            REQUIRE (result.outcome == TimecodeCalibration::Outcome::found);
            CHECK_THAT (result.carrierAt33, Catch::Matchers::WithinAbs (carrier, 0.0));
            CHECK_THAT (result.measuredHz, WithinRel (carrier, 0.001));
            CHECK (result.direction == TimecodeDirection::clockwise);
        }
    }
}

TEST_CASE ("calibration snaps a turntable's pitch error to the record's tone", "[timecode][calibration]")
{
    // Pitch left two percent up: the reading says so, the stored tone does not.
    const auto result = calibrate ({ .carrierHz = 1000.0 }, 1.02);

    REQUIRE (result.outcome == TimecodeCalibration::Outcome::found);
    CHECK_THAT (result.measuredHz, WithinRel (1020.0, 0.001));
    CHECK (result.carrierAt33 == 1000.0);
}

TEST_CASE ("calibration turns swapped plugs into a direction", "[timecode][calibration]")
{
    const auto result = calibrate ({ .swapped = true });

    REQUIRE (result.outcome == TimecodeCalibration::Outcome::found);
    CHECK (result.direction == TimecodeDirection::anticlockwise);

    // And what it found is what the tracker then needs.
    TimecodeSignal signal ({ .swapped = true });
    signal.play (1.5);

    TimecodeSettings settings;
    settings.carrierHz = result.carrierAt33;
    settings.direction = result.direction;
    settings.gateLevel = result.gateLevel;
    const auto run = track (signal, 48000.0, 256, settings);
    CHECK_THAT (run.blocks.back().endSpeed, WithinRel (1.0, 0.001));
}

TEST_CASE ("calibration at 45 finds the record's tone at 33", "[timecode][calibration]")
{
    const auto at45 = calibrate ({ .carrierHz = 1350.0 }, 1.0, TimecodeRpm::fortyFive);
    REQUIRE (at45.outcome == TimecodeCalibration::Outcome::found);
    CHECK (at45.carrierAt33 == 1000.0);

    // The same record at 45 with 33 chosen reads close to another make of
    // record. That is why the speed is asked for rather than guessed.
    const auto wrongSpeed = calibrate ({ .carrierHz = 1350.0 });
    REQUIRE (wrongSpeed.outcome == TimecodeCalibration::Outcome::found);
    CHECK (wrongSpeed.carrierAt33 == 1300.0);
}

TEST_CASE ("calibration sets the gate thirty decibels below the record", "[timecode][calibration]")
{
    const auto loud = calibrate ({ .loudness = 0.5 });
    REQUIRE (loud.outcome == TimecodeCalibration::Outcome::found);
    CHECK (loud.level > 0.3f);
    CHECK (loud.level < 0.5f);
    CHECK_THAT (loud.gateLevel, WithinRel (0.03f * loud.level, 0.001f));

    // Never so low that the noise of the input could open it.
    const auto quiet = calibrate ({ .loudness = 0.01 });
    REQUIRE (quiet.outcome == TimecodeCalibration::Outcome::found);
    CHECK_THAT (quiet.gateLevel, Catch::Matchers::WithinRel (0.001f, 1.0e-6f));
}

TEST_CASE ("calibration says why it could not tell", "[timecode][calibration]")
{
    constexpr double sampleRate = 48000.0;
    using Outcome = TimecodeCalibration::Outcome;

    SECTION ("silence")
    {
        const auto pair = noisePair (2.5, sampleRate, 0.0001, 0.0001, 1);
        CHECK (calibrate (pair.left, pair.right, sampleRate).outcome == Outcome::silence);
    }

    SECTION ("noise")
    {
        const auto pair = noisePair (2.5, sampleRate, 0.1, 0.1, 2);
        CHECK (calibrate (pair.left, pair.right, sampleRate).outcome == Outcome::noise);
    }

    SECTION ("one channel dead")
    {
        CHECK (calibrate ({ .sampleRate = sampleRate, .rightGain = 0.0 }).outcome == Outcome::oneChannel);
    }

    SECTION ("a mono input")
    {
        TimecodeSignal signal ({ .sampleRate = sampleRate });
        signal.play (2.5);
        CHECK (calibrate (signal.left, signal.left, sampleRate).outcome == Outcome::sameOnBoth);
    }

    SECTION ("a Traktor MK2 record, on vinyl and on CD")
    {
        // Its tone only; the way it writes its code is not copied here.
        CHECK (calibrate ({ .sampleRate = sampleRate, .carrierHz = 2500.0 }).outcome == Outcome::traktorMk2);
        CHECK (calibrate ({ .sampleRate = sampleRate, .carrierHz = 3000.0 }).outcome == Outcome::traktorMk2);
    }

    SECTION ("a 2000 Hz record at 45 with 33 chosen is not mistaken for one")
    {
        const auto result = calibrate ({ .sampleRate = sampleRate, .carrierHz = 2700.0 });
        CHECK (result.outcome == Outcome::unknownCarrier);
        CHECK_THAT (result.measuredHz, WithinRel (2700.0, 0.001));
    }

    SECTION ("a record that is not turning steadily")
    {
        TimecodeSignal signal ({ .sampleRate = sampleRate });
        signal.playAt (2.5, [] (double t) { return t; });
        CHECK (calibrate (signal.left, signal.right, sampleRate).outcome == Outcome::noise);
    }
}

TEST_CASE ("calibration listens for two seconds and ignores bad samples", "[timecode][calibration]")
{
    TimecodeSignal signal ({});
    signal.play (2.5);

    for (size_t i = 1000; i < signal.left.size(); i += 997)
        signal.left[i] = std::numeric_limits<float>::quiet_NaN();

    TimecodeCalibration calibration;
    CHECK (calibration.getResult().outcome == TimecodeCalibration::Outcome::idle);
    CHECK (calibration.getProgress() == 0.0f);

    calibration.start (48000.0, TimecodeRpm::thirtyThree);
    calibration.process (signal.left.data(), signal.right.data(), 48000);
    CHECK (calibration.isListening());
    CHECK (calibration.getProgress() > 0.4f);
    CHECK (calibration.getProgress() < 0.6f);

    calibration.process (signal.left.data() + 48000, signal.right.data() + 48000, 72000);
    CHECK (! calibration.isListening());
    CHECK (calibration.getResult().outcome == TimecodeCalibration::Outcome::found);
    CHECK (calibration.getProgress() == 1.0f);

    calibration.cancel();
    CHECK (calibration.getResult().outcome == TimecodeCalibration::Outcome::idle);
}
