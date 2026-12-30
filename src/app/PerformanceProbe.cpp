/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "app/PerformanceProbe.h"
#include "ui/PaintStats.h"
#include "ui/WindowLayer.h"

#include <juce_gui_basics/juce_gui_basics.h>

#if JUCE_MAC || JUCE_LINUX || JUCE_BSD
 #include <sys/resource.h>
#endif

#if JUCE_MAC
 #include <mach/mach.h>
#endif

namespace opendj
{

namespace
{
    double nowSeconds() noexcept
    {
        return juce::Time::getMillisecondCounterHiRes() / 1000.0;
    }

    /** User and system CPU time the whole process has used, or -1. */
    double processCpuSeconds() noexcept
    {
       #if JUCE_MAC || JUCE_LINUX || JUCE_BSD
        rusage usage {};

        if (getrusage (RUSAGE_SELF, &usage) == 0)
            return (double) usage.ru_utime.tv_sec + usage.ru_utime.tv_usec / 1.0e6
                 + (double) usage.ru_stime.tv_sec + usage.ru_stime.tv_usec / 1.0e6;
       #endif

        return -1.0;
    }

    /** What the system counts against the process, as Activity Monitor's
        Memory column does, in megabytes, or -1 where that is not known. */
    double footprintMegabytes() noexcept
    {
       #if JUCE_MAC
        task_vm_info_data_t info {};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;

        if (task_info (mach_task_self(), TASK_VM_INFO, (task_info_t) &info, &count) == KERN_SUCCESS)
            return (double) info.phys_footprint / (1024.0 * 1024.0);
       #endif

        return -1.0;
    }

    juce::var describe (const DurationHistogram::Summary& s, double scale = 1.0)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("count", (juce::int64) s.count);
        object->setProperty ("p50", s.p50 * scale);
        object->setProperty ("p95", s.p95 * scale);
        object->setProperty ("p99", s.p99 * scale);
        object->setProperty ("p999", s.p999 * scale);
        object->setProperty ("max", s.max * scale);
        return object;
    }

    juce::String environment (const char* name)
    {
        return juce::SystemStats::getEnvironmentVariable (name, {});
    }
}

PerformanceProbe::PerformanceProbe (AudioEngine& engineToUse, juce::Component& windowContent,
                                    std::function<void (int, const juce::File&)> loadTrack,
                                    std::function<void()> openVisuals)
    : engine (engineToUse), content (windowContent), load (std::move (loadTrack)),
      showVisuals (std::move (openVisuals))
{
    const auto path = environment ("OPENDJ_PERF_LOG");

    if (path.isEmpty() || ! juce::File::isAbsolutePath (path))
        return;

    logFile = juce::File (path);

    if (const auto folder = environment ("OPENDJ_BENCH_TRACKS"); juce::File::isAbsolutePath (folder))
    {
        benchFolder = juce::File (folder);
        benchBuffer = environment ("OPENDJ_BENCH_BUFFER").getIntValue();
        benchRate = juce::jmax (8000.0, environment ("OPENDJ_BENCH_RATE").getDoubleValue());

        if (environment ("OPENDJ_BENCH_RATE").isEmpty())
            benchRate = 48000.0;

        if (const auto seconds = environment ("OPENDJ_BENCH_SECONDS").getDoubleValue(); seconds > 0.0)
            benchSeconds = seconds;

        if (const auto seconds = environment ("OPENDJ_BENCH_WARMUP").getDoubleValue(); seconds > 0.0)
            warmUpSeconds = seconds;

        stemsWanted = juce::jlimit (0, (int) AudioEngine::numDecks, environment ("OPENDJ_BENCH_STEMS").getIntValue());
        visualsWanted = environment ("OPENDJ_BENCH_VISUALS").getIntValue() > 0 && showVisuals != nullptr;
    }

    startedAt = nowSeconds();
    startTimer (500);
}

PerformanceProbe::~PerformanceProbe()
{
    stopTimer();
}

void PerformanceProbe::startBenchmark()
{
    auto& devices = engine.getDeviceManager();
    auto setup = devices.getAudioDeviceSetup();
    setup.sampleRate = benchRate;

    if (benchBuffer > 0)
        setup.bufferSize = benchBuffer;

    const auto error = devices.setAudioDeviceSetup (setup, true);

    if (error.isNotEmpty())
        writeLine ("device error: " + error);

    auto& mixer = engine.getMixer();

    // Silent, unless the visuals are being measured: they listen to what the
    // room hears, after the master level, and with it at zero they hear
    // nothing and only drift on their own timers. So with them the music is
    // played out loud.
    if (! visualsWanted)
        mixer.setMasterGain (0.0f);

    mixer.setCueGain (0.0f);
    mixer.setCrossfaderPosition (0.0f);

    auto files = benchFolder.findChildFiles (juce::File::findFiles, false, "*.wav;*.flac;*.mp3;*.aif;*.aiff;*.ogg");
    files.sort();

    for (int deck = 0; deck < AudioEngine::numDecks && deck < files.size(); ++deck)
        load (deck, files[deck]);
}

