/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/WaveformComponent.h"
#include "ui/WaveformMath.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>

using opendj::TrackAnalysis;
using opendj::WaveformComponent;
using opendj::WaveformPeaks;

namespace
{
    constexpr double trackLength = 60.0;

    WaveformPeaks noisyPeaks (int samplesPerBucket, double sampleRate, std::uint32_t seed)
    {
        std::mt19937 random (seed);
        std::uniform_real_distribution<float> unit (0.0f, 1.0f);

        WaveformPeaks peaks;
        peaks.samplesPerBucket = samplesPerBucket;
        peaks.buckets.resize ((size_t) std::ceil (trackLength * sampleRate / samplesPerBucket));

        for (auto& bucket : peaks.buckets)
        {
            bucket.maximum = unit (random);
            bucket.minimum = -unit (random);
            bucket.low = unit (random);
            bucket.mid = unit (random);
            bucket.high = unit (random);
            bucket.energy = 0.5f * (bucket.maximum - bucket.minimum);
        }

        return peaks;
    }

    std::shared_ptr<const TrackAnalysis> makeAnalysis()
    {
        auto analysis = std::make_shared<TrackAnalysis>();
        analysis->sampleRate = 44100.0;
        analysis->detail = noisyPeaks (88, analysis->sampleRate, 1);       // 2 ms a bucket
        analysis->overview = noisyPeaks (4410, analysis->sampleRate, 2);   // 100 ms a bucket
        return analysis;
    }

    // The colours and the column loop as they were drawn before #48, a column
    // at a time straight onto the screen. What the component draws now from
    // its images has to look the same.
    juce::Colour colourForBucket (const WaveformPeaks::Bucket& bucket)
    {
        const auto strongest = juce::jmax (bucket.low, bucket.mid, bucket.high);

        if (strongest <= 0.0f)
            return juce::Colour (0xff404048);

        return juce::Colour::fromFloatRGBA (bucket.low / strongest, bucket.mid / strongest,
                                            bucket.high / strongest, 1.0f);
    }

    juce::Colour asPlayed (juce::Colour colour)
    {
        return colour.withMultipliedSaturation (0.55f).withMultipliedBrightness (0.45f);
    }

    void drawColumnsTheOldWay (juce::Graphics& g, const WaveformPeaks& peaks, double sampleRate,
                               int width, float height, double startSeconds, double perPixel,
                               double positionSeconds, float playedX, bool overview)
    {
        const auto centre = height * 0.5f;

        for (int x = 0; x < width; ++x)
        {
            const auto seconds = overview ? x * perPixel : startSeconds + x * perPixel;

            if (! overview && (seconds < 0.0 || seconds > trackLength))
                continue;

            const auto bucket = opendj::waveform::reduce (peaks, sampleRate, seconds, seconds + perPixel);
            const auto top = centre - bucket.maximum * centre;
            const auto bottom = centre - bucket.minimum * centre;
            const auto colour = colourForBucket (bucket);
            const auto played = overview ? static_cast<float> (x) <= playedX : seconds <= positionSeconds;

            g.setColour (played ? asPlayed (colour) : colour);
            g.drawVerticalLine (x, top, juce::jmax (top + 1.0f, bottom));
        }
    }

    juce::Image render (const std::function<void (juce::Graphics&)>& paint, int width, int height, float scale)
    {
        juce::Image image (juce::Image::ARGB, juce::roundToInt ((float) width * scale), juce::roundToInt ((float) height * scale), true);
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (scale));
        paint (g);
        return image;
    }

    /** The largest difference in any channel of any pixel. Compositing an image
        rounds differently from filling straight onto the screen, by a level or
        so; anything in the wrong place differs by far more. */
    int largestDifference (const juce::Image& a, const juce::Image& b)
    {
        REQUIRE (a.getBounds() == b.getBounds());

        auto largest = 0;

        for (int y = 0; y < a.getHeight(); ++y)
        {
            for (int x = 0; x < a.getWidth(); ++x)
            {
                const auto p = a.getPixelAt (x, y);
                const auto q = b.getPixelAt (x, y);

                largest = juce::jmax (largest,
                                      std::abs (p.getRed() - q.getRed()),
                                      std::abs (p.getGreen() - q.getGreen()),
                                      std::abs (p.getBlue() - q.getBlue()));
            }
        }

        return largest;
    }

    constexpr juce::uint32 backgroundColour = 0xff0e0e12;
    constexpr juce::uint32 cueColour = 0xffe8a33d;
}

