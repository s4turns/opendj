/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/AudioEngine.h"
#include "core/TempoMath.h"

#include <chrono>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <thread>
#include <vector>

using namespace opendj;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    /** A minute of nothing much. The beat grid is put on it by hand. */
    struct QuietFile
    {
        QuietFile()
        {
            juce::AudioBuffer<float> audio (2, (int) (60.0 * 8000.0));
            audio.clear();

            juce::WavAudioFormat wav;
            auto stream = std::make_unique<juce::FileOutputStream> (file.getFile());
            REQUIRE (stream->openedOk());

            std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.release(), 8000.0, 2, 16, {}, 0));
            REQUIRE (writer != nullptr);
            REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        }

        juce::TemporaryFile file { ".wav" };
    };

    /** An engine and the sound card it does not have. */
    struct Player
    {
        Player (const juce::File& track, double bpm)
        {
            engine.prepareToPlay (sampleRate, blockSize);

            for (size_t i = 0; i < storage.size(); ++i)
            {
                storage[i].assign ((size_t) blockSize, 0.0f);
                outputs[i] = storage[i].data();
            }

            REQUIRE (deck().loadFile (track));
            REQUIRE (deck().setBeatGrid (bpm, 0.0));
            engine.getMixer().setChannelFader (0, 1.0f);
        }

        Deck& deck() { return engine.getDeck (0); }
        double tempo() const { return engine.getEffectiveBpm (0); }

        /** Where the deck is, in beats. */
        double beat() { return deck().getPositionSeconds() / deck().getAnalysis()->secondsPerBeat(); }

        AudioEngine engine;
        std::array<std::vector<float>, 4> storage;
        std::array<float*, 4> outputs {};
    };

    /** Plays at the speed a sound card would: Link keeps time by the clock on
        the wall, and so must whatever is compared with it. */
    void play (std::initializer_list<Player*> players, double seconds)
    {
        using Clock = std::chrono::steady_clock;

        const auto block = std::chrono::duration<double> (blockSize / sampleRate);
        const auto start = Clock::now();
        const auto blocks = (int) (seconds / block.count());

        for (int i = 0; i < blocks; ++i)
        {
            for (auto* player : players)
            {
                player->engine.renderNextBlock (player->outputs.data(), (int) player->outputs.size(), blockSize);

                if (i % 10 == 0)
                    player->engine.updateLink();
            }

            const auto due = start + std::chrono::duration_cast<Clock::duration> (block * (i + 1));

            // A sound card is never late, but macOS may wake a program with no
            // window up to 75 ms late to save power, so there it stays awake.
           #if JUCE_MAC
            while (Clock::now() < due)
                std::this_thread::yield();
           #else
            std::this_thread::sleep_until (due);
           #endif
        }
    }

    /** Whether somebody on this network is using Link already. These tests set
        the tempo, and it is not theirs to set. */
    bool somebodyIsUsingLink()
    {
        LinkSession look;
        look.setEnabled (true);

        for (int i = 0; i < 25; ++i)
        {
            if (look.getNumPeers() > 0)
                return true;

            std::this_thread::sleep_for (std::chrono::milliseconds (100));
        }

        return false;
    }
}

#define REQUIRE_A_QUIET_NETWORK() \
    do { \
        if (! LinkSession::isAvailable())  SKIP ("built without Link"); \
        if (somebodyIsUsingLink())         SKIP ("somebody on this network is using Link"); \
    } while (false)

TEST_CASE ("a difference in beats is brought to the near side", "[link]")
{
    REQUIRE_THAT (LinkSession::wrapped (0.2, 1.0), WithinAbs (0.2, 1.0e-12));
    REQUIRE_THAT (LinkSession::wrapped (0.8, 1.0), WithinAbs (-0.2, 1.0e-12));
    REQUIRE_THAT (LinkSession::wrapped (-7.9, 4.0), WithinAbs (0.1, 1.0e-9));
    REQUIRE_THAT (LinkSession::wrapped (101.0, 4.0), WithinAbs (1.0, 1.0e-9));
}

TEST_CASE ("two tempos an octave apart are the same tempo", "[link][tempo]")
{
    REQUIRE_THAT (tempo::beatsPerBeat (128.0, 128.0), WithinAbs (1.0, 1.0e-12));
    REQUIRE_THAT (tempo::beatsPerBeat (140.0, 70.0), WithinAbs (2.0, 1.0e-12));
    REQUIRE_THAT (tempo::beatsPerBeat (71.0, 140.0), WithinAbs (0.5, 1.0e-12));

    // Not near enough to be either, so nothing is made of it.
    REQUIRE_THAT (tempo::beatsPerBeat (100.0, 70.0), WithinAbs (1.0, 1.0e-12));
    REQUIRE_THAT (tempo::beatsPerBeat (0.0, 70.0), WithinAbs (1.0, 1.0e-12));
}

