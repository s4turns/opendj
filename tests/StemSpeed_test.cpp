/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "analysis/StemModel.h"
#include "analysis/Stems.h"
#include "analysis/TrackDecoder.h"

#include <cmath>
#include <iostream>

#if JUCE_MAC
 #include <mach/mach.h>
#endif

namespace
{
    /** The most memory this process has had at once, in megabytes, where the
        system keeps count: what the separation costs on top of the track. */
    double peakFootprintMegabytes()
    {
       #if JUCE_MAC
        task_vm_info_data_t info {};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;

        if (task_info (mach_task_self(), TASK_VM_INFO, (task_info_t) &info, &count) == KERN_SUCCESS)
            return (double) info.ledger_phys_footprint_peak / (1024.0 * 1024.0);
       #endif

        return -1.0;
    }

    /** A track to separate: OPENDJ_HW_TRACK if it names one at 44.1 kHz,
        otherwise OPENDJ_HW_SECONDS (six minutes unless set) of tones and
        noise. The speed of the model does not depend on what is in it. */
    juce::AudioBuffer<float> trackToSeparate()
    {
        if (const auto named = juce::SystemStats::getEnvironmentVariable ("OPENDJ_HW_TRACK", {}); named.isNotEmpty())
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();

            if (auto decoded = opendj::TrackDecoder::decode (formats, juce::File (named)))
            {
                if (std::abs (decoded->sampleRate - 44100.0) < 1.0)
                    return std::move (decoded->audio);

                WARN ("OPENDJ_HW_TRACK is at " << decoded->sampleRate << " Hz, not 44100: using tones instead");
            }
            else
            {
                WARN ("OPENDJ_HW_TRACK could not be read: using tones instead");
            }
        }

        const auto seconds = juce::jmax (10, juce::SystemStats::getEnvironmentVariable ("OPENDJ_HW_SECONDS", "360").getIntValue());
        const auto numSamples = seconds * 44100;
        juce::AudioBuffer<float> mix (2, numSamples);
        juce::Random random (11);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto t = i / 44100.0;
            const auto kick = std::fmod (t, 0.5) < 0.08 ? 0.5 * std::sin (juce::MathConstants<double>::twoPi * 60.0 * t) : 0.0;
            const auto lead = 0.2 * std::sin (juce::MathConstants<double>::twoPi * (440.0 + 40.0 * std::sin (t)) * t);
            const auto noise = 0.05 * (random.nextDouble() * 2.0 - 1.0);

            mix.setSample (0, i, (float) (kick + lead + noise));
            mix.setSample (1, i, (float) (kick + 0.8 * lead + noise));
        }

        return mix;
    }
}

/** How fast this machine separates, and where the time goes. Hidden, since it
    needs the model and takes a minute or more:

        opendj-tests "[.hardware-stems]"

    OPENDJ_HW_TRACK names a track, OPENDJ_HW_SECONDS the length of the tones
    used otherwise. Prints the engine, the time to load it, and the time spent
    preparing, in the model and finishing, against the track's own length. */
TEST_CASE ("how fast this machine separates stems", "[.hardware-stems]")
{
    const auto mix = trackToSeparate();
    const auto trackSeconds = mix.getNumSamples() / 44100.0;

    opendj::StemModel model;
    const auto loadAt = juce::Time::getMillisecondCounterHiRes();
    const auto error = model.load();
    const auto loadSeconds = (juce::Time::getMillisecondCounterHiRes() - loadAt) / 1000.0;

    if (error.isNotEmpty())
    {
        WARN ("Skipping: " << error);
        return;
    }

    const auto beforeMegabytes = peakFootprintMegabytes();

    opendj::SeparatedTrack stems;
    REQUIRE (model.separate (mix, stems));
    REQUIRE (stems.getNumSamples() == mix.getNumSamples());

    const auto timings = model.getLastTimings();
    const auto afterMegabytes = peakFootprintMegabytes();

    std::cout << "Separated " << juce::String (trackSeconds, 1) << " s on " << model.getDeviceName()
              << "\n  load      " << juce::String (loadSeconds, 2) << " s"
              << "\n  prepare   " << juce::String (timings.prepare, 2) << " s"
              << "\n  model     " << juce::String (timings.infer, 2) << " s ("
              << juce::String (timings.infer * 1000.0 / juce::jmax (1, timings.segments), 0) << " ms a segment, "
              << timings.segments << " segments)"
              << "\n  finish    " << juce::String (timings.finish, 2) << " s"
              << "\n  total     " << juce::String (timings.total, 2) << " s, "
              << juce::String (trackSeconds / juce::jmax (0.001, timings.total), 1) << " times as fast as playing it"
              << "\n  peak      " << juce::String (beforeMegabytes, 0) << " MB before separating, "
              << juce::String (afterMegabytes, 0) << " MB after" << std::endl;

    CHECK (timings.segments > 0);
    CHECK (timings.prepare + timings.infer + timings.finish <= timings.total + 0.01);
}