void PerformanceProbe::timerCallback()
{
    const auto now = nowSeconds();
    const auto elapsed = now - startedAt;
    const auto benchmarking = benchFolder != juce::File();

    if (step == 0)
    {
        ++step;
        writeLine ("start");

        if (benchmarking)
            startBenchmark();

        return;
    }

    // The decks play once their tracks have had a few seconds to load, and the
    // faders go up: the mixer does the same work whatever the master level.
    if (benchmarking && step == 1 && elapsed > 6.0)
    {
        ++step;

        for (int deck = 0; deck < AudioEngine::numDecks; ++deck)
        {
            engine.getMixer().setChannelFader (deck, 1.0f);

            if (engine.getDeck (deck).isLoaded())
                engine.getDeck (deck).play();
        }

        // With music playing, so the visuals have something to answer, and
        // well before measuring starts, so their shaders are compiled by then.
        if (visualsWanted && ! engine.getVisualizer().isRunning())
            showVisuals();
    }

    // A run longer than its tracks starts a finished deck again, as a DJ would
    // load the next one, rather than needing hour-long files: four of those,
    // decoded, would fill the memory of a smaller Mac on their own.
    if (benchmarking && step >= 2)
    {
        for (int index = 0; index < AudioEngine::numDecks; ++index)
        {
            auto& deck = engine.getDeck (index);

            if (deck.isLoaded() && ! deck.isPlaying()
                && deck.getPositionSeconds() >= deck.getLengthSeconds() - 0.5)
            {
                deck.seekToSeconds (0.0);
                deck.play();
                ++restarts;
            }
        }
    }

    if (measuringSince < 0.0 && elapsed > warmUpSeconds)
    {
        measuringSince = now;
        lastLineAt = now;
        lastCpuSeconds = processCpuSeconds();
        lastCpuAt = now;
        engine.getCallbackStats().enabled.store (true, std::memory_order_relaxed);
        paintstats::enabled = true;
        lastVisualFrames = engine.getVisualizer().getFramesRendered();
        lastVisualFramesAt = now;
        writeLine ("measuring");

        if (stemsWanted > 0)
            separateNext();

        return;
    }

    if (measuringSince < 0.0)
        return;

    const auto finished = benchmarking && now - measuringSince >= benchSeconds;

    if (finished || now - lastLineAt >= 10.0)
    {
        lastLineAt = now;
        writeLine (finished ? "final" : "running");
    }

    if (finished)
    {
        stopTimer();
        juce::JUCEApplicationBase::quit();
    }
}

void PerformanceProbe::separateNext()
{
    if ((int) separations.size() >= stemsWanted)
        return;

    separations.push_back ({ (int) separations.size() });
    separationStartedAt = nowSeconds();

    // Told on the message thread, which is where this is destroyed, so the
    // weak reference is all the lifetime care it needs.
    engine.separateDeckAsync (separations.back().deck,
                              [probe = juce::WeakReference<PerformanceProbe> (this)] (bool succeeded)
    {
        if (probe == nullptr)
            return;

        auto& last = probe->separations.back();
        last.seconds = nowSeconds() - probe->separationStartedAt;
        last.finished = true;
        last.succeeded = succeeded;
        probe->writeLine ("stems " + juce::String (last.deck));
        probe->separateNext();
    }, true);
}

