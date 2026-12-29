/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "core/DriftRing.h"

#include <cmath>
#include <functional>
#include <random>
#include <vector>

using namespace opendj;

namespace
{
    constexpr double pi = 3.14159265358979323846;

    /** Two devices, each calling back in blocks at its own true rate, with a
        little jitter on when each callback comes, the way a real device's do.
        The writer sends a tone; the reader's output is checked for clicks
        with the sine recurrence y[n+1] + y[n-1] = 2 cos(w) y[n], which a pure
        tone meets almost exactly and a dropped or repeated sample breaks by
        orders of magnitude more. */
    template <typename Interpolator>
    struct TwoClocks
    {
        DriftRing<Interpolator> ring;

        double writerNominal = 48000.0, readerNominal = 48000.0;
        double writerTrue = 48000.0, readerTrue = 48000.0;
        int writerBlock = 256, readerBlock = 512;
        double jitterSeconds = 0.001;
        double toneHz = 997.0;
        double amplitude = 0.5;

        // What the run found, from `checkFrom` seconds on.
        double checkFrom = 2.0;
        double worstResidue = 0.0;
        double lowestLevelSeconds = 1.0e9, highestLevelSeconds = -1.0e9;
        double correctionSum = 0.0;
        int correctionCount = 0;
        double averageFrom = 1.0e9;      // where the correction's average starts
        int silentBlocksChecked = 0;

        // Switches for the faults.
        std::function<bool (double)> writerRuns = [] (double) { return true; };
        std::function<bool (double)> readerRuns = [] (double) { return true; };
        std::function<bool (double)> readBothChannels = [] (double) { return true; };

        std::vector<float> lastBlockLeft, lastBlockRight;

        // Where the run is, so that a second call carries on from the first.
        uint64_t writerSample = 0;
        uint64_t writerBlocks = 0, readerBlocks = 0;
        double nextWriter = 0.0, nextReader = 0.0;
        double y1 = 0.0, y2 = 0.0;
        int history = 0;
        std::mt19937 random { 1234 };
        bool lastBlockReadRight = false;

        void prepare()
        {
            ring.prepare (2, writerNominal, readerNominal, writerBlock, readerBlock);
        }

        /** Runs both devices until `seconds` into the run. */
        void run (double seconds)
        {
            std::uniform_real_distribution<double> jitter (0.0, jitterSeconds);

            std::vector<float> left ((size_t) writerBlock), right ((size_t) writerBlock);
            std::vector<float> outLeft ((size_t) readerBlock), outRight ((size_t) readerBlock);

            const auto w = 2.0 * pi * toneHz / writerNominal * (writerNominal / readerNominal);
            const auto twoCos = 2.0 * std::cos (w);

            while (true)
            {
                const auto writerTurn = nextWriter <= nextReader;
                const auto now = writerTurn ? nextWriter : nextReader;

                if (now > seconds)
                    break;

                if (writerTurn)
                {
                    if (writerRuns (now))
                    {
                        for (int i = 0; i < writerBlock; ++i)
                        {
                            const auto v = (float) (amplitude * std::sin (2.0 * pi * toneHz * (double) (writerSample + (uint64_t) i) / writerNominal));
                            left[(size_t) i] = v;
                            right[(size_t) i] = v;
                        }

                        const float* channels[] = { left.data(), right.data() };
                        ring.write (channels, 2, writerBlock, now);
                    }

                    // The tone carries on in the writer's time whether or not
                    // anyone heard it, as music on a stopped device would not;
                    // that is what makes the gap a real discontinuity.
                    writerSample += (uint64_t) writerBlock;
                    ++writerBlocks;
                    nextWriter = (double) writerBlocks * writerBlock / writerTrue + jitter (random);
                }
                else
                {
                    if (readerRuns (now))
                    {
                        const auto both = readBothChannels (now);
                        const auto levelSeconds = ring.getAvailable() / writerNominal;
                        float* channels[] = { outLeft.data(), both ? outRight.data() : nullptr };
                        ring.readInto (channels, 2, readerBlock, now);

                        lastBlockLeft = outLeft;
                        lastBlockRight = outRight;
                        lastBlockReadRight = both;

                        if (now >= checkFrom)
                        {
                            lowestLevelSeconds = std::min (lowestLevelSeconds, levelSeconds);
                            highestLevelSeconds = std::max (highestLevelSeconds, levelSeconds);

                            if (now >= averageFrom)
                            {
                                correctionSum += ring.getCorrection();
                                ++correctionCount;
                            }
                        }

                        for (int i = 0; i < readerBlock; ++i)
                        {
                            const double y = outLeft[(size_t) i];

                            if (now >= checkFrom && history >= 2)
                                worstResidue = std::max (worstResidue, std::abs (y - twoCos * y1 + y2));

                            y2 = y1;
                            y1 = y;
                            ++history;
                        }
                    }

                    ++readerBlocks;
                    nextReader = (double) readerBlocks * readerBlock / readerTrue + jitter (random);
                }
            }
        }

