/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/KaraokeComponent.h"

namespace opendj
{

KaraokeComponent::KaraokeComponent (AudioEngine& engineToUse)
    : engine (engineToUse),
      picture (juce::Image::RGB, CdgTrack::width, CdgTrack::height, true)
{
    setOpaque (true);

    // Fast enough to follow a scratch. The picture is only redrawn when a
    // packet since the last tick drew something.
    startTimerHz (30);
}

KaraokeComponent::~KaraokeComponent()
{
    stopTimer();
}

void KaraokeComponent::noticeLoads()
{
    for (int i = 0; i < AudioEngine::numDecks; ++i)
    {
        auto& slot = slots[(size_t) i];
        const auto audio = engine.getDeck (i).getLoadedFile();

        if (audio == slot.audio)
            continue;

        slot.audio = audio;
        slot.karaoke.reset();

        const auto lyrics = CdgTrack::findBeside (audio);

        if (lyrics == juce::File())
            continue;

        // Read off the message thread: a song is a couple of megabytes, and
        // it may be on a slow disk.
        juce::Thread::launch ([safe = juce::WeakReference<KaraokeComponent> (this), i, audio, lyrics]
        {
            auto karaoke = std::make_shared<CdgTrack>();

            if (! karaoke->loadFile (lyrics))
                return;

            juce::MessageManager::callAsync ([safe, i, audio, karaoke]
            {
                // Only if the deck still has the track it was read for.
                if (auto* self = safe.get(); self != nullptr && self->slots[(size_t) i].audio == audio)
                    self->slots[(size_t) i].karaoke = karaoke;
            });
        });
    }
}

int KaraokeComponent::chooseDeck() const
{
    // Playing comes first, then how loud the deck is on the crossfader, so a
    // track cued in the headphones never takes the screen from the one in
    // the room. A tie keeps what is showing.
    auto best = -1;
    auto bestScore = -1.0f;

    for (int i = 0; i < AudioEngine::numDecks; ++i)
    {
        if (slots[(size_t) i].karaoke == nullptr)
            continue;

        const auto playing = engine.getDeck (i).isPlaying();
        const auto score = (playing ? 2.0f : 0.0f) + engine.getDeckAudibility (i) + (i == shown ? 0.001f : 0.0f);

        if (score > bestScore)
        {
            best = i;
            bestScore = score;
        }
    }

    return best;
}

void KaraokeComponent::timerCallback()
{
    noticeLoads();

    const auto deck = chooseDeck();
    auto changed = false;

    if (deck != shown)
    {
        shown = deck;
        changed = true;

        if (onShownDeckChanged != nullptr)
            onShownDeckChanged (shown);
    }

    if (shown >= 0)
    {
        auto& karaoke = *slots[(size_t) shown].karaoke;
        changed = karaoke.seek (engine.getDeck (shown).getPositionSeconds()) || changed;
    }

    if (! changed)
        return;

    if (shown >= 0)
        drawPicture();

    repaint();
}

void KaraokeComponent::drawPicture()
{
    const auto& karaoke = *slots[(size_t) shown].karaoke;
    const auto* pixels = karaoke.getPixels();

    std::array<juce::Colour, 16> colours;

    for (int i = 0; i < 16; ++i)
        colours[(size_t) i] = juce::Colour (0xff000000u | karaoke.getColour (i));

    // Through JUCE's own setter rather than bytes written by hand: how an
    // image keeps its pixels differs from one platform to the next (macOS
    // keeps an RGB image with a fourth byte that must be opaque), and 65,000
    // pixels, only when the picture changes, is nothing to save time on.
    juce::Image::BitmapData bitmap (picture, juce::Image::BitmapData::writeOnly);

    for (int y = 0; y < CdgTrack::height; ++y)
        for (int x = 0; x < CdgTrack::width; ++x)
            bitmap.setPixelColour (x, y, colours[pixels[y * CdgTrack::width + x] & 15]);
}

void KaraokeComponent::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);

    if (shown < 0)
    {
        g.setColour (juce::Colours::grey);
        g.setFont (juce::FontOptions (15.0f));
        g.drawFittedText ("Load a karaoke track, an MP3+G pair with its .cdg file beside it,\n"
                          "and its lyrics appear here.",
                          getLocalBounds().reduced (20), juce::Justification::centred, 3);
        return;
    }

    // The screen was made for a 4:3 television, so it is shown at that shape
    // rather than its 300 by 216 pixels, as large as the window allows. Hard
    // edges rather than smoothed ones: they are blocky letters either way,
    // and sharp blocks read better from across a room than blurred ones.
    const auto bounds = getLocalBounds().toFloat();
    const auto scale = juce::jmin (bounds.getWidth() / 4.0f, bounds.getHeight() / 3.0f);
    const auto area = juce::Rectangle<float> (scale * 4.0f, scale * 3.0f).withCentre (bounds.getCentre());

    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImage (picture, area);
}

void KaraokeComponent::mouseDoubleClick (const juce::MouseEvent&)
{
    // Takes the screen from the main window if that has it, rather than
    // only giving it back, so the lyrics can fill the screen from anywhere.
    auto& desktop = juce::Desktop::getInstance();
    auto* window = getTopLevelComponent();
    desktop.setKioskModeComponent (desktop.getKioskModeComponent() == window ? nullptr : window, false);
}

} // namespace opendj
