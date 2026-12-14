/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/VisualizerComponent.h"

#include "ui/FramePixels.h"

namespace opendj
{

VisualizerComponent::VisualizerComponent (Visualizer& visualizerToUse)
    : visualizer (visualizerToUse)
{
    setOpaque (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);

    // A little faster than the visuals are drawn, so a frame is never shown
    // late by a whole tick of this timer on top of its own.
    startTimerHz (40);
}

VisualizerComponent::~VisualizerComponent()
{
    stopTimer();
}

void VisualizerComponent::timerCallback()
{
    // Only fetched when there is something new: a copy of a frame is not
    // free, and the counter says whether one has been drawn since.
    const auto rendered = visualizer.getFramesRendered();

    if (rendered == framesShown && frame.isValid())
        return;

    framesShown = rendered;

    if (! visualizer.copyLatestFrame (rgb))
    {
        if (frame.isValid())
        {
            frame = {};
            repaint();
        }

        return;
    }

    const auto width = visualizer.getFrameWidth();
    const auto height = visualizer.getFrameHeight();

    framepixels::copyRgbFrame (rgb.data(), width, height, frame);

    presetName = visualizer.getCurrentPresetName();
    repaint();
}

void VisualizerComponent::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);

    if (! frame.isValid())
    {
        g.setColour (juce::Colours::grey);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText (visualizer.isRunning() ? "Waiting for the first frame"
                                           : "Visuals are off",
                    getLocalBounds(), juce::Justification::centred);
        return;
    }

    // Scaled to fit with the frame's own proportions kept, letterboxed in
    // black on whichever axis has room to spare. The window is whatever
    // shape the person made it; the broadcast is 16:9 regardless.
    g.drawImage (frame, getLocalBounds().toFloat(),
                 juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);

    if (presetName.isNotEmpty())
    {
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (presetName, getLocalBounds().reduced (8), juce::Justification::bottomLeft);
    }
}

void VisualizerComponent::mouseUp (const juce::MouseEvent& event)
{
    if (event.mouseWasClicked() && event.getNumberOfClicks() == 1)
        visualizer.nextPreset();
}

void VisualizerComponent::mouseDoubleClick (const juce::MouseEvent&)
{
    // Same true full screen as F11: kiosk mode, not setFullScreen, so Windows
    // gets a borderless window rather than a maximised one with its title bar.
    auto& desktop = juce::Desktop::getInstance();
    desktop.setKioskModeComponent (desktop.getKioskModeComponent() == nullptr
                                       ? getTopLevelComponent()
                                       : nullptr,
                                   false);
}

} // namespace opendj
