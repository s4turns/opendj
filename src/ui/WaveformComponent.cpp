/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/WaveformComponent.h"
#include "ui/PaintStats.h"

#include "ui/HotCueColours.h"
#include "ui/WaveformMath.h"

#include <cmath>

namespace opendj
{

namespace
{
    const juce::Colour backgroundColour { 0xff0e0e12 };
    const juce::Colour cueColour        { 0xffe8a33d };
    const juce::Colour beatColour       { 0x40ffffff };
    const juce::Colour barColour        { 0x90ffffff };
    const juce::Colour loopColour       { 0xff4ad991 };
    const juce::Colour previewColour    { 0xffc77dff };

    /** The colour of one column of waveform: how much of it is bass, how much
        is midrange and how much is treble, as red, green and blue.

        The three bands are read against the largest of the three, so whichever
        one is leading this column is always at full strength and the other two
        are seen against it. Bass alone comes out red, bass and midrange
        together yellow, a broad mix orange, and a hi-hat pattern on its own
        blue. How loud the passage is stays in the height of the bar, where it
        already was, and is not said twice.

        Scaling each band by its own loudest moment in the track was tried and
        is worse: a record's midrange sits near its own peak almost all of the
        time while its bass and treble only touch theirs on a hit, so every
        track came out the same shade of green. */
    juce::Colour colourForBucket (const WaveformPeaks::Bucket& bucket)
    {
        const auto strongest = juce::jmax (bucket.low, bucket.mid, bucket.high);

        // Silence, or a track with nothing in any band to measure against.
        if (strongest <= 0.0f)
            return juce::Colour (0xff404048);

        return juce::Colour::fromFloatRGBA (bucket.low / strongest,
                                            bucket.mid / strongest,
                                            bucket.high / strongest,
                                            1.0f);
    }

