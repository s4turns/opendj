/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/AudioEngine.h"
#include "visual/CdgTrack.h"

#include <array>
#include <memory>

namespace opendj
{

/** Karaoke lyrics: the CD+G picture of whichever deck is being heard.

    A deck needs nothing new for this. A track with a `.cdg` beside it under
    the same name, which is how MP3+G karaoke comes, is noticed when it is
    loaded, and its picture is read from the deck's position on every tick
    of a timer, so it follows scratching, loops, cues and tempo of its own
    accord. The audio thread is never asked anything but that position,
    which it publishes anyway.

    With karaoke on more than one deck, the one shown is the one playing and
    loudest on the crossfader, so a mix hands the singer over with the music.

    Double-click fills the screen, for the singer's monitor or a projector.
*/
class KaraokeComponent final : public juce::Component,
                               private juce::Timer
{
public:
    explicit KaraokeComponent (AudioEngine& engineToUse);
    ~KaraokeComponent() override;

    /** The deck being shown, or -1 when no deck has karaoke. */
    int getShownDeck() const noexcept { return shown; }

    /** Told when the deck shown changes, for the window's title. */
    std::function<void (int deckIndex)> onShownDeckChanged;

    void paint (juce::Graphics& g) override;
    void mouseDoubleClick (const juce::MouseEvent& event) override;

private:
    void timerCallback() override;
    void noticeLoads();
    int chooseDeck() const;
    void drawPicture();

    struct Slot
    {
        juce::File audio;                       ///< the track last seen on the deck
        std::shared_ptr<CdgTrack> karaoke;      ///< its lyrics, once read
    };

    AudioEngine& engine;
    std::array<Slot, AudioEngine::numDecks> slots;
    int shown = -1;
    juce::Image picture;

    JUCE_DECLARE_WEAK_REFERENCEABLE (KaraokeComponent)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KaraokeComponent)
};

} // namespace opendj