        double averageCorrection() const
        {
            return correctionCount > 0 ? correctionSum / correctionCount : 0.0;
        }

        /** What the correction should settle at: the reader has to take the
            writer's samples at the two clocks' true ratio. */
        double expectedCorrection() const
        {
            return (writerTrue / readerTrue) / (writerNominal / readerNominal) - 1.0;
        }
    };

    // A click is a jump of the order of the tone's own step, amplitude times
    // w, about 0.065 here; a clean tone at a ratio steered by half a percent
    // stays two orders under it.
    constexpr double clickThreshold = 0.002;
}

TEST_CASE ("a drift ring carries a tone between two clocks that disagree, without a click", "[drift]")
{
    const auto drift = GENERATE (0.001, -0.001, 0.0003, 0.0);

    TwoClocks<juce::Interpolators::WindowedSinc> clocks;
    clocks.writerTrue = 48000.0 * (1.0 + drift);
    clocks.averageFrom = 100.0;
    clocks.prepare();
    clocks.run (120.0);

    INFO ("drift " << drift);
    CHECK (clocks.ring.getDrops() == 0);
    CHECK (clocks.ring.getUnderruns() == 0);
    CHECK (clocks.ring.getSkips() == 0);
    CHECK (clocks.worstResidue < clickThreshold);

    // The steering has found the real difference between the clocks.
    CHECK (std::abs (clocks.averageCorrection() - clocks.expectedCorrection()) < 2.0e-5);

    // And the level stays within a few milliseconds of where it is held.
    const auto targetSeconds = clocks.ring.getTarget() / 48000.0;
    CHECK (clocks.lowestLevelSeconds > targetSeconds - 0.025);
    CHECK (clocks.highestLevelSeconds < targetSeconds + 0.025);
}

TEST_CASE ("a drift ring converts between rates as well as clocks", "[drift]")
{
    const auto rates = GENERATE (std::pair { 44100.0, 48000.0 }, std::pair { 48000.0, 44100.0 },
                                 std::pair { 96000.0, 48000.0 });

    TwoClocks<juce::Interpolators::WindowedSinc> clocks;
    clocks.writerNominal = rates.first;
    clocks.readerNominal = rates.second;
    clocks.writerTrue = rates.first * (1.0 - 0.0005);
    clocks.readerTrue = rates.second;
    clocks.writerBlock = 441;
    clocks.readerBlock = 480;
    clocks.averageFrom = 50.0;
    clocks.prepare();
    clocks.run (60.0);

    INFO (rates.first << " to " << rates.second);
    CHECK (clocks.ring.getDrops() == 0);
    CHECK (clocks.ring.getUnderruns() == 0);
    CHECK (clocks.ring.getSkips() == 0);
    CHECK (clocks.worstResidue < clickThreshold);
    CHECK (std::abs (clocks.averageCorrection() - clocks.expectedCorrection()) < 2.0e-5);
}

TEST_CASE ("a drift ring keeps more in hand when its callbacks come unevenly", "[drift]")
{
    // Callbacks up to 6 ms late, against the 5 ms the ring starts with. It
    // may run dry a few times while it learns that, and then not again.
    TwoClocks<juce::Interpolators::WindowedSinc> clocks;
    clocks.writerTrue = 48000.0 * 1.0005;
    clocks.jitterSeconds = 0.006;
    clocks.checkFrom = 1.0e9;
    clocks.prepare();
    clocks.run (30.0);

    const auto early = clocks.ring.getUnderruns();
    CHECK (early <= 3);

    clocks.checkFrom = 31.0;
    clocks.run (120.0);

    CHECK (clocks.ring.getUnderruns() == early);
    CHECK (clocks.ring.getDrops() == 0);
    CHECK (clocks.ring.getSkips() == 0);
    CHECK (clocks.worstResidue < clickThreshold);
    CHECK (clocks.ring.getLatencySeconds() < 0.060);
}

TEST_CASE ("a drift ring holds its level for an hour", "[drift]")
{
    // The steering does not depend on the interpolator, and the windowed sinc
    // over an hour would take most of a minute, so the cheap one stands in.
    TwoClocks<juce::Interpolators::Linear> clocks;
    clocks.writerTrue = 48000.0 * 1.001;
    clocks.readerTrue = 48000.0 * 0.9997;
    clocks.checkFrom = 60.0;
    clocks.averageFrom = 3000.0;
    clocks.prepare();
    clocks.run (3600.0);

    CHECK (clocks.ring.getDrops() == 0);
    CHECK (clocks.ring.getUnderruns() == 0);
    CHECK (clocks.ring.getSkips() == 0);

    // A linear interpolator is not clean, but anything near a click would be.
    CHECK (clocks.worstResidue < 0.01);
    CHECK (std::abs (clocks.averageCorrection() - clocks.expectedCorrection()) < 1.0e-5);

    // After the first minute the level never strays further than 5 ms.
    const auto targetSeconds = clocks.ring.getTarget() / 48000.0;
    CHECK (clocks.lowestLevelSeconds > targetSeconds - 0.005 - 512 / 48000.0);
    CHECK (clocks.highestLevelSeconds < targetSeconds + 0.005 + 512 / 48000.0);
}