    /** The same colour behind the playhead. Dimmed and pulled towards grey
        rather than replaced with a flat colour, so the part already played
        still reads as the same music rather than as a different track. */
    juce::Colour asPlayed (juce::Colour colour)
    {
        return colour.withMultipliedSaturation (0.55f).withMultipliedBrightness (0.45f);
    }
}

WaveformComponent::WaveformComponent (Mode modeToUse)
    : mode (modeToUse)
{
    setOpaque (true);
    // The overview is clicked to seek; the scrolling view takes the wheel to
    // zoom, and `seekFromMouse` is what keeps a click on it from scrubbing.
    setInterceptsMouseClicks (true, false);
}

void WaveformComponent::setAnalysis (std::shared_ptr<const TrackAnalysis> newAnalysis)
{
    if (analysis == newAnalysis)
        return;

    analysis = std::move (newAnalysis);
    repaint();
}

void WaveformComponent::setPosition (double seconds, double lengthSeconds)
{
    if (juce::approximatelyEqual (seconds, positionSeconds)
        && juce::approximatelyEqual (lengthSeconds, trackLengthSeconds))
        return;

    positionSeconds = seconds;
    trackLengthSeconds = lengthSeconds;
    repaint();
}

void WaveformComponent::setCuePoint (double seconds)
{
    if (juce::approximatelyEqual (seconds, cueSeconds))
        return;

    cueSeconds = seconds;
    repaint();
}

void WaveformComponent::setPreviewPosition (double seconds)
{
    if (juce::approximatelyEqual (seconds, previewSeconds))
        return;

    previewSeconds = seconds;
    repaint();
}

void WaveformComponent::setHotCues (std::vector<HotCueMarker> markers)
{
    if (markers == hotCues)
        return;

    hotCues = std::move (markers);
    repaint();
}

void WaveformComponent::setLoop (double startSeconds, double endSeconds, bool enabled)
{
    if (juce::approximatelyEqual (startSeconds, loopStart)
        && juce::approximatelyEqual (endSeconds, loopEnd)
        && enabled == loopEnabled)
        return;

    loopStart = startSeconds;
    loopEnd = endSeconds;
    loopEnabled = enabled;
    repaint();
}

void WaveformComponent::setWindowSeconds (double seconds)
{
    windowSeconds = juce::jmax (0.25, seconds);
    repaint();
}

void WaveformComponent::paint (juce::Graphics& g)
{
    const paintstats::Scope measured (mode == Mode::scrolling ? "waveform scrolling" : "waveform overview", this);

    g.fillAll (backgroundColour);

    if (analysis == nullptr || analysis->overview.isEmpty())
    {
        paintEmpty (g);
        return;
    }

    if (mode == Mode::overview)
        paintOverview (g);
    else
        paintScrolling (g);
}

void WaveformComponent::paintEmpty (juce::Graphics& g)
{
    g.setColour (juce::Colours::darkgrey);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("Drop a track here or press Load", getLocalBounds(), juce::Justification::centred);
}

void WaveformComponent::paintOverview (juce::Graphics& g)
{
    const auto& peaks = analysis->overview;
    const auto width = getWidth();
    const auto height = static_cast<float> (getHeight());
    const auto centre = height * 0.5f;

    const auto playedX = trackLengthSeconds > 0.0
        ? static_cast<float> (positionSeconds / trackLengthSeconds) * width
        : 0.0f;

    const auto perPixel = trackLengthSeconds / juce::jmax (1, width);

    for (int x = 0; x < width; ++x)
    {
        const auto seconds = x * perPixel;
        const auto bucket = waveform::reduce (peaks, analysis->sampleRate, seconds, seconds + perPixel);

        const auto top = centre - bucket.maximum * centre;
        const auto bottom = centre - bucket.minimum * centre;

        const auto colour = colourForBucket (bucket);

        g.setColour (static_cast<float> (x) <= playedX ? asPlayed (colour) : colour);
        g.drawVerticalLine (x, top, juce::jmax (top + 1.0f, bottom));
    }

    if (trackLengthSeconds > 0.0 && loopStart >= 0.0 && loopEnd > loopStart)
    {
        const auto from = static_cast<float> (loopStart / trackLengthSeconds) * width;
        const auto to = static_cast<float> (loopEnd / trackLengthSeconds) * width;

        g.setColour (loopColour.withAlpha (loopEnabled ? 0.30f : 0.12f));
        g.fillRect (from, 0.0f, juce::jmax (1.0f, to - from), height);
    }

    // Hot cues as a line in their colour with a notch at the top, under the
    // cue point and the playhead so neither is ever hidden.
    if (trackLengthSeconds > 0.0)
    {
        for (int slot = 0; slot < (int) hotCues.size(); ++slot)
        {
            const auto seconds = hotCues[(size_t) slot].seconds;

            if (seconds < 0.0)
                continue;

            const auto x = static_cast<float> (seconds / trackLengthSeconds) * width;

            // A dark edge either side, or a red cue on a red waveform vanishes.
            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.fillRect (x - 1.5f, 0.0f, 3.0f, height);
            g.setColour (hotCueColour (slot));
            g.fillRect (x - 0.5f, 0.0f, 1.0f, height);

            juce::Path notch;
            notch.addTriangle (x - 4.5f, 0.0f, x + 4.5f, 0.0f, x, 7.0f);
            g.fillPath (notch);
            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.strokePath (notch, juce::PathStrokeType (1.0f));
        }
    }

    if (trackLengthSeconds > 0.0)
    {
        const auto cueX = static_cast<float> (cueSeconds / trackLengthSeconds) * width;
        g.setColour (cueColour);
        g.fillRect (cueX - 1.0f, 0.0f, 2.0f, height);

        g.setColour (juce::Colours::white);
        g.fillRect (playedX - 0.5f, 0.0f, 1.0f, height);

        if (previewSeconds >= 0.0)
        {
            const auto x = static_cast<float> (previewSeconds / trackLengthSeconds) * width;

            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.fillRect (x - 2.0f, 0.0f, 4.0f, height);
            g.setColour (previewColour);
            g.fillRect (x - 1.0f, 0.0f, 2.0f, height);
        }
    }
}

void WaveformComponent::paintScrolling (juce::Graphics& g)
{
    const auto width = getWidth();
    const auto height = static_cast<float> (getHeight());
    const auto centre = height * 0.5f;

    const auto spanSeconds = windowSeconds * 2.0;
    const auto startSeconds = positionSeconds - windowSeconds;
    const auto secondsPerPixel = waveform::secondsPerPixel (windowSeconds, width);

    const auto& peaks = waveform::peaksFor (*analysis, secondsPerPixel);

    if (peaks.isEmpty())
        return;

    // The loop goes down first of all, so the grid and the waveform both read
    // over the top of it rather than being hidden by it.
    if (loopStart >= 0.0 && loopEnd > loopStart)
    {
        const auto from = static_cast<float> ((loopStart - startSeconds) / secondsPerPixel);
        const auto to = static_cast<float> ((loopEnd - startSeconds) / secondsPerPixel);

        g.setColour (loopColour.withAlpha (loopEnabled ? 0.22f : 0.10f));
        g.fillRect (from, 0.0f, juce::jmax (1.0f, to - from), height);

        // Hard edges, so the exact in and out points are readable even when the
        // loop runs off the side of the window.
        g.setColour (loopColour.withAlpha (loopEnabled ? 0.9f : 0.4f));
        g.fillRect (from - 1.0f, 0.0f, 2.0f, height);
        g.fillRect (to - 1.0f, 0.0f, 2.0f, height);
    }

    // Beat grid next, so the waveform draws over it. Zoomed far enough out the
    // beats are closer together than the lines that would mark them, and a grid
    // that cannot be counted only hides the waveform underneath it.
    if (analysis->hasTempo()
        && waveform::beatsAreWorthDrawing (analysis->secondsPerBeat(), secondsPerPixel))
    {
        const auto period = analysis->secondsPerBeat();
        const auto firstBeatIndex = std::floor ((startSeconds - analysis->firstBeatSeconds) / period);

        for (double beat = firstBeatIndex; ; beat += 1.0)
        {
            const auto beatSeconds = analysis->firstBeatSeconds + beat * period;

            if (beatSeconds > startSeconds + spanSeconds)
                break;

            if (beatSeconds < startSeconds)
                continue;

            const auto x = static_cast<float> ((beatSeconds - startSeconds) / secondsPerPixel);

            // Every fourth beat is a bar line, drawn brighter, which is what
            // makes phrasing readable at a glance.
            const auto isBarLine = std::abs (std::fmod (beat, 4.0)) < 0.001;
            g.setColour (isBarLine ? barColour : beatColour);
            g.fillRect (x, 0.0f, isBarLine ? 2.0f : 1.0f, height);
        }
    }

    for (int x = 0; x < width; ++x)
    {
        const auto seconds = startSeconds + x * secondsPerPixel;

        if (seconds < 0.0 || seconds > trackLengthSeconds)
            continue;

        const auto bucket = waveform::reduce (peaks, analysis->sampleRate,
                                             seconds, seconds + secondsPerPixel);

        const auto top = centre - bucket.maximum * centre;
        const auto bottom = centre - bucket.minimum * centre;

        const auto colour = colourForBucket (bucket);

        g.setColour (seconds <= positionSeconds ? asPlayed (colour) : colour);
        g.drawVerticalLine (x, top, juce::jmax (top + 1.0f, bottom));
    }

    // Hot cues over the waveform, each a line with its number on a tab, so a
    // pad can be found by colour or by number.
    for (int slot = 0; slot < (int) hotCues.size(); ++slot)
    {
        const auto seconds = hotCues[(size_t) slot].seconds;

        if (seconds < 0.0 || seconds < startSeconds || seconds > startSeconds + spanSeconds)
            continue;

        const auto x = static_cast<float> ((seconds - startSeconds) / secondsPerPixel);
        const auto colour = hotCueColour (slot);

        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.fillRect (x - 2.0f, 0.0f, 4.0f, height);
        g.setColour (colour);
        g.fillRect (x - 1.0f, 0.0f, 2.0f, height);

        const juce::Rectangle<float> tab (x, 0.0f, 13.0f, 13.0f);
        g.fillRect (tab);
        g.setColour (colour.contrasting (0.8f));
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (juce::String (slot + 1), tab, juce::Justification::centred, false);

        // The name sits on a tab of its own, right of the number, in the slot's
        // colour so it matches the marker. Kept to a readable width rather than
        // running the length of the track.
        const auto& name = hotCues[(size_t) slot].name;

        if (name.isNotEmpty())
        {
            g.setFont (juce::FontOptions (11.0f));

            juce::GlyphArrangement glyphs;
            glyphs.addLineOfText (g.getCurrentFont(), name, 0.0f, 0.0f);
            const auto textWidth = juce::jmin (120.0f, glyphs.getBoundingBox (0, -1, true).getWidth() + 8.0f);

            const juce::Rectangle<float> label (tab.getRight(), 0.0f, textWidth, 13.0f);

            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.fillRect (label);
            g.setColour (colour);
            g.drawText (name, label.reduced (4.0f, 0.0f), juce::Justification::centredLeft, true);
        }
    }

    if (previewSeconds >= startSeconds && previewSeconds >= 0.0 && previewSeconds <= startSeconds + spanSeconds)
    {
        g.setColour (previewColour);
        g.fillRect (static_cast<float> ((previewSeconds - startSeconds) / secondsPerPixel) - 1.0f, 0.0f, 2.0f, height);
    }

    // The playhead is fixed in the middle; the track moves past it.
    g.setColour (juce::Colours::white);
    g.fillRect (width * 0.5f - 1.0f, 0.0f, 2.0f, height);
}

void WaveformComponent::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (mode != Mode::scrolling || onZoom == nullptr)
        return;

