/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace opendj
{

/** Keeping the audio a deck is about to play in memory.

    A deck holds its whole track decoded, a quarter of a gigabyte for twelve
    minutes, and its stems four times that. When memory runs short, as it does
    on an 8 GB Mac while a stem separation runs, the system compresses or swaps
    whatever has not been touched lately, which is most of every track, and
    the audio thread then waits tens of milliseconds for the next page it
    reads (#59). Locking every track in would cost gigabytes. So only what the
    audio thread can reach soon is locked: a stretch around each playhead,
    longer the faster it plays, and the first seconds after every place a
    press can send it to. The stretches move along as the deck plays.

    Locking and unlocking map pages in and out and are never done on the audio
    thread. Where the system will not lock as much as is asked for, as Linux
    allows only a few megabytes by default, what could not be locked is left
    as it was and the audio plays the same, unprotected. */
namespace residency
{
    /** Where a deck is and where a press can send it, in seconds. */
    struct DeckPlaces
    {
        double positionSeconds = 0.0;
        double lengthSeconds = 0.0;
        double tempoRatio = 1.0;                  ///< 1 is the record's own speed
        double cueSeconds = -1.0;                 ///< negative: none
        std::vector<double> hotCueSeconds;        ///< negative ones are unset
        double loopStartSeconds = -1.0;           ///< negative: no loop
        double loopEndSeconds = -1.0;
    };

    constexpr double secondsBehind = 4.0;   ///< for scratching back and short loops
    constexpr double secondsAhead = 16.0;   ///< at the record's own speed
    constexpr double secondsAtAJump = 4.0;  ///< after a cue, a hot cue or a loop's start
    constexpr double longestLoopKeptWhole = 32.0;

    /** The stretches to keep, sorted, merged where they touch and inside the
        track. */
    std::vector<juce::Range<double>> secondsToKeep (const DeckPlaces& places);

    /** A run of whole pages, as addresses: [begin, end). */
    struct Span
    {
        std::uintptr_t begin = 0;
        std::uintptr_t end = 0;

        bool operator== (const Span& other) const noexcept { return begin == other.begin && end == other.end; }
    };

    /** Sorted, with overlapping and touching spans joined. */
    std::vector<Span> merged (std::vector<Span> spans);

    /** What of `from` is not in `taking`. Both sorted and merged. */
    std::vector<Span> subtract (const std::vector<Span>& from, const std::vector<Span>& taking);

    /** The pages `count` floats from `start` lie on. */
    Span pagesOf (const float* start, size_t count, size_t pageSize) noexcept;

    size_t pageSize() noexcept;
}

/** Keeps chosen stretches of one buffer's channels locked in memory, and lets
    go of the rest. Each page is locked once at most, so what is let go of is
    let go of for good: macOS counts locks, and a page locked twice would need
    unlocking twice. The buffer must outlive this, or have release() called
    first. Not on the audio thread. */
class ResidentBuffer
{
public:
    ResidentBuffer() = default;
    ~ResidentBuffer();

    ResidentBuffer (const ResidentBuffer&) = delete;
    ResidentBuffer& operator= (const ResidentBuffer&) = delete;

    /** Locks these stretches of every channel of `buffer`, and unlocks what
        was locked before and is not among them. Returns false when the system
        would not lock all of it. */
    bool keep (const juce::AudioBuffer<float>& buffer,
               const std::vector<juce::Range<double>>& seconds,
               double sampleRate);

    /** Unlocks everything. */
    void release() noexcept;

    size_t getLockedBytes() const noexcept;

private:
    std::vector<residency::Span> locked;
};

/** Runs a piece of work every so often on a thread of its own, for the
    locking above: under memory pressure a lock can wait while pages are
    brought back, and neither the audio thread nor the message thread should.
    start() and stop() can each be called more than once. */
class PeriodicThread
{
public:
    PeriodicThread (const char* name, int intervalMs, std::function<void()> work);
    ~PeriodicThread();

    void start();

    /** Waits for the work to finish if it is running. */
    void stop();

    bool isRunning() const;

private:
    const char* const name;
    const int intervalMs;
    const std::function<void()> work;

    mutable std::mutex mutex;
    std::condition_variable wake;
    bool stopping = false;
    std::thread thread;
};

} // namespace opendj