TEST_CASE ("the overview waveform drawn from its images looks as it did drawn a column at a time", "[waveform]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    const auto analysis = makeAnalysis();
    constexpr int width = 500, height = 60;

    WaveformComponent view (WaveformComponent::Mode::overview);
    view.setBounds (0, 0, width, height);
    view.setAnalysis (analysis);

    for (const auto scale : { 1.0f, 2.0f })
    {
        // Played up to a point part-way through a column, the start, and the end.
        for (const auto position : { 21.37, 0.0, trackLength })
        {
            view.setPosition (position, trackLength);

            const auto drawn = render ([&] (juce::Graphics& g) { view.paintEntireComponent (g, false); },
                                       width, height, scale);

            const auto expected = render ([&] (juce::Graphics& g)
            {
                const auto playedX = static_cast<float> (position / trackLength) * width;

                g.fillAll (juce::Colour (backgroundColour));
                drawColumnsTheOldWay (g, analysis->overview, analysis->sampleRate, width, (float) height,
                                      0.0, trackLength / width, position, playedX, true);

                g.setColour (juce::Colour (cueColour));
                g.fillRect (-1.0f, 0.0f, 2.0f, (float) height);
                g.setColour (juce::Colours::white);
                g.fillRect (playedX - 0.5f, 0.0f, 1.0f, (float) height);
            }, width, height, scale);

            INFO ("scale " << scale << ", position " << position);
            REQUIRE (largestDifference (drawn, expected) <= 2);
        }
    }
}

TEST_CASE ("the scrolling waveform drawn from its images looks as it did drawn a column at a time", "[waveform]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    const auto analysis = makeAnalysis();

    // 768 pixels for 6 seconds is 2^-7 seconds a pixel, exact in binary, so a
    // position on a whole column is exactly that and the two ways of drawing
    // can be compared pixel for pixel.
    constexpr int width = 768, height = 80;
    constexpr double perPixel = 6.0 / width;

    WaveformComponent view (WaveformComponent::Mode::scrolling);
    view.setBounds (0, 0, width, height);
    view.setWindowSeconds (3.0);
    view.setAnalysis (analysis);

    const auto check = [&] (double position, float scale)
    {
        view.setPosition (position, trackLength);

        const auto drawn = render ([&] (juce::Graphics& g) { view.paintEntireComponent (g, false); },
                                   width, height, scale);

        const auto expected = render ([&] (juce::Graphics& g)
        {
            g.fillAll (juce::Colour (backgroundColour));
            drawColumnsTheOldWay (g, analysis->detail, analysis->sampleRate, width, (float) height,
                                  position - 3.0, perPixel, position, 0.0f, false);

            g.setColour (juce::Colours::white);
            g.fillRect (width * 0.5f - 1.0f, 0.0f, 2.0f, (float) height);
        }, width, height, scale);

        INFO ("scale " << scale << ", position " << position);
        REQUIRE (largestDifference (drawn, expected) <= 2);
    };

    for (const auto scale : { 1.0f, 2.0f })
    {
        // The start, with nothing to the left of the track; then playing on,
        // a few columns at a time, far enough that the images are drawn again;
        // then a jump, and scrubbing back past where they were drawn.
        check (0.0, scale);

        for (int column = 100; column < 3000; column += 37)
            check (column * perPixel, scale);

        check (4000 * perPixel, scale);

        for (int column = 4000; column > 2500; column -= 41)
            check (column * perPixel, scale);

        // And the end, with nothing to the right.
        check (trackLength, scale);
    }
}

