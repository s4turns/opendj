/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/AudioEngine.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace opendj
{

/** Measures a running OpenDJ, for issue #48. Does nothing at all unless the
    environment asks it to.

    OPENDJ_PERF_LOG=<file> switches on the audio callback and paint timing
    after a warm-up and appends one JSON line to the file every ten seconds:
    callback percentiles, budget overruns and late starts, the device's own
    xrun count, what each kind of painting costs and how often the first
    scrolling waveform reached the screen, and the process's CPU time and
    memory.

    With OPENDJ_BENCH_TRACKS=<folder> as well it runs a benchmark: it asks the
    device for OPENDJ_BENCH_RATE (48000) at OPENDJ_BENCH_BUFFER samples, loads
    the first four audio files in the folder onto decks A to D, plays them all
    with the master and headphone levels at zero, so nothing is heard but every
    stage still runs, and quits after OPENDJ_BENCH_SECONDS (300) of measuring.
    Measuring starts after OPENDJ_BENCH_WARMUP seconds (15), long enough for
    the tracks to be analysed. OPENDJ_BENCH_STEMS=<n> then separates the first
    n decks one after another, as a person pressing Stems would, and logs how
    long each took; point XDG_CACHE_HOME somewhere empty for a cold start.
    OPENDJ_BENCH_VISUALS=1 opens the visuals once the decks play, as the
    Visuals button would, and logs how fast they are drawn (#60). The master
    level is then left where it is, since the visuals hear only what the room
    does: the music is heard. The device's actual rate and buffer are logged,
    since a device can refuse either. A deck that reaches the end of its track
    is started again from the top, so runs may be longer than the tracks.

    Every reading happens here on the message thread. The audio thread only
    writes its histogram. */
class PerformanceProbe final : private juce::Timer
{
public:
    /** windowContent is any component in the window to describe; loadTrack
        puts a file on a deck the way the window does, and openVisuals opens
        the visuals the way its button does. */
    PerformanceProbe (AudioEngine& engineToUse, juce::Component& windowContent,
                      std::function<void (int deck, const juce::File&)> loadTrack,
                      std::function<void()> openVisuals = {});
    ~PerformanceProbe() override;

    bool isActive() const noexcept { return logFile != juce::File(); }

    /** A benchmark changes the device's rate and buffer to its own, which are
        not the user's choice and should not be saved as if they were. */
    bool isBenchmark() const noexcept { return benchFolder != juce::File(); }

private:
    void timerCallback() override;
    void startBenchmark();
    void writeLine (const juce::String& phase);
    void separateNext();

    AudioEngine& engine;
    juce::Component& content;
    std::function<void (int, const juce::File&)> load;
    std::function<void()> showVisuals;

    juce::File logFile;
    juce::File benchFolder;
    int benchBuffer = 0;
    double benchRate = 48000.0;
    double benchSeconds = 300.0;

    double startedAt = 0.0;
    double measuringSince = -1.0;
    double lastLineAt = 0.0;
    double lastCpuSeconds = -1.0, lastCpuAt = 0.0;
    int step = 0;

    struct Separation
    {
        int deck = 0;
        double seconds = -1.0;
        bool finished = false, succeeded = false;
    };

    int stemsWanted = 0;
    double separationStartedAt = 0.0;
    std::vector<Separation> separations;

    double warmUpSeconds = 15.0;

    // How many times a deck reached the end of its track and was started again.
    int restarts = 0;

    bool visualsWanted = false;
    juce::int64 lastVisualFrames = 0;
    double lastVisualFramesAt = 0.0;

    JUCE_DECLARE_WEAK_REFERENCEABLE (PerformanceProbe)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PerformanceProbe)
};

} // namespace opendj