void PerformanceProbe::writeLine (const juce::String& phase)
{
    auto* line = new juce::DynamicObject();
    const auto now = nowSeconds();

    line->setProperty ("phase", phase);
    line->setProperty ("seconds", now - startedAt);
    line->setProperty ("measuredSeconds", measuringSince >= 0.0 ? now - measuringSince : 0.0);

    auto& devices = engine.getDeviceManager();

    if (auto* device = devices.getCurrentAudioDevice())
    {
        line->setProperty ("deviceType", device->getTypeName());
        line->setProperty ("device", device->getName());
        line->setProperty ("sampleRate", device->getCurrentSampleRate());
        line->setProperty ("bufferSize", device->getCurrentBufferSizeSamples());
        line->setProperty ("outputLatencySamples", device->getOutputLatencyInSamples());
    }

    // JUCE gives -1 where the backend does not count xruns, and that is
    // written as it is: unavailable, not zero.
    line->setProperty ("deviceXruns", devices.getXRunCount());

    auto playing = 0;

    for (int deck = 0; deck < AudioEngine::numDecks; ++deck)
        playing += engine.getDeck (deck).isPlaying() ? 1 : 0;

    line->setProperty ("decksPlaying", playing);
    line->setProperty ("trackRestarts", restarts);

    auto& stats = engine.getCallbackStats();
    auto* audio = new juce::DynamicObject();
    audio->setProperty ("callbacks", (juce::int64) stats.callbacks.load (std::memory_order_relaxed));
    audio->setProperty ("durationMs", describe (stats.duration.summarise(), 0.001));
    audio->setProperty ("intervalMs", describe (stats.interval.summarise(), 0.001));
    audio->setProperty ("budgetOverruns", (juce::int64) stats.overruns.load (std::memory_order_relaxed));
    audio->setProperty ("lateStarts", (juce::int64) stats.lateStarts.load (std::memory_order_relaxed));
    audio->setProperty ("blocksOfUnexpectedLength", (juce::int64) stats.blocksOfUnexpectedLength.load (std::memory_order_relaxed));
    audio->setProperty ("lastBlockLength", stats.lastBlockLength.load (std::memory_order_relaxed));
    audio->setProperty ("histogramBinMs", DurationHistogram::binWidthMicros / 1000.0);
    line->setProperty ("audio", audio);

    auto* paint = new juce::DynamicObject();

    for (const auto& entry : paintstats::entries())
    {
        if (entry.name == nullptr)
            break;

        auto* kind = new juce::DynamicObject();
        kind->setProperty ("tookMs", describe (entry.took.summarise(), 0.001));
        kind->setProperty ("gapOfFirstMs", describe (entry.gap.summarise(), 0.001));
        paint->setProperty (entry.name, kind);
    }

    line->setProperty ("paint", paint);

    const auto cpu = processCpuSeconds();

    if (cpu >= 0.0 && lastCpuSeconds >= 0.0 && now > lastCpuAt)
        line->setProperty ("cpuPercentOfOneCoreSinceLastLine", 100.0 * (cpu - lastCpuSeconds) / (now - lastCpuAt));

    lastCpuSeconds = cpu;
    lastCpuAt = now;

    line->setProperty ("footprintMB", footprintMegabytes());
    line->setProperty ("residentAudioMB", (double) engine.getResidentAudioBytes() / (1024.0 * 1024.0));

    line->setProperty ("windowLayer", windowlayer::describe (content));

    if (visualsWanted)
    {
        // Frames drawn since the last line, against the rate asked for, and
        // the audio the visuals could not take: both say whether they keep up.
        auto& visualizer = engine.getVisualizer();
        const auto frames = visualizer.getFramesRendered();

        auto* visuals = new juce::DynamicObject();
        visuals->setProperty ("running", visualizer.isRunning());
        visuals->setProperty ("width", visualizer.getFrameWidth());
        visuals->setProperty ("height", visualizer.getFrameHeight());
        visuals->setProperty ("framesRendered", frames);

        if (now > lastVisualFramesAt && measuringSince >= 0.0)
            visuals->setProperty ("framesPerSecondSinceLastLine", (double) (frames - lastVisualFrames) / (now - lastVisualFramesAt));

        visuals->setProperty ("droppedSamples", visualizer.getDroppedSamples());
        visuals->setProperty ("inputPeakDb", juce::Decibels::gainToDecibels (visualizer.takeInputPeak(), -120.0f));
        visuals->setProperty ("status", visualizer.getStatusMessage());
        line->setProperty ("visuals", visuals);

        lastVisualFrames = frames;
        lastVisualFramesAt = now;
    }

    if (stemsWanted > 0)
    {
        juce::Array<juce::var> list;

        for (const auto& separation : separations)
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("deck", separation.deck);
            item->setProperty ("finished", separation.finished);
            item->setProperty ("succeeded", separation.succeeded);
            item->setProperty ("seconds", separation.finished ? separation.seconds : nowSeconds() - separationStartedAt);
            list.add (item);
        }

        line->setProperty ("stems", list);
        line->setProperty ("stemStatus", engine.getStemSeparator().getStatusDescription());
    }

    juce::FileOutputStream out (logFile);

    if (out.openedOk())
    {
        out.setPosition (out.getFile().getSize());
        out.writeText (juce::JSON::toString (juce::var (line), true) + "\n", false, false, "\n");
    }
}

} // namespace opendj
