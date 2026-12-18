/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/AudioEngine.h"
#include "ui/PlatterComponent.h"
#include "ui/WaveformComponent.h"

#include <array>
#include <memory>

namespace opendj
{

/** A button that reports press and release separately, which is what cue and
    the performance pads need. TextButton only reports a completed click. */
class MomentaryButton final : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;

    std::function<void()> onPress;
    std::function<void()> onRelease;

    void mouseDown (const juce::MouseEvent& e) override
    {
        juce::TextButton::mouseDown (e);

        if (onPress != nullptr)
            onPress();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        juce::TextButton::mouseUp (e);

        if (onRelease != nullptr)
            onRelease();
    }
};

/** A performance pad: acts on press, as a pad on a controller does, and a
    right-click (or Ctrl-click on a Mac) asks for it to be cleared instead. */
class PadButton final : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;

    std::function<void()> onPress;
    std::function<void()> onClear;
    std::function<void()> onRename;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onClear != nullptr)
                onClear();

            return;
        }

        juce::TextButton::mouseDown (e);

        if (onPress != nullptr)
            onPress();
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (onRename != nullptr)
            onRename();
    }
};

/** One deck: the two waveform views, transport, tempo and sync. Also a drop
    target for rows dragged out of the browser. */
class DeckComponent final : public juce::Component,
                            public juce::DragAndDropTarget
{
public:
    DeckComponent (AudioEngine& engineToUse, int deckIndex, const juce::String& deckName);
    ~DeckComponent() override;

    /** Pulls transport state from the deck. Driven by the shell's timer rather
        than each deck running one of its own. */
    void refresh();

    /** Only what moves with the music: the waveforms and the platter. Called
        on the display's own refresh as well as from refresh(), so that what
        scrolls is drawn as often as the screen can show it while the buttons
        and labels are still looked at thirty times a second. */
    void refreshMotion();

    /** Asked for when the swap button is pressed, so the shell can put the
        deck behind this one on screen in its place. Without one the button is
        not shown at all. */
    std::function<void()> onSwapRequested;

    /** The letter on the swap button: the deck this one gives way to. */
    void setSwapTarget (const juce::String& letter);

    /** Starts a background load and analysis of the given file. */
    void load (const juce::File& file);

    /** Reads the cover again, if this is the track on the deck. */
    void reloadCover (const juce::File& file);

    /** How many seconds the scrolling waveform shows either side of the
        playhead. Set by the shell, because the zoom is one setting shared by
        every deck rather than something a deck decides for itself. */
    void setWaveformZoom (double seconds);

    /** Shows the deck's key as a Camelot number, 8A, or as a note, Am. */
    void setKeyNotation (bool camelot);

    /** Asked for when the wheel is turned over this deck's scrolling waveform,
        with a number of rungs, positive to zoom in. */
    std::function<void (int steps)> onZoomRequested;

    void paint (juce::Graphics& g) override;
    void resized() override;

    bool isInterestedInDragSource (const SourceDetails& details) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails& details) override;

