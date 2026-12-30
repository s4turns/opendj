/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/Deck.h"
#include "core/ResidentAudio.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>

using Catch::Matchers::WithinAbs;
using opendj::residency::Span;

namespace
{
    opendj::residency::DeckPlaces placesAt (double position, double length = 600.0)
    {
        opendj::residency::DeckPlaces places;
        places.positionSeconds = position;
        places.lengthSeconds = length;
        return places;
    }

    /** Some systems allow a process only a few locked megabytes, and CI
        machines are among them. What is checked then is only that nothing
        is counted as locked that is not. */
    bool lockingIsAllowed (bool kept)
    {
        if (! kept)
            WARN ("This system would not lock the memory asked for; checking the bookkeeping only");

        return kept;
    }
}

TEST_CASE ("a deck keeps a stretch around its playhead", "[residency]")
{
    const auto kept = opendj::residency::secondsToKeep (placesAt (100.0));

    REQUIRE (kept.size() == 1);
    CHECK_THAT (kept[0].getStart(), WithinAbs (100.0 - opendj::residency::secondsBehind, 1e-9));
    CHECK_THAT (kept[0].getEnd(), WithinAbs (100.0 + opendj::residency::secondsAhead, 1e-9));
}

TEST_CASE ("a deck playing faster, or backwards, looks further ahead", "[residency]")
{
    auto places = placesAt (100.0);
    places.tempoRatio = 1.5;
    CHECK_THAT (opendj::residency::secondsToKeep (places)[0].getEnd(),
                WithinAbs (100.0 + 1.5 * opendj::residency::secondsAhead, 1e-9));

    // Slower than the record keeps the same stretch: it is a minimum.
    places.tempoRatio = 0.5;
    CHECK_THAT (opendj::residency::secondsToKeep (places)[0].getEnd(),
                WithinAbs (100.0 + opendj::residency::secondsAhead, 1e-9));

    places.tempoRatio = -2.0;
    CHECK_THAT (opendj::residency::secondsToKeep (places)[0].getEnd(),
                WithinAbs (100.0 + 2.0 * opendj::residency::secondsAhead, 1e-9));

    // Nonsense from a ratio is not a reason to lock the whole track.
    places.tempoRatio = std::numeric_limits<double>::infinity();
    CHECK_THAT (opendj::residency::secondsToKeep (places)[0].getEnd(),
                WithinAbs (100.0 + opendj::residency::secondsAhead, 1e-9));
}

TEST_CASE ("the stretches stay inside the track", "[residency]")
{
    const auto atStart = opendj::residency::secondsToKeep (placesAt (1.0, 60.0));
    REQUIRE (atStart.size() == 1);
    CHECK_THAT (atStart[0].getStart(), WithinAbs (0.0, 1e-12));

    const auto atEnd = opendj::residency::secondsToKeep (placesAt (55.0, 60.0));
    REQUIRE (atEnd.size() == 1);
    CHECK_THAT (atEnd[0].getEnd(), WithinAbs (60.0, 1e-12));

    CHECK (opendj::residency::secondsToKeep (placesAt (0.0, 0.0)).empty());
}

TEST_CASE ("every place a press can jump to is kept, unset ones are not", "[residency]")
{
    auto places = placesAt (10.0);
    places.cueSeconds = 200.0;
    places.hotCueSeconds = { 300.0, -1.0, 400.0, -1.0 };

    const auto kept = opendj::residency::secondsToKeep (places);

    REQUIRE (kept.size() == 4);
    CHECK_THAT (kept[1].getStart(), WithinAbs (199.5, 1e-9));
    CHECK_THAT (kept[1].getEnd(), WithinAbs (200.0 + opendj::residency::secondsAtAJump, 1e-9));
    CHECK_THAT (kept[2].getStart(), WithinAbs (299.5, 1e-9));
    CHECK_THAT (kept[3].getStart(), WithinAbs (399.5, 1e-9));
}

TEST_CASE ("places close together are kept as one stretch", "[residency]")
{
    auto places = placesAt (100.0);
    places.hotCueSeconds = { 110.0, 116.0 };    // inside, then just before the playhead's stretch ends

    const auto kept = opendj::residency::secondsToKeep (places);

    REQUIRE (kept.size() == 1);
    CHECK_THAT (kept[0].getEnd(), WithinAbs (116.0 + opendj::residency::secondsAtAJump, 1e-9));
}

TEST_CASE ("a short loop is kept whole, a long one only where it starts", "[residency]")
{
    auto places = placesAt (10.0);
    places.loopStartSeconds = 300.0;
    places.loopEndSeconds = 308.0;

    auto kept = opendj::residency::secondsToKeep (places);
    REQUIRE (kept.size() == 2);
    CHECK_THAT (kept[1].getStart(), WithinAbs (299.5, 1e-9));
    CHECK_THAT (kept[1].getEnd(), WithinAbs (308.5, 1e-9));

    places.loopEndSeconds = 300.0 + opendj::residency::longestLoopKeptWhole + 10.0;
    kept = opendj::residency::secondsToKeep (places);
    REQUIRE (kept.size() == 2);
    CHECK_THAT (kept[1].getEnd(), WithinAbs (300.0 + opendj::residency::secondsAtAJump, 1e-9));
}

