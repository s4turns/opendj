/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/AudioEngine.h"
#include "TimecodeSignal.h"

#include <array>
#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;
using opendj::AudioEngine;
using opendj::Mixer;
using opendj::test::TimecodeSignal;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    /** A track to put on a deck: a quiet steady tone, eight seconds long. */
    struct Track
    {
        Track()
        {
            const auto numSamples = (int) (8.0 * sampleRate);
            juce::AudioBuffer<float> audio (2, numSamples);

            for (int i = 0; i < numSamples; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    audio.setSample (ch, i, 0.2f * (float) std::sin (0.05 * i));

            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream (file.getFile().createOutputStream());
            REQUIRE (stream != nullptr);
            const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sampleRate)
                                                                  .withNumChannels (2)
                                                                  .withBitsPerSample (24);
            auto writer = wav.createWriterFor (stream, options);
            REQUIRE (writer != nullptr);
            REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, numSamples));
        }

        juce::TemporaryFile file { ".wav" };
    };

    /** An engine with four inputs, each pair of which can be given a record, a
        steady level, or nothing. */
    struct Rig
    {
        Rig()
        {
            engine.prepareToPlay (sampleRate, blockSize);
            engine.getMixer().setMasterGain (1.0f);

            for (int c = 0; c < Mixer::numChannels; ++c)
            {
                engine.getMixer().setChannelFader (c, 1.0f);
                engine.getMixer().setChannelCrossfaderAssign (c, Mixer::CrossfaderAssign::thru);
            }

            for (auto& channel : outputStorage)
                channel.assign ((size_t) blockSize, 0.0f);

            for (auto& channel : inputStorage)
                channel.assign ((size_t) blockSize, 0.0f);

            for (size_t i = 0; i < outputStorage.size(); ++i)
                outputs[i] = outputStorage[i].data();

            for (size_t i = 0; i < inputStorage.size(); ++i)
                inputs[i] = inputStorage[i].data();
        }

        void load (int deck, const Track& track)
        {
            REQUIRE (engine.getDeck (deck).loadFile (track.file.getFile()));
        }

        /** Renders the record into the given pair for as long as it lasts, and
            answers the loudest sample on the first output in the last block. */
        float play (const TimecodeSignal& record, int pair, int numInputs = 4)
        {
            auto peak = 0.0f;

            for (int start = 0; start + blockSize <= record.getNumSamples(); start += blockSize)
            {
                for (int i = 0; i < blockSize; ++i)
                {
                    inputs[(size_t) (2 * pair)][i] = record.left[(size_t) (start + i)];
                    inputs[(size_t) (2 * pair + 1)][i] = record.right[(size_t) (start + i)];
                }

                engine.renderNextBlock (outputs.data(), (int) outputs.size(), blockSize, inputs.data(), numInputs);
                peak = 0.0f;

                for (const auto sample : outputStorage[0])
                    peak = juce::jmax (peak, std::abs (sample));
            }

            return peak;
        }

        juce::ScopedJuceInitialiser_GUI juce;
        AudioEngine engine;
        std::array<std::vector<float>, 4> outputStorage, inputStorage;
        std::array<float*, 4> outputs {};
        std::array<float*, 4> inputs {};
    };

    TimecodeSignal recordPlaying (double seconds, double speed = 1.0)
    {
        TimecodeSignal record ({});
        record.play (seconds, speed);
        return record;
    }
}

TEST_CASE ("a turntable drives the deck whose pair it is on, and no other", "[engine][timecode]")
{
    Rig rig;
    Track track;
    rig.load (0, track);
    rig.load (1, track);

    rig.engine.getTimecode (0).setInputPair (0);
    rig.engine.getTimecode (1).setInputPair (1);
    rig.engine.getDeck (0).setRecordControlled (true);
    rig.engine.getDeck (1).setRecordControlled (true);

    rig.play (recordPlaying (2.0), 1);

    CHECK (rig.engine.getDeck (1).isPlaying());
    CHECK (rig.engine.getTimecode (1).isPresent());
    CHECK_THAT (rig.engine.getTimecode (1).getSpeed(), WithinAbs (1.0, 0.002));

    // From the needle drop, less the moment it takes to trust the signal.
    CHECK_THAT (rig.engine.getDeck (1).getPositionSeconds(), WithinAbs (2.0 - 0.04, 0.03));

    CHECK_FALSE (rig.engine.getDeck (0).isPlaying());
    CHECK (rig.engine.getDeck (0).getPositionSeconds() == 0.0);
    CHECK_FALSE (rig.engine.getTimecode (0).isPresent());
}

TEST_CASE ("a turntable on a pair the device does not have is no record", "[engine][timecode]")
{
    Rig rig;
    Track track;
    rig.load (0, track);

    rig.engine.getTimecode (0).setInputPair (3);
    rig.engine.getDeck (0).setRecordControlled (true);

    CHECK (rig.play (recordPlaying (0.5), 0, 2) == 0.0f);
    CHECK_FALSE (rig.engine.getDeck (0).isPlaying());
    CHECK (rig.engine.getTimecode (0).getSignal() == opendj::TimecodeTracker::Signal::none);
}

TEST_CASE ("the mic does not hear a pair a turntable is driving a deck through", "[engine][timecode][mic]")
{
    Rig rig;
    rig.engine.getMic().setEnabled (true);
    rig.engine.getMic().setInputPair (0);

    // Before the deck is on the record, the tone goes straight through.
    REQUIRE (rig.play (recordPlaying (0.5), 0) > 0.1f);

    rig.engine.getDeck (0).setRecordControlled (true);
    CHECK (rig.play (recordPlaying (0.5), 0) == 0.0f);
}