TEST_CASE ("Link does nothing until it is asked to", "[link]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    QuietFile file;
    Player player (file.file.getFile(), 120.0);

    player.deck().play();
    play ({ &player }, 0.3);

    REQUIRE_FALSE (player.engine.getLink().isEnabled());
    REQUIRE (player.engine.getLink().getNumPeers() == 0);
    REQUIRE (player.engine.getLink().getTempo() == 0.0);
    REQUIRE (player.deck().getRateTrim() == 1.0);
    REQUIRE_FALSE (player.engine.syncDeckToLink (0));
    REQUIRE_THAT (player.tempo(), WithinAbs (120.0, 1.0e-9));
}

TEST_CASE ("alone in a Link session, the session is what the deck is", "[link][network]")
{
    REQUIRE_A_QUIET_NETWORK();

    juce::ScopedJuceInitialiser_GUI juce;
    QuietFile file;
    Player player (file.file.getFile(), 120.0);
    auto& link = player.engine.getLink();

    link.setEnabled (true);
    REQUIRE (link.isEnabled());

    player.deck().setTempoRatio (1.05);
    player.deck().play();
    play ({ &player }, 1.5);

    REQUIRE_THAT (link.getTempo(), WithinAbs (126.0, 0.02));
    REQUIRE (player.deck().getRateTrim() == 1.0);

    // On the beat, and on the bar, so that whoever joins is as well.
    REQUIRE_THAT (link.beatsAhead (player.beat(), 0.0, 1.0), WithinAbs (0.0, 0.1));

    // A jump of two beats takes the bar with it.
    player.deck().seekToSeconds (player.deck().getPositionSeconds() + 1.0);
    play ({ &player }, 1.0);
    REQUIRE_THAT (link.beatsAhead (player.beat(), 0.0, 1.0), WithinAbs (0.0, 0.1));

    link.setEnabled (false);
    REQUIRE (link.getTempo() == 0.0);
}

TEST_CASE ("a second player joins the first on its beat, and follows its tempo", "[link][network]")
{
    REQUIRE_A_QUIET_NETWORK();

    juce::ScopedJuceInitialiser_GUI juce;
    QuietFile file;
    Player first (file.file.getFile(), 120.0), second (file.file.getFile(), 126.0);

    const auto apart = [&] { return LinkSession::wrapped (first.beat() - second.beat(), 1.0); };

    first.engine.getLink().setEnabled (true);
    first.deck().play();
    play ({ &first, &second }, 1.0);

    second.engine.getLink().setEnabled (true);

    for (int i = 0; i < 50 && first.engine.getLink().getNumPeers() == 0; ++i)
        play ({ &first, &second }, 0.1);

    if (first.engine.getLink().getNumPeers() == 0)
        SKIP ("no way to itself over the network from here");

    play ({ &first, &second }, 1.0);

    // The second starts at a tempo and a moment of its own, and is brought to
    // the first's at once.
    second.deck().seekToSeconds (7.3);
    second.deck().play();
    play ({ &first, &second }, 1.0);

    REQUIRE_THAT (first.tempo(), WithinAbs (120.0, 0.02));
    REQUIRE_THAT (second.tempo(), WithinAbs (120.0, 0.05));
    REQUIRE_THAT (apart(), WithinAbs (0.0, 0.1));

    // The first pushes its fader, and the second goes with it, still on the beat.
    first.deck().setTempoRatio (1.04);
    play ({ &first, &second }, 1.5);

    REQUIRE_THAT (first.tempo(), WithinAbs (124.8, 0.02));
    REQUIRE_THAT (second.tempo(), WithinAbs (124.8, 0.05));
    REQUIRE_THAT (apart(), WithinAbs (0.0, 0.1));

    // The other way round works just the same.
    second.deck().setTempoRatio (second.deck().getTempoRatio() * 0.97);
    play ({ &first, &second }, 1.5);
    REQUIRE_THAT (first.tempo(), WithinAbs (124.8 * 0.97, 0.05));

    // Knocked off the beat, the second is pulled back without a jump.
    second.deck().seekToSeconds (second.deck().getPositionSeconds() + 0.1);
    play ({ &first, &second }, 0.5);
    const auto knocked = std::abs (apart());
    REQUIRE (knocked > 0.1);
    play ({ &first, &second }, 6.0);
    REQUIRE (std::abs (apart()) < knocked * 0.7);

    // Too far off to be worth stretching to, a track is left as it was.
    second.deck().pause();
    play ({ &first, &second }, 0.5);
    REQUIRE (second.deck().setBeatGrid (96.0, 0.0));
    second.deck().setTempoRatio (1.0);
    second.deck().play();
    play ({ &first, &second }, 1.0);
    REQUIRE_THAT (second.tempo(), WithinAbs (96.0, 0.02));
    REQUIRE_THAT (first.tempo(), WithinAbs (124.8 * 0.97, 0.05));
}