TEST_CASE ("the scrolling waveform is drawn at full strength over the beat grid", "[waveform]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    // An image is drawn at the opacity of the colour last set, and the beat
    // lines just before it are translucent, a bar line less so than a beat.
    // The waveform went dim and bright with whichever came last on screen,
    // a flicker on every beat while the track played.
    auto withGrid = std::make_shared<TrackAnalysis> (*makeAnalysis());
    withGrid->bpm = 120.0;
    withGrid->firstBeatSeconds = 0.125;

    constexpr int width = 768, height = 80;
    constexpr double perPixel = 6.0 / width;

    WaveformComponent view (WaveformComponent::Mode::scrolling);
    view.setBounds (0, 0, width, height);
    view.setWindowSeconds (3.0);
    view.setAnalysis (withGrid);

    const auto check = [&] (double position)
    {
        view.setPosition (position, trackLength);

        const auto drawn = render ([&] (juce::Graphics& g) { view.paintEntireComponent (g, false); },
                                   width, height, 1.0f);

        const auto expected = render ([&] (juce::Graphics& g)
        {
            g.fillAll (juce::Colour (backgroundColour));

            const auto start = position - 3.0;
            const auto period = withGrid->secondsPerBeat();

            for (auto beat = std::floor ((start - withGrid->firstBeatSeconds) / period); ; beat += 1.0)
            {
                const auto beatSeconds = withGrid->firstBeatSeconds + beat * period;

                if (beatSeconds > start + 6.0)
                    break;

                if (beatSeconds < start)
                    continue;

                const auto isBarLine = std::abs (std::fmod (beat, 4.0)) < 0.001;
                g.setColour (juce::Colour (isBarLine ? 0x90ffffffu : 0x40ffffffu));
                g.fillRect (static_cast<float> ((beatSeconds - start) / perPixel), 0.0f,
                            isBarLine ? 2.0f : 1.0f, (float) height);
            }

            drawColumnsTheOldWay (g, withGrid->detail, withGrid->sampleRate, width, (float) height,
                                  start, perPixel, position, 0.0f, false);

            g.setColour (juce::Colours::white);
            g.fillRect (width * 0.5f - 1.0f, 0.0f, 2.0f, (float) height);
        }, width, height, 1.0f);

        INFO ("position " << position);
        REQUIRE (largestDifference (drawn, expected) <= 2);
    };

    // A beat apart and then some, so a bar line and a plain beat each take
    // their turn as the last line on screen.
    for (int column = 1000; column < 1400; column += 16)
        check (column * perPixel);
}

TEST_CASE ("the scrolling waveform is not drawn again while it stays on its images", "[waveform]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    const auto analysis = makeAnalysis();
    constexpr int width = 768, height = 80;

    WaveformComponent view (WaveformComponent::Mode::scrolling);
    view.setBounds (0, 0, width, height);
    view.setAnalysis (analysis);

    // Two frames a column apart differ by that column's movement and nothing
    // else: the second, shifted back by it, is the first.
    view.setPosition (20.0, trackLength);
    const auto first = render ([&] (juce::Graphics& g) { view.paintEntireComponent (g, false); }, width, height, 1.0f);

    view.setPosition (20.0 + 6.0 / width, trackLength);
    const auto second = render ([&] (juce::Graphics& g) { view.paintEntireComponent (g, false); }, width, height, 1.0f);

    auto mismatches = 0;

    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width - 1; ++x)
            if (x < width / 2 - 2 || x > width / 2 + 1)   // the playhead and the played line move with it
                if (first.getPixelAt (x + 1, y) != second.getPixelAt (x, y))
                    ++mismatches;

    REQUIRE (mismatches == 0);
}