    // A wheel sends fractions of a notch on a trackpad, so they are gathered up
    // until they amount to one: a rung per notch, rather than the view flying
    // from one end of the ladder to the other under a thumb.
    wheelGathered += wheel.deltaY * (wheel.isReversed ? -1.0f : 1.0f);

    const auto notches = static_cast<int> (wheelGathered / wheelNotch);

    if (notches == 0)
        return;

    wheelGathered -= notches * wheelNotch;
    onZoom (notches);
}

void WaveformComponent::mouseDown (const juce::MouseEvent& e)
{
    seekFromMouse (e);
}

void WaveformComponent::mouseDrag (const juce::MouseEvent& e)
{
    seekFromMouse (e);
}

void WaveformComponent::seekFromMouse (const juce::MouseEvent& e)
{
    // A preview is for while the deck is on air, so a click meant for one must
    // never fall through to a seek.
    const auto& wanted = e.mods.isPopupMenu() ? onPreview : onSeek;

    if (wanted == nullptr || trackLengthSeconds <= 0.0 || mode != Mode::overview)
        return;

    const auto proportion = juce::jlimit (0.0, 1.0,
                                          static_cast<double> (e.position.x)
                                              / juce::jmax (1.0, static_cast<double> (getWidth())));
    wanted (proportion * trackLengthSeconds);
}

} // namespace opendj