TEST_CASE ("a drift ring plays silence when its writer stops, and plays again after", "[drift]")
{
    TwoClocks<juce::Interpolators::WindowedSinc> clocks;
    clocks.writerTrue = 48000.0 * 1.0005;
    clocks.writerRuns = [] (double t) { return t < 10.0 || t >= 12.0; };
    clocks.checkFrom = 1.0e9;           // a gap is a click, and is meant to be
    clocks.prepare();
    clocks.run (11.0);

    CHECK (clocks.ring.getUnderruns() == 1);

    // Silence while the writer is away.
    float loudestWhileAway = 0.0f;

    for (auto v : clocks.lastBlockLeft)
        loudestWhileAway = std::max (loudestWhileAway, std::abs (v));

    CHECK (loudestWhileAway < 1.0e-9f);

    clocks.run (30.0);
    CHECK (clocks.ring.getUnderruns() == 1);
    CHECK (clocks.ring.getSkips() == 0);

    float loudest = 0.0f;

    for (auto v : clocks.lastBlockLeft)
        loudest = std::max (loudest, std::abs (v));

    CHECK (loudest > 0.4f);
}

TEST_CASE ("a drift ring skips the backlog when its reader comes back", "[drift]")
{
    // The reader's device went away and came back: the writer filled the ring
    // and dropped the rest, and the reader starts again from the working
    // level rather than a ring's worth late.
    TwoClocks<juce::Interpolators::WindowedSinc> clocks;
    clocks.readerRuns = [] (double t) { return t < 5.0 || t >= 7.0; };
    clocks.checkFrom = 8.0;
    clocks.prepare();
    clocks.run (20.0);

    CHECK (clocks.ring.getDrops() > 0);
    CHECK (clocks.ring.getSkips() == 1);
    CHECK (clocks.ring.getUnderruns() == 0);
    CHECK (clocks.worstResidue < clickThreshold);

    const auto targetSeconds = clocks.ring.getTarget() / 48000.0;
    CHECK (clocks.highestLevelSeconds < targetSeconds + 0.025);
}

TEST_CASE ("a drift ring keeps a channel nobody reads in step with the others", "[drift]")
{
    TwoClocks<juce::Interpolators::WindowedSinc> clocks;
    clocks.writerTrue = 48000.0 * 1.001;
    clocks.readBothChannels = [] (double t) { return t < 3.0 || t >= 6.0; };
    clocks.prepare();
    clocks.run (8.0);

    // Both channels carry the same tone, so read together again they match
    // sample for sample.
    REQUIRE (clocks.lastBlockReadRight);
    float largestDifference = 1.0f;

    if (clocks.lastBlockLeft.size() == clocks.lastBlockRight.size())
    {
        largestDifference = 0.0f;

        for (size_t i = 0; i < clocks.lastBlockLeft.size(); ++i)
            largestDifference = std::max (largestDifference, std::abs (clocks.lastBlockLeft[i] - clocks.lastBlockRight[i]));
    }

    CHECK (largestDifference < 1.0e-9f);
}

TEST_CASE ("a drift ring fills missing channels with silence", "[drift]")
{
    DriftRing<juce::Interpolators::Linear> ring;
    ring.prepare (2, 48000.0, 48000.0, 64, 64);

    std::vector<float> ones (64, 1.0f);
    const float* oneChannel[] = { ones.data() };

    for (int i = 0; i < 64; ++i)
        ring.write (oneChannel, 1, 64, i * 64 / 48000.0);

    std::vector<float> a (64, 9.0f), b (64, 9.0f), c (64, 9.0f);
    float* three[] = { a.data(), b.data(), c.data() };

    for (int i = 0; i < 4; ++i)
        ring.readInto (three, 3, 64, 1.0 + i * 64 / 48000.0);

    CHECK (std::abs (a[63] - 1.0f) < 1.0e-6f);
    CHECK (std::abs (b[63]) < 1.0e-9f);     // written as silence
    CHECK (std::abs (c[63]) < 1.0e-9f);     // past the ring's channels, cleared
}

TEST_CASE ("an unprepared drift ring plays silence and takes nothing", "[drift]")
{
    DriftRing<> ring;

    std::vector<float> in (32, 1.0f), out (32, 9.0f);
    const float* source[] = { in.data() };
    float* destination[] = { out.data() };

    ring.write (source, 1, 32, 0.0);
    ring.readInto (destination, 1, 32, 0.0);

    CHECK (std::abs (out[0]) < 1.0e-9f);
    CHECK (ring.getAvailable() == 0);
}