TEST_CASE ("the mic on the pair after a turntable's is still heard", "[engine][timecode][mic]")
{
    Rig rig;
    rig.engine.getDeck (0).setRecordControlled (true);
    rig.engine.getTimecode (0).setInputPair (0);
    rig.engine.getMic().setEnabled (true);
    rig.engine.getMic().setInputPair (1);

    for (auto& sample : rig.inputStorage[2])
        sample = 0.25f;

    for (auto& sample : rig.inputStorage[3])
        sample = 0.25f;

    CHECK (rig.play (recordPlaying (0.5), 0) > 0.1f);
}

TEST_CASE ("a turntable on inputs that share memory with the outputs is still read", "[engine][timecode]")
{
    Rig rig;
    Track track;
    rig.load (0, track);
    rig.engine.getDeck (0).setRecordControlled (true);

    // The device hands over the same memory for input and output: the engine
    // must read the record before it clears the outputs.
    const auto record = recordPlaying (1.5);
    std::array<const float*, 2> shared { rig.outputStorage[0].data(), rig.outputStorage[1].data() };

    for (int start = 0; start + blockSize <= record.getNumSamples(); start += blockSize)
    {
        std::copy_n (record.left.begin() + start, blockSize, rig.outputStorage[0].begin());
        std::copy_n (record.right.begin() + start, blockSize, rig.outputStorage[1].begin());
        rig.engine.renderNextBlock (rig.outputs.data(), (int) rig.outputs.size(), blockSize, shared.data(), 2);
    }

    CHECK (rig.engine.getDeck (0).isPlaying());
    CHECK_THAT (rig.engine.getDeck (0).getPositionSeconds(), WithinAbs (1.5 - 0.04, 0.03));
}

TEST_CASE ("a turntable is calibrated through the engine, without the deck on it", "[engine][timecode][calibration]")
{
    Rig rig;
    auto& turntable = rig.engine.getTimecode (2);
    turntable.setInputPair (1);
    turntable.setRecord (2000.0, opendj::TimecodeDirection::clockwise, 0.01f);

    TimecodeSignal::Options options;
    options.swapped = true;
    TimecodeSignal record (options);
    record.play (3.0);

    turntable.startCalibration();
    rig.play (record, 1);

    const auto calibration = turntable.getCalibration();
    REQUIRE (calibration.result.outcome == opendj::TimecodeCalibration::Outcome::found);
    CHECK (calibration.progress == 1.0f);
    CHECK_FALSE (rig.engine.getDeck (2).isPlaying());

    REQUIRE (turntable.applyCalibration());
    CHECK_THAT (turntable.getCarrierAt33(), WithinAbs (1000.0, 1.0e-9));
    CHECK (turntable.getDirection() == opendj::TimecodeDirection::anticlockwise);
    // Thirty decibels under the record, which here is about half way out.
    CHECK_THAT (turntable.getGateLevel(), WithinAbs (0.5 * 0.03, 0.004));
}

TEST_CASE ("a calibration on a pair that is not there says so", "[engine][timecode][calibration]")
{
    Rig rig;
    auto& turntable = rig.engine.getTimecode (0);
    turntable.setInputPair (2);
    turntable.startCalibration();
    rig.play (recordPlaying (0.2), 0);

    CHECK (turntable.getCalibration().result.outcome == opendj::TimecodeCalibration::Outcome::silence);
    CHECK_FALSE (turntable.applyCalibration());
}

TEST_CASE ("the meter reads only while somebody watches it or a deck needs it", "[engine][timecode]")
{
    Rig rig;
    auto& turntable = rig.engine.getTimecode (0);

    rig.play (recordPlaying (0.5), 0);
    CHECK (turntable.getLevel() == 0.0f);

    turntable.setWatched (true);
    rig.play (recordPlaying (0.5), 0);
    CHECK (turntable.getLevel() > 0.1f);
    CHECK (turntable.getSignal() == opendj::TimecodeTracker::Signal::good);

    std::array<opendj::TimecodeTracker::ScopePoint, opendj::TimecodeInput::numScopePoints> scope {};
    turntable.getScope (scope);
    auto furthest = 0.0f;

    for (const auto& point : scope)
        furthest = juce::jmax (furthest, std::hypot (point.left, point.right));

    CHECK (furthest > 0.1f);

    turntable.setWatched (false);
    rig.play (recordPlaying (0.1), 0);
    CHECK (turntable.getLevel() == 0.0f);
}

TEST_CASE ("a 45 setting plays the track at its own speed", "[engine][timecode]")
{
    Rig rig;
    Track track;
    rig.load (0, track);
    rig.engine.getTimecode (0).setRpm (opendj::TimecodeRpm::fortyFive);
    rig.engine.getDeck (0).setRecordControlled (true);

    TimecodeSignal::Options options;
    options.carrierHz = 1350.0;
    TimecodeSignal record (options);
    record.play (1.5);
    rig.play (record, 0);

    CHECK_THAT (rig.engine.getTimecode (0).getSpeed(), WithinAbs (1.0, 0.002));
}

TEST_CASE ("settings out of range are brought into it", "[timecode]")
{
    opendj::TimecodeInput turntable;
    turntable.setRecord (std::nan (""), opendj::TimecodeDirection::clockwise, -1.0f);
    CHECK_THAT (turntable.getCarrierAt33(), WithinAbs (1000.0, 1.0e-9));
    CHECK (turntable.getGateLevel() > 0.0f);

    turntable.setRecord (1.0e9, opendj::TimecodeDirection::clockwise, 1.0e9f);
    CHECK (turntable.getCarrierAt33() <= 4000.0);
    CHECK (turntable.getGateLevel() <= 0.5f);

    turntable.setInputPair (-4);
    CHECK (turntable.getInputPair() == 0);
}