TEST_CASE ("pages are joined where they touch and taken apart exactly", "[residency]")
{
    using opendj::residency::merged;
    using opendj::residency::subtract;

    CHECK (merged ({ { 30, 40 }, { 0, 10 }, { 10, 20 }, { 35, 50 }, { 60, 60 } })
           == std::vector<Span> { { 0, 20 }, { 30, 50 } });

    const std::vector<Span> from { { 0, 100 }, { 200, 300 } };

    CHECK (subtract (from, {}) == from);
    CHECK (subtract (from, from).empty());
    CHECK (subtract (from, { { 50, 250 } }) == std::vector<Span> { { 0, 50 }, { 250, 300 } });
    CHECK (subtract (from, { { 10, 20 }, { 30, 40 } })
           == std::vector<Span> { { 0, 10 }, { 20, 30 }, { 40, 100 }, { 200, 300 } });
    CHECK (subtract (from, { { 100, 200 } }) == from);
    CHECK (subtract ({ { 0, 100 } }, { { 90, 400 } }) == std::vector<Span> { { 0, 90 } });
}

TEST_CASE ("a stretch of floats lies on whole pages", "[residency]")
{
    const auto page = opendj::residency::pageSize();
    REQUIRE (page >= 4096);

    std::vector<float> floats (page);    // four pages' worth of floats
    const auto span = opendj::residency::pagesOf (floats.data() + 10, 100, page);

    CHECK (span.begin % page == 0);
    CHECK (span.end % page == 0);
    CHECK (span.begin <= reinterpret_cast<std::uintptr_t> (floats.data() + 10));
    CHECK (span.end >= reinterpret_cast<std::uintptr_t> (floats.data() + 110));
    CHECK (span.end - span.begin <= 2 * page);

    CHECK (opendj::residency::pagesOf (floats.data(), 0, page).end == 0);
}

TEST_CASE ("a buffer keeps only the stretches asked for, and lets the rest go", "[residency]")
{
    constexpr double rate = 44100.0;
    juce::AudioBuffer<float> audio (2, (int) (120 * rate));
    audio.clear();

    const auto bytesPerSecond = rate * sizeof (float) * 2;
    const auto page = (double) opendj::residency::pageSize();

    opendj::ResidentBuffer resident;
    const auto kept = resident.keep (audio, { { 10.0, 30.0 } }, rate);

    if (lockingIsAllowed (kept))
    {
        // Twenty seconds of both channels, give or take a page at each end.
        CHECK (std::abs ((double) resident.getLockedBytes() - 20.0 * bytesPerSecond) <= 4.0 * page);

        // Moving on keeps the same amount, not the sum of both.
        REQUIRE (resident.keep (audio, { { 25.0, 45.0 } }, rate));
        CHECK (std::abs ((double) resident.getLockedBytes() - 20.0 * bytesPerSecond) <= 4.0 * page);

        REQUIRE (resident.keep (audio, { { 0.0, 2.0 }, { 100.0, 102.0 } }, rate));
        CHECK (std::abs ((double) resident.getLockedBytes() - 4.0 * bytesPerSecond) <= 8.0 * page);
    }

    CHECK (resident.getLockedBytes() <= (size_t) (20.0 * bytesPerSecond + 8.0 * page));

    resident.keep (audio, {}, rate);
    CHECK (resident.getLockedBytes() == 0);

    resident.keep (audio, { { 10.0, 30.0 } }, rate);
    resident.release();
    CHECK (resident.getLockedBytes() == 0);
}

TEST_CASE ("a loaded deck locks the audio around its playhead and not the whole track", "[residency]")
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    // Two minutes: longer than everything a deck keeps around its playhead.
    constexpr double rate = 44100.0;
    juce::AudioBuffer<float> content (2, (int) (120 * rate));
    for (int i = 0; i < content.getNumSamples(); ++i)
    {
        content.setSample (0, i, 0.25f * (float) std::sin (i * 0.01));
        content.setSample (1, i, content.getSample (0, i));
    }

    juce::TemporaryFile file (".wav");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file.getFile());
        const auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate)
                                                                                          .withNumChannels (2)
                                                                                          .withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (content, 0, content.getNumSamples()));
    }

    opendj::Deck deck (0, formats);
    deck.prepare (48000.0, 512);

    CHECK (deck.keepAudioResident() == 0);      // nothing loaded, nothing kept

    REQUIRE (deck.loadFile (file.getFile()));

    const auto bytes = deck.keepAudioResident();
    const auto wholeTrack = (size_t) content.getNumSamples() * 2 * sizeof (float);

    if (lockingIsAllowed (bytes > 0))
    {
        const auto stretch = (opendj::residency::secondsBehind + opendj::residency::secondsAhead) * rate * 2 * sizeof (float);

        // At the start there is nothing behind the playhead to keep.
        CHECK ((double) bytes <= stretch + 4.0 * (double) opendj::residency::pageSize());
        CHECK (bytes < wholeTrack / 2);

        // Asking again changes nothing while the deck stands still.
        CHECK (deck.keepAudioResident() == bytes);
    }

    CHECK (bytes < wholeTrack);
}

TEST_CASE ("the residency thread runs until it is stopped, and can start again", "[residency]")
{
    std::atomic<int> runs { 0 };
    opendj::PeriodicThread thread ("Residency test", 5, [&runs] { ++runs; });

    CHECK (! thread.isRunning());
    thread.start();
    thread.start();     // a second start is harmless
    CHECK (thread.isRunning());

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (5);
    while (runs.load() < 3 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));

    CHECK (runs.load() >= 3);

    thread.stop();
    CHECK (! thread.isRunning());
    const auto stoppedAt = runs.load();
    std::this_thread::sleep_for (std::chrono::milliseconds (30));
    CHECK (runs.load() == stoppedAt);

    thread.start();
    CHECK (thread.isRunning());
    thread.stop();
    thread.stop();      // and so is a second stop
}