private:
    void loadButtonClicked();
    void loadCover();
    void refreshLoopControls();
    void updateSeparateTooltip();
    void refreshHotCues();
    void beginHotCueRename (int slot);
    void finishHotCueRename (bool keep);
    void applyTempoFromSlider();
    double rangePercent() const;
    void updateTempoReadout();

    AudioEngine& engine;
    const int index;
    juce::String name;

    Deck& deck;

    juce::Label titleLabel;
    juce::Label timeLabel;
    juce::Label bpmLabel;

    /** Opens the beat grid editor when the BPM readout is clicked. */
    struct BpmClick final : public juce::MouseListener
    {
        std::function<void()> onClick;
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mouseWasClicked() && onClick != nullptr)
                onClick();
        }
    };

    BpmClick bpmClick;
    juce::TextButton swapButton;
    juce::TextButton loadButton { "Load" };
    juce::TextButton playButton { "Play" };
    juce::TextButton syncButton { "Sync" };
    juce::TextButton keyLockButton { "Key" };
    juce::TextButton vinylButton { "Vinyl" };
    juce::TextButton slipButton { "Slip" };

    // The deck's performance effects, a row of their own under the hot cues.
    juce::TextButton brakeButton { "Brake" };
    juce::TextButton backspinButton { "Spin" };
    juce::TextButton reverseButton { "Rev" };
    MomentaryButton censorButton { "Censor" };
    juce::TextButton echoOutButton { "Echo out" };

    /** The track somewhere else, in the headphones only. */
    juce::TextButton previewButton { "Preview" };

    // The key the deck is in, with a semitone either way. Clicking the key
    // offers a match to another deck.
    juce::Label keyLabel;
    BpmClick keyClick;
    juce::TextButton keyDownButton { "-" };
    juce::TextButton keyUpButton { "+" };
    bool camelotKeys = false;
    void updateKeyReadout();
    void showKeyMenu();

    /** One knob per part of the track, the pads that take whole parts away, and
        the button that asks for them. All of it stays dead until a separation
        exists, since turning down a stem that is not there would do nothing and
        look broken. */
    struct StemControls
    {
        juce::TextButton separate { "Stems" };
        std::array<juce::Slider, numStems> knobs;
        std::array<juce::Label, numStems> labels;
        std::array<juce::TextButton, numStemPads> pads;
        juce::Slider fxAmount;
        PadButton fxButton { "FX" };
    };

    void showStemFxMenu();
    void updateStemFxTooltip();

    StemControls stemControls;
    MomentaryButton cueButton { "Cue" };
    juce::Slider tempoSlider;
    juce::Label tempoLabel;
    juce::ComboBox tempoRangeBox;

    // Loop controls. The beat buttons set an automatic loop of that length, and
    // hold reads as a roll: press and hold repeats, letting go carries on from
    // where the track would have reached.
    static constexpr int numLoopButtons = 6;
    std::array<MomentaryButton, numLoopButtons> loopButtons;
    juce::TextButton loopToggleButton { "Loop" };
    juce::TextButton loopHalveButton { "/2" };
    juce::TextButton loopDoubleButton { "x2" };
    /** How long a loop button has to be held before it counts as a roll
        rather than a click. Below this it leaves a loop running. */
    static constexpr juce::uint32 holdIsARollMs = 350;

    // Beat jump: back, the size (click to step through 1 to 32 beats), and
    // forward. Quantize sits beside them, since it changes where the loop
    // and cue buttons land.
    juce::TextButton beatJumpBackButton { juce::String::fromUTF8 ("\xe2\x97\x80") };
    juce::TextButton beatJumpSizeButton;
    juce::TextButton beatJumpForwardButton { juce::String::fromUTF8 ("\xe2\x96\xb6") };
    juce::TextButton quantizeButton { "Q" };
    int beatJumpSlot = 4;   // into loopBeatsForSlot: 4 beats, a bar

    void updateBeatJumpSize();

    std::array<juce::uint32, numLoopButtons> loopButtonPressedAt {};
    std::array<bool, numLoopButtons> loopButtonRolling { };

    // Hot cue pads, in the same colours as their markers on the waveforms.
    std::array<PadButton, Deck::numHotCues> hotCueButtons;
    std::array<double, Deck::numHotCues> shownHotCues {};

    // Names live with the track in the library, not on the deck; these are what
    // was last read for the loaded file, shown on the waveform tabs. A rename
    // sets the dirty flag so the next refresh reloads them even though no
    // position moved. The editor floats over the pad row while a name is typed.
    std::array<juce::String, Deck::numHotCues> hotCueNames;
    bool hotCueNamesDirty = true;
    int editingHotCue = -1;
    juce::TextEditor hotCueNameEditor;

    WaveformComponent scrollingWave { WaveformComponent::Mode::scrolling };
    WaveformComponent overviewWave { WaveformComponent::Mode::overview };
    PlatterComponent platter;

    std::unique_ptr<juce::FileChooser> fileChooser;
    std::shared_ptr<const TrackAnalysis> shownAnalysis;
    juce::File shownFile;   ///< whose cover is on the platter
    bool wasLoading = false;
    bool dragHovering = false;

    /** Whether a stem separator is installed, asked of the disk at most every
        couple of seconds rather than on every frame: the answer is a handful
        of file lookups, and it changes only when somebody installs a model. */
    bool separatorAvailable = false;
    juce::uint32 separatorCheckedAt = 0;
    bool separatorChecked = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeckComponent)
};

} // namespace opendj
