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
    forgetColumns();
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

void WaveformComponent::resized()
{
    forgetColumns();
}

void WaveformComponent::forgetColumns()
{
    // The images go too: a different track or size is the time to give their
    // memory back, rather than keep the largest ever seen.
    columnImages = {};
}

bool WaveformComponent::ColumnImages::matches (const WaveformPeaks& wanted, double perColumn, double length,
                                               int pixelsHigh, float pixelScale) const noexcept
{
    return peaks == &wanted
        && juce::exactlyEqual (secondsPerColumn, perColumn)
        && juce::approximatelyEqual (trackLength, length)
        && heightPixels == pixelsHigh
        && juce::exactlyEqual (scale, pixelScale)
        && normal.isValid();
}

float WaveformComponent::physicalScale (juce::Graphics& g) noexcept
{
    return juce::jlimit (1.0f, 8.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
}

void WaveformComponent::renderColumns (ColumnImages& images, const WaveformPeaks& peaks, double secondsPerColumn,
                                       juce::int64 firstColumn, int columns, float scale) const
{
    const auto height = static_cast<float> (getHeight());
    const auto widthPixels = juce::jmax (1, static_cast<int> (std::ceil (static_cast<float> (columns) * scale)));
    const auto heightPixels = juce::jmax (1, juce::roundToInt (height * scale));

    // Drawn again in the images already there when they are the right size,
    // which a scrolling view's are every time it moves on.
    if (images.normal.getWidth() == widthPixels && images.normal.getHeight() == heightPixels)
    {
        images.normal.clear (images.normal.getBounds());
        images.played.clear (images.played.getBounds());
    }
    else
    {
        images.normal = juce::Image (juce::Image::ARGB, widthPixels, heightPixels, true);
        images.played = juce::Image (juce::Image::ARGB, widthPixels, heightPixels, true);
    }

    juce::Graphics normal (images.normal);
    juce::Graphics played (images.played);
    normal.addTransform (juce::AffineTransform::scale (scale));
    played.addTransform (juce::AffineTransform::scale (scale));

    // Exactly what used to be drawn on the screen a column at a time, in the
    // component's own units, so it looks the same at any scale.
    const auto centre = height * 0.5f;

    for (int x = 0; x < columns; ++x)
    {
        const auto seconds = static_cast<double> (firstColumn + x) * secondsPerColumn;

        if (seconds < 0.0 || seconds > trackLengthSeconds)
            continue;

        const auto bucket = waveform::reduce (peaks, analysis->sampleRate, seconds, seconds + secondsPerColumn);

        const auto top = centre - bucket.maximum * centre;
        const auto bottom = juce::jmax (top + 1.0f, centre - bucket.minimum * centre);
        const auto colour = colourForBucket (bucket);

        normal.setColour (colour);
        normal.drawVerticalLine (x, top, bottom);
        played.setColour (asPlayed (colour));
        played.drawVerticalLine (x, top, bottom);
    }

    images.peaks = &peaks;
    images.secondsPerColumn = secondsPerColumn;
    images.trackLength = trackLengthSeconds;
    images.firstColumn = firstColumn;
    images.columns = columns;
    images.heightPixels = heightPixels;
    images.scale = scale;
}

void WaveformComponent::drawColumns (juce::Graphics& g, const ColumnImages& images, int offset, int playedEnd)
{
    // In device pixels, so an image lands on the screen's own pixels one for
    // one and the clip between played and unplayed falls between two of them.
    const juce::Graphics::ScopedSaveState inPixels (g);
    g.addTransform (juce::AffineTransform::scale (1.0f / images.scale));

    // One image pixel to one screen pixel, so there is nothing to interpolate.
    // Asked for anyway, drawing into a bitmap, as JUCE's Metal layer has the
    // Mac do, costs a millisecond a waveform for an identical result.
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);

    // An image is drawn at the opacity of the colour last set. In the
    // scrolling view that was a beat line's, translucent and brighter for a
    // bar, so the waveform dimmed and lit up with whichever was last on screen.
    g.setOpacity (1.0f);

    const auto right = offset + images.normal.getWidth();
    const auto height = images.normal.getHeight();
    playedEnd = juce::jlimit (offset, right, playedEnd);

    if (playedEnd > offset)
    {
        const juce::Graphics::ScopedSaveState clipped (g);
        g.reduceClipRegion (offset, 0, playedEnd - offset, height);
        g.drawImageAt (images.played, offset, 0);
    }

    if (playedEnd < right)
    {
        const juce::Graphics::ScopedSaveState clipped (g);
        g.reduceClipRegion (playedEnd, 0, right - playedEnd, height);
        g.drawImageAt (images.normal, offset, 0);
    }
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
    const auto scale = physicalScale (g);

    // The whole track does not change while it plays, so it is drawn once.
    if (! columnImages.matches (peaks, perPixel, trackLengthSeconds, juce::roundToInt (height * scale), scale)
        || columnImages.columns != width)
        renderColumns (columnImages, peaks, perPixel, 0, width, scale);

    // A column has been played once the playhead has reached its left edge.
    const auto firstUnplayed = playedX >= 0.0f ? static_cast<int> (std::floor (playedX)) + 1 : 0;
    drawColumns (g, columnImages, 0, juce::roundToInt (static_cast<float> (firstUnplayed) * scale));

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

    {
        // Columns on the track's own grid, kept for a stretch either side of
        // what is on screen and drawn again only when the view nears an end
        // of them. More of it lies ahead of the playhead than behind, ahead
        // being the way the view is moving, or behind while scrubbing back.
        const auto scale = physicalScale (g);
        const auto startColumns = startSeconds / secondsPerPixel;
        const auto firstVisible = static_cast<juce::int64> (std::floor (startColumns));
        const auto lastVisible = firstVisible + width + 1;
        const auto columns = 2 * width + 2;

        const auto reusable = columnImages.matches (peaks, secondsPerPixel, trackLengthSeconds,
                                                    juce::roundToInt (height * scale), scale)
                           && columnImages.columns == columns
                           && firstVisible >= columnImages.firstColumn
                           && lastVisible <= columnImages.firstColumn + columnImages.columns;

        if (! reusable)
        {
            const auto behind = width / 4 + 1;
            const auto first = firstVisible < lastFirstVisibleColumn
                ? lastVisible + behind - columns
                : firstVisible - behind;

            renderColumns (columnImages, peaks, secondsPerPixel, first, columns, scale);
        }

        lastFirstVisibleColumn = firstVisible;

        // Placed on a whole pixel of the screen: never more than half of one
        // from where the beat grid, drawn at its exact time, says it is.
        const auto offset = juce::roundToInt ((static_cast<double> (columnImages.firstColumn) - startColumns) * scale);
        const auto firstUnplayed = static_cast<juce::int64> (std::floor (positionSeconds / secondsPerPixel)) + 1;
        const auto playedEnd = offset + juce::roundToInt (static_cast<double> (firstUnplayed - columnImages.firstColumn) * scale);

        drawColumns (g, columnImages, offset, playedEnd);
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
