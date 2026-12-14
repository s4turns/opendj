/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/WaveformMath.h"

#include <functional>
#include <memory>
#include <vector>

namespace opendj
{

/** One hot cue to draw: where it is, in seconds, and the name it was given, if
    any. A position below zero is an empty slot. */
struct HotCueMarker
{
    double seconds = -1.0;
    juce::String name;

    bool operator== (const HotCueMarker& other) const
    {
        return seconds == other.seconds && name == other.name;
    }

    bool operator!= (const HotCueMarker& other) const { return ! operator== (other); }
};

/** Draws a track's waveform, either as a fixed overview of the whole thing or as
    a detail view that scrolls past a stationary playhead. */
class WaveformComponent final : public juce::Component
{
public:
    enum class Mode
    {
        overview,   ///< the whole track, with a marker showing where you are
        scrolling   ///< a window either side of the playhead, with beat markers
    };

    explicit WaveformComponent (Mode modeToUse);

    void setAnalysis (std::shared_ptr<const TrackAnalysis> newAnalysis);
    void setPosition (double seconds, double lengthSeconds);
    void setCuePoint (double seconds);

    /** The loop to shade, in seconds. A start below zero means there is none.
        `enabled` distinguishes a loop that is running from one that is merely
        remembered, which is worth seeing at a glance. */
    void setLoop (double startSeconds, double endSeconds, bool enabled);

    /** Where each hot cue slot is set and what it is named, by slot. An empty
        position is negative. Drawn in the slot's colour from `HotCueColours.h`,
        with the name on the scrolling view's tab. */
    void setHotCues (std::vector<HotCueMarker> markers);

    /** How many seconds the scrolling view shows either side of the playhead. */
    void setWindowSeconds (double seconds);

    /** Where the headphones are listening ahead, or below zero for nowhere. */
    void setPreviewPosition (double seconds);

    /** Called with a position in seconds when the user clicks or drags. */
    std::function<void (double)> onSeek;

    /** Called with a position in seconds when the user right-clicks. */
    std::function<void (double)> onPreview;

    /** Called with a number of rungs when the wheel is turned over the
        scrolling view. Positive zooms in. The component does not change its own
        window: zoom is one setting shared by every deck, so the answer has to
        come back from whoever owns it. */
    std::function<void (int steps)> onZoom;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void seekFromMouse (const juce::MouseEvent& e);

    void paintOverview (juce::Graphics& g);
    void paintScrolling (juce::Graphics& g);
    void paintEmpty (juce::Graphics& g);

    /** A run of waveform columns drawn once, at the screen's own resolution,
        and shown for as many frames as it stays right.

        Drawn a column at a time on every frame, each column was a call of its
        own to the graphics context. On a Mac every one of those is recorded,
        then played back into the window's backing store, all on the message
        thread: measured for #48, that was most of the cost of the window.
        Kept as images, a frame of waveform is two image draws.

        Two images because the part already played is drawn in other colours,
        and the line between them moves every frame. Column c of the images
        covers the track from (firstColumn + c) * secondsPerColumn, so the
        columns belong to the track rather than to the screen, and a scrolling
        view moves its images instead of drawing new ones. */
    struct ColumnImages
    {
        juce::Image normal, played;
        const WaveformPeaks* peaks = nullptr;
        double secondsPerColumn = 0.0;
        double trackLength = 0.0;
        juce::int64 firstColumn = 0;
        int columns = 0;
        int heightPixels = 0;
        float scale = 0.0f;

        bool matches (const WaveformPeaks& wanted, double perColumn, double length,
                      int pixelsHigh, float pixelScale) const noexcept;
    };

    void renderColumns (ColumnImages& images, const WaveformPeaks& peaks, double secondsPerColumn,
                        juce::int64 firstColumn, int columns, float scale) const;

    /** Draws the images in device pixels, the normal one from `playedEnd` on and
        the played one before it, both measured from the component's left edge. */
    static void drawColumns (juce::Graphics& g, const ColumnImages& images, int offset, int playedEnd);

    static float physicalScale (juce::Graphics& g) noexcept;

    void forgetColumns();

    const Mode mode;
    std::shared_ptr<const TrackAnalysis> analysis;

    double positionSeconds = 0.0;
    double trackLengthSeconds = 0.0;
    double cueSeconds = 0.0;
    double previewSeconds = -1.0;
    double loopStart = -1.0;
    double loopEnd = -1.0;
    bool loopEnabled = false;
    std::vector<HotCueMarker> hotCues;
    double windowSeconds = waveform::defaultZoomSeconds;

    ColumnImages columnImages;
    juce::int64 lastFirstVisibleColumn = 0;

    /** Wheel movement not yet worth a rung. A trackpad sends this in fractions
        of a notch and would otherwise either do nothing or everything. */
    float wheelGathered = 0.0f;
    static constexpr float wheelNotch = 0.5f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformComponent)
};

} // namespace opendj
