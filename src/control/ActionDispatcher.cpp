/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "control/ActionDispatcher.h"

namespace opendj
{

ActionDispatcher::ActionDispatcher (AudioEngine& engineToUse)
    : engine (engineToUse)
{
    for (auto& range : tempoRangePercent)
        range.store (8.0, std::memory_order_relaxed);

    for (size_t i = 0; i < (size_t) AudioEngine::numDecks; ++i)
    {
        jumpBeats[i].store (4.0, std::memory_order_relaxed);
        pitchPlayCue[i].store (-1, std::memory_order_relaxed);
        pitchPlayRange[i].store (1, std::memory_order_relaxed);
        heldSlice[i].store (-1, std::memory_order_relaxed);
        slicerLoopStart[i].store (-1.0, std::memory_order_relaxed);
    }
}

void ActionDispatcher::setTempoRange (int deckIndex, double percent)
{
    if (juce::isPositiveAndBelow (deckIndex, AudioEngine::numDecks))
        tempoRangePercent[(size_t) deckIndex].store (juce::jlimit (1.0, 100.0, percent),
                                                     std::memory_order_relaxed);
}

double ActionDispatcher::getTempoRange (int deckIndex) const
{
    return juce::isPositiveAndBelow (deckIndex, AudioEngine::numDecks)
        ? tempoRangePercent[(size_t) deckIndex].load (std::memory_order_relaxed)
        : 8.0;
}

int ActionDispatcher::getFxDepthTarget (int deckIndex) const
{
    return juce::isPositiveAndBelow (deckIndex, AudioEngine::numDecks)
        ? fxDepthTarget[(size_t) deckIndex].load (std::memory_order_relaxed)
        : 0;
}

int ActionDispatcher::getPadMode (int deckIndex) const
{
    return juce::isPositiveAndBelow (deckIndex, AudioEngine::numDecks)
        ? padMode[(size_t) deckIndex].load (std::memory_order_relaxed)
        : 0;
}

double ActionDispatcher::getJumpBeats (int deckIndex) const
{
    return juce::isPositiveAndBelow (deckIndex, AudioEngine::numDecks)
        ? jumpBeats[(size_t) deckIndex].load (std::memory_order_relaxed)
        : 4.0;
}

int ActionDispatcher::getPitchPlayCue (int deckIndex) const
{
    return juce::isPositiveAndBelow (deckIndex, AudioEngine::numDecks)
        ? pitchPlayCue[(size_t) deckIndex].load (std::memory_order_relaxed)
        : -1;
}

int ActionDispatcher::getPitchPlayRange (int deckIndex) const
{
    return juce::isPositiveAndBelow (deckIndex, AudioEngine::numDecks)
        ? pitchPlayRange[(size_t) deckIndex].load (std::memory_order_relaxed)
        : 1;
}

namespace
{
    /** The Roland DJ-202's codes for its pad modes, which it sends as the
        velocity of note 0 whenever one changes. It is the only controller that
        reports its pad mode, so its codes are the ones there are. Taken from
        Mixxx's DJ-202 script and checked by pressing every mode on one. */
    namespace PadModeCode
    {
        constexpr int cueLoop    = 0x01;   // SHIFT + HOT CUE
        constexpr int pitchPlay  = 0x02;   // HOT CUE twice
        constexpr int slicer     = 0x31;   // SHIFT + SAMPLER
        constexpr int slicerLoop = 0x32;   // SAMPLER twice
    }

    /** Roll mode, with and without shift. Anything else, loop mode included,
        makes pads 1 to 4 set loops. */
    bool isRollMode (int code) noexcept
    {
        return code == 0x11 || code == 0x13;
    }

    /** The loop and roll modes, whose PARAM buttons move and resize a loop. */
    bool isLoopFamily (int code) noexcept
    {
        return code >= 0x10 && code <= 0x13;
    }

    /** The slicer cuts eight beats into a slice per pad, as Serato does. */
    constexpr int sliceBeats = 8;

    /** A cue loop is two beats, as in Mixxx's DJ-202 script. */
    constexpr double cueLoopBeats = 2.0;

    /** Pitch play's three ranges, in semitones from pad 1 to pad 8: pads 1 to
        4 are the upper four and pads 5 to 8 the four below them, as Mixxx
        lays them out for the DJ-202. */
    int pitchPlaySemitones (int range, int pad) noexcept
    {
        const auto n = pad + 1;

        switch (range)
        {
            case 0:  return n <= 4 ? n + 4 : n - 5;    //  5..8,  0..3
            case 2:  return n <= 4 ? n - 4 : n - 12;   // -3..0, -7..-4
            default: return n <= 4 ? n - 1 : n - 9;    //  0..3, -4..-1
        }
    }
}

void ActionDispatcher::changePadMode (int deckIndex, int code)
{
    const auto i = (size_t) deckIndex;
    const auto previous = padMode[i].exchange (code, std::memory_order_relaxed);

    if (previous == code)
        return;

    auto& deck = engine.getDeck (deckIndex);

    // The slicer's loop is the mode's own: it goes when the mode does, unless
    // something else has replaced it in the meantime.
    if (previous == PadModeCode::slicerLoop)
    {
        const auto start = slicerLoopStart[i].exchange (-1.0, std::memory_order_relaxed);

        if (start >= 0.0 && deck.isLoopEnabled()
            && std::abs (deck.getLoopStartSeconds() - start) < 1.0e-6)
            deck.clearLoop();
    }

    // A slice held while the mode changed still ends when its pad lets go,
    // and the pad that lets go may now mean something else, so end it here.
    if (heldSlice[i].exchange (-1, std::memory_order_relaxed) >= 0)
        deck.endLoopRoll();

    if (code == PadModeCode::slicerLoop)
    {
        const auto start = deck.getSliceWindowStart (deck.getTimelineSeconds(), sliceBeats);

        if (start >= 0.0 && deck.setLoopFrom (start, sliceBeats))
            slicerLoopStart[i].store (start, std::memory_order_relaxed);
    }

    // Pitch play starts on the first hot cue there is, as Mixxx's does.
    if (code == PadModeCode::pitchPlay && ! deck.hasHotCue (pitchPlayCue[i].load (std::memory_order_relaxed)))
    {
        pitchPlayCue[i].store (-1, std::memory_order_relaxed);

        for (int slot = 0; slot < Deck::numHotCues; ++slot)
        {
            if (deck.hasHotCue (slot))
            {
                pitchPlayCue[i].store (slot, std::memory_order_relaxed);
                break;
            }
        }
    }
}

void ActionDispatcher::pressSlice (int deckIndex, int slice, bool pressed, bool loopWindow)
{
    auto& deck = engine.getDeck (deckIndex);
    const auto i = (size_t) deckIndex;

    if (! pressed)
    {
        // Only the pad that started the slice ends it: letting go of the first
        // of two pads pressed in turn leaves the second one playing.
        auto expected = slice;

        if (! loopWindow && heldSlice[i].compare_exchange_strong (expected, -1, std::memory_order_relaxed))
            deck.endLoopRoll();

        return;
    }

    const auto analysis = deck.getAnalysis();

    if (analysis == nullptr || ! analysis->hasTempo())
        return;

    // Cut from where the track is on its own timeline, so a second slice
    // pressed while the first is held comes from the same eight beats.
    const auto timeline = deck.getTimelineSeconds();
    const auto beat = analysis->secondsPerBeat();
    auto windowStart = deck.getSliceWindowStart (timeline, sliceBeats);

    if (loopWindow)
    {
        // The window is the loop the mode set, wherever the playhead is in it.
        if (const auto start = slicerLoopStart[i].load (std::memory_order_relaxed);
            start >= 0.0 && deck.isLoopEnabled())
            windowStart = start;
        else if (windowStart >= 0.0 && deck.setLoopFrom (windowStart, sliceBeats))
            slicerLoopStart[i].store (windowStart, std::memory_order_relaxed);
    }

    if (windowStart < 0.0)
        return;

    const auto sliceStart = windowStart + juce::jlimit (0, sliceBeats - 1, slice) * beat;

    // Into the slice as far as the playhead is into its own beat, so the jump
    // keeps time rather than landing a fraction of a beat early.
    const auto into = juce::jlimit (0.0, beat, deck.getPositionSeconds()
                                                 - analysis->beatAtOrBehindSeconds (deck.getPositionSeconds()));

    if (loopWindow || ! deck.isPlaying())
    {
        deck.seekToSeconds (sliceStart + (deck.isPlaying() ? into : 0.0));
        return;
    }

    if (deck.beginSliceRoll (sliceStart, 1.0, sliceStart + into))
        heldSlice[i].store (slice, std::memory_order_relaxed);
}

void ActionDispatcher::pressHotCueInMode (int deckIndex, int slot, bool pressed, int mode)
{
    auto& deck = engine.getDeck (deckIndex);
    const auto i = (size_t) deckIndex;

    if (mode == PadModeCode::pitchPlay)
    {
        if (! pressed)
            return;

        // Shift picks the hot cue the pads play; without it a pad plays that
        // cue at its own pitch.
        if (isShiftHeld())
        {
            if (deck.hasHotCue (slot))
                pitchPlayCue[i].store (slot, std::memory_order_relaxed);

            return;
        }

        const auto cue = pitchPlayCue[i].load (std::memory_order_relaxed);

        if (! deck.hasHotCue (cue))
            return;

        deck.setKeyShift (pitchPlaySemitones (pitchPlayRange[i].load (std::memory_order_relaxed), slot));
        deck.hotCuePressed (cue);
        return;
    }

    // Cue loop: held, two beats loop from the cue, and letting go carries on
    // from inside the loop. An empty pad sets its cue first, where the
    // playhead is, and loops from there.
    if (! pressed)
    {
        if (deck.isLoopEnabled())
            deck.setLoopEnabled (false);

        return;
    }

    if (isShiftHeld())
    {
        deck.clearHotCue (slot);
        return;
    }

    if (deck.hasHotCue (slot))
    {
        const auto cue = deck.getHotCueSeconds (slot);

        if (deck.setLoopFrom (cue, cueLoopBeats))
            deck.seekToSeconds (cue);
    }
    else
    {
        deck.hotCuePressed (slot);

        if (deck.hasHotCue (slot))
            deck.setLoopFrom (deck.getHotCueSeconds (slot), cueLoopBeats);
    }
}

namespace
{
    /** One press of a grid nudge: small enough to land a kick, five presses
        to move a whole sixteenth at 128 BPM. */
    constexpr double gridShiftSeconds = 0.005;
}

void ActionDispatcher::dispatch (const ActionMessage& message)
{
    const auto deckIndex = juce::jlimit (0, AudioEngine::numDecks - 1, message.deck);
    auto& deck = engine.getDeck (deckIndex);
    auto& mixer = engine.getMixer();

    const auto pressed = message.value > 0.5f;
    auto notify = true;

    switch (message.action)
    {
        case Action::none:
            return;

        case Action::shift:
            shiftHeld.store (pressed, std::memory_order_relaxed);
            notify = false;
            break;

        case Action::deckPlayToggle:
            // Buttons send a press and a release; only the press should act.
            if (pressed)
                deck.togglePlay();
            break;

        case Action::deckPlay:
            if (pressed)
                deck.play();
            break;

        case Action::deckPause:
            if (pressed)
                deck.pause();
            break;

        case Action::deckCue:
            if (pressed)
                deck.cuePressed();
            else
                deck.cueReleased();
            break;

        case Action::deckSync:
            if (pressed)
            {
                // With no other deck to follow there may be another application.
                if (const auto leader = engine.findSyncLeader (deckIndex); leader >= 0)
                    engine.syncDeck (deckIndex, leader);
                else
                    engine.syncDeckToLink (deckIndex);
            }
            break;

        case Action::deckLoadSelected:
            if (pressed && selectedFileProvider != nullptr)
                if (const auto file = selectedFileProvider (deckIndex); file.existsAsFile())
                    engine.loadTrackAsync (deckIndex, file);
            break;

        case Action::deckKeyLockToggle:
            if (pressed)
                deck.toggleKeyLock();
            break;

        case Action::deckKeyUp:
            if (pressed)
                deck.setKeyShift (deck.getKeyShift() + 1);
            break;

        case Action::deckKeyDown:
            if (pressed)
                deck.setKeyShift (deck.getKeyShift() - 1);
            break;

        case Action::deckKeyReset:
            if (pressed)
                deck.setKeyShift (0);
            break;

        case Action::deckKeyMatch:
            if (pressed)
                if (const auto leader = engine.findSyncLeader (deckIndex); leader >= 0)
                    engine.matchDeckKey (deckIndex, leader);
            break;

        case Action::deckBrake:
            if (pressed)
                deck.brake();
            break;

        case Action::deckBackspin:
            if (pressed)
                deck.backspin();
            break;

        case Action::deckReverseToggle:
            if (pressed)
                deck.toggleReverse();
            break;

        case Action::deckCensor:
            // Momentary, like a roll: letting go is what brings the music back.
            deck.setCensor (pressed);
            break;

        case Action::deckSelect:
            if (pressed && deckSelectHandler != nullptr)
                deckSelectHandler (deckIndex);
            notify = false;   // the shell redraws itself
            break;

        case Action::deckSwap:
            if (pressed && deckSelectHandler != nullptr)
                deckSelectHandler (-1);
            notify = false;
            break;

        case Action::channelCrossfaderAssign:
            if (pressed)
                mixer.setChannelCrossfaderAssign (deckIndex,
                    message.slot == 0 ? Mixer::CrossfaderAssign::a
                  : message.slot == 2 ? Mixer::CrossfaderAssign::b
                                      : Mixer::CrossfaderAssign::thru);
            break;

        case Action::deckWaveformZoom:
            if (waveformZoomHandler != nullptr)
                waveformZoomHandler (juce::roundToInt (message.value));

            notify = false;   // the waveforms redraw themselves
            break;

        case Action::browseScroll:
            if (browseScrollHandler != nullptr)
                browseScrollHandler (juce::roundToInt (message.value));
            notify = false;   // the browser redraws itself
            break;

        case Action::stemsPrepareSelected:
            if (pressed && prepareStemsHandler != nullptr)
                prepareStemsHandler();
            notify = false;   // the browser's status line follows the queue
            break;

        case Action::stemsPrepareCancel:
            if (pressed)
                engine.cancelStemPreparation();
            notify = false;
            break;

        case Action::deckTempo:
        {
            // 0 is the slow end and 1 the fast end, whichever way the hardware
            // reports them: a mapping's `inverted` flag is where that is
            // settled, not here.
            const auto range = getTempoRange (deckIndex);
            const auto percent = (message.value * 2.0 - 1.0) * range;
            deck.setTempoRatio (1.0 + percent / 100.0);
            break;
        }

        case Action::deckTrim:
            deck.setTrim (message.value * 2.0f);
            break;

        case Action::deckSeek:
            deck.seekToFraction (message.value);
            break;

        case Action::jogTouch:
            deck.setJogTouched (pressed);
            break;

        case Action::jogTurn:
            deck.addJogTicks (message.value);
            notify = false;   // far too frequent to redraw on
            break;

        case Action::hotCue:
            if (const auto mode = getPadMode (deckIndex);
                mode == PadModeCode::cueLoop || mode == PadModeCode::pitchPlay)
            {
                pressHotCueInMode (deckIndex, message.slot, pressed, mode);
            }
            else if (pressed)
            {
                if (isShiftHeld())
                    deck.clearHotCue (message.slot);
                else
                    deck.hotCuePressed (message.slot);
            }
            break;

        case Action::deckSlipToggle:
            if (pressed)
                deck.toggleSlip();
            break;

        case Action::deckTimecodeToggle:
            if (pressed)
                deck.setRecordControlled (! deck.isRecordControlled());
            break;

        case Action::loopIn:
            if (pressed)
                deck.setLoopIn();
            break;

        case Action::loopOut:
            if (pressed)
                deck.setLoopOut();
            break;

        case Action::loopToggle:
            if (pressed)
                deck.toggleLoop();
            break;

        case Action::loopBeats:
            // Sticky: the button that turned a loop on is the button that turns
            // it off again. Pressing a different length while one is running
            // changes to that length rather than stopping, which is what a
            // hand reaching for 4 in the middle of an 8 means.
            if (pressed)
                deck.toggleLoopBeats (loopBeatsForSlot (message.slot));
            break;

        case Action::loopRoll:
            // Momentary: the pad being let go is as much a part of a roll as
            // the pad going down, which is why this one reads the release.
            if (pressed)
                deck.beginLoopRoll (loopBeatsForSlot (message.slot));
            else
                deck.endLoopRoll();
            break;

        case Action::loopHalve:
            if (pressed)
                deck.halveLoop();
            break;

        case Action::loopDouble:
            if (pressed)
                deck.doubleLoop();
            break;

        case Action::loopReloop:
            if (pressed)
                deck.reloop();
            break;

        case Action::beatJumpForward:
            if (pressed)
                deck.beatJump (loopBeatsForSlot (message.slot));
            break;

        case Action::beatJumpBack:
            if (pressed)
                deck.beatJump (-loopBeatsForSlot (message.slot));
            break;

        case Action::deckPreviewToggle:
            if (pressed)
                deck.togglePreview();
            break;

        case Action::deckPreviewForward:
            if (pressed)
                deck.jumpPreview (loopBeatsForSlot (message.slot));
            break;

        case Action::deckPreviewBack:
            if (pressed)
                deck.jumpPreview (-loopBeatsForSlot (message.slot));
            break;

        case Action::deckQuantizeToggle:
            if (pressed)
                deck.toggleQuantize();
            break;

        case Action::deckTapTempo:
            if (pressed)
                deck.tapTempo (juce::Time::getMillisecondCounterHiRes() * 0.001);
            break;

        case Action::gridDownbeatHere:
            if (pressed)
                deck.setDownbeatHere();
            break;

        case Action::gridShiftEarlier:
            if (pressed)
                deck.shiftGrid (-gridShiftSeconds);
            break;

        case Action::gridShiftLater:
            if (pressed)
                deck.shiftGrid (gridShiftSeconds);
            break;

        case Action::hotCueClear:
            // In pitch play, what would clear a cue chooses it instead, as
            // shift does there on the DJ-202: clearing the cue being played
            // would leave every pad silent.
            if (pressed)
            {
                if (getPadMode (deckIndex) == PadModeCode::pitchPlay)
                {
                    if (deck.hasHotCue (message.slot))
                        pitchPlayCue[(size_t) deckIndex].store (message.slot, std::memory_order_relaxed);
                }
                else
                {
                    deck.clearHotCue (message.slot);
                }
            }
            break;

        case Action::padMode:
            changePadMode (deckIndex, juce::roundToInt (message.value * 127.0f));
            notify = false;
            break;

        case Action::padSample:
            if (const auto mode = getPadMode (deckIndex);
                mode == PadModeCode::slicer || mode == PadModeCode::slicerLoop)
            {
                pressSlice (deckIndex, message.slot, pressed, mode == PadModeCode::slicerLoop);
            }
            else if (pressed)
            {
                auto& sampler = engine.getSampler();
                const auto slot = sampler.slotForPad (message.slot);

                if (isShiftHeld())
                    sampler.stop (slot);
                else
                    sampler.trigger (slot);
            }
            break;

        case Action::padParam:
            if (pressed)
            {
                const auto sign = message.slot == 0 ? -1.0 : 1.0;
                const auto mode = getPadMode (deckIndex);
                auto& range = pitchPlayRange[(size_t) deckIndex];

                if (mode == PadModeCode::pitchPlay)
                {
                    // Round the three ranges either way, as Mixxx does.
                    range.store ((range.load (std::memory_order_relaxed) + (sign > 0.0 ? 2 : 1)) % 3,
                                 std::memory_order_relaxed);
                }
                else
                {
                    // In the loop modes this carries a running loop with it,
                    // since a beat jump does; in the others it is a jump.
                    deck.beatJump (sign * getJumpBeats (deckIndex));
                }
            }
            break;

        case Action::padParamShift:
            if (pressed)
            {
                const auto doubling = message.slot != 0;

                if (isLoopFamily (getPadMode (deckIndex)))
                {
                    if (doubling)
                        deck.doubleLoop();
                    else
                        deck.halveLoop();
                }
                else
                {
                    auto& beats = jumpBeats[(size_t) deckIndex];
                    beats.store (juce::jlimit (1.0 / 8.0, 64.0, beats.load (std::memory_order_relaxed) * (doubling ? 2.0 : 0.5)),
                                 std::memory_order_relaxed);
                }
            }
            break;

        case Action::padLoop:
        {
            const auto pad = juce::jlimit (0, 3, message.slot);

            if (pressed)
            {
                // The same four pads, longest first in one mode and shortest
                // first in the other, which is how the DJ-202 prints them.
                if (isRollMode (getPadMode (deckIndex)))
                    deck.beginLoopRoll (1.0 / (double) (1 << pad));
                else
                    deck.toggleLoopBeats ((double) (1 << pad));
            }
            else if (deck.isLoopRolling())
            {
                // Whatever mode the pads are in now: a roll held while the mode
                // changed still ends when the pad lets go.
                deck.endLoopRoll();
            }
            break;
        }

        case Action::channelFader:
            mixer.setChannelFader (deckIndex, message.value);
            break;

        case Action::channelEq:
            mixer.setChannelEq (deckIndex, message.slot, message.value);
            break;

        case Action::channelCue:
            mixer.setChannelCue (deckIndex, pressed);
            break;

        case Action::deckStem:
            deck.setStemGain (static_cast<Stem> (juce::jlimit (0, numStems - 1, message.slot)),
                              message.value);
            break;

        case Action::deckStemToggle:
            if (pressed)
            {
                const auto stem = static_cast<Stem> (juce::jlimit (0, numStems - 1, message.slot));
                deck.setStemGain (stem, deck.getStemGain (stem) > 0.5f ? 0.0f : 1.0f);
            }
            break;

        case Action::deckStemPad:
            // Momentary, like the channel cue: the slot is not clamped, because
            // a pad that does not exist should do nothing, not act as the last.
            deck.holdStemPad (message.slot, pressed);
            break;

        case Action::deckStemPadToggle:
            if (pressed)
                deck.toggleStemPad (message.slot);
            break;

        case Action::deckStemFx:
            if (pressed)
                deck.toggleStemFx();
            break;

        // The slots are not clamped, for the same reason the pads' are not: a
        // choice that does not exist should do nothing, not act as the last.
        case Action::deckStemFxTarget:
            if (pressed)
                deck.setStemFxTarget (static_cast<Stem> (message.slot));
            break;

        case Action::deckStemFxType:
            if (pressed)
                deck.setStemFxType (static_cast<StemEffect::Type> (message.slot));
            break;

        case Action::deckStemFxBeats:
            if (pressed)
                deck.setStemFxBeats (message.slot);
            break;

        case Action::deckStemFxAmount:
            deck.setStemFxAmount (message.value);
            break;

        case Action::samplerTrigger:
            // Shift turns a pad into its own stop button, which is the only way
            // to end a looping slot on hardware with one row of pads.
            // The slot is a pad of the bank on show, as on any controller
            // with one row of pads and a bank button.
            if (pressed)
            {
                auto& sampler = engine.getSampler();
                const auto slot = sampler.slotForPad (message.slot);

                if (shiftHeld.load (std::memory_order_relaxed))
                    sampler.stop (slot);
                else
                    sampler.trigger (slot);
            }
            break;

        case Action::samplerStop:
            if (pressed)
                engine.getSampler().stop (engine.getSampler().slotForPad (message.slot));
            break;

        case Action::samplerBank:
            if (pressed)
                engine.getSampler().setBank (message.slot);
            break;

        case Action::samplerNextBank:
            if (pressed)
                engine.getSampler().setBank ((engine.getSampler().getBank() + 1) % Sampler::numBanks);
            break;

        case Action::samplerGain:
            engine.getSampler().setGain (message.value);
            break;

        case Action::micToggle:
            if (pressed)
                engine.getMic().setEnabled (! engine.getMic().isEnabled());
            break;

        case Action::micGain:
            engine.getMic().setGain (message.value * 2.0f);
            break;

        case Action::micTalkover:
            if (pressed)
                engine.getMic().setTalkover (! engine.getMic().isTalkoverEnabled());
            break;

        case Action::auxToggle:
            if (pressed)
                engine.getAux().setEnabled (! engine.getAux().isEnabled());
            break;

        case Action::auxGain:
            engine.getAux().setGain (message.value * 2.0f);
            break;

        case Action::linkToggle:
            if (pressed)
                engine.getLink().setEnabled (! engine.getLink().isEnabled());
            break;

        case Action::lightBlackout:
            if (pressed)
                engine.getLights().setBlackout (! engine.getLights().isBlackout());
            break;

        case Action::lightProgram:
            if (pressed && juce::isPositiveAndBelow (message.slot, numLightPrograms))
                engine.getLights().setProgram ((LightProgram) message.slot);
            break;

        case Action::lightBrightness:
            engine.getLights().setBrightness (message.value);
            break;

        case Action::lightButton:
            engine.getLights().pressButton (message.slot, pressed);
            break;

        case Action::lightCommand:
            engine.getLights().sendCommand (message.slot, message.value);
            break;

        case Action::channelFilter:
            mixer.setChannelFilter (deckIndex, message.value);
            break;

        case Action::channelEcho:
            mixer.setChannelEcho (deckIndex, message.value);
            break;

        case Action::channelReverb:
            mixer.setChannelReverb (deckIndex, message.value);
            break;

        case Action::channelEchoOutToggle:
            if (pressed)
                mixer.setChannelEchoOut (deckIndex, ! mixer.isChannelEchoOut (deckIndex));
            break;

        case Action::autoGainToggle:
            if (pressed)
                engine.setAutoGainEnabled (! engine.isAutoGainEnabled());
            break;

        case Action::channelFxSelect:
            // A select button decides where the depth knob goes next; it never
            // touches the mixer itself, so there is nothing here for the shell
            // to redraw beyond the light on the button, which refreshFeedback
            // already polls for.
            if (pressed)
                fxDepthTarget[(size_t) deckIndex].store (message.slot == 1 ? 1 : 0,
                                                         std::memory_order_relaxed);
            notify = false;
            break;

        case Action::channelFxDepth:
            if (getFxDepthTarget (deckIndex) == 1)
                mixer.setChannelReverb (deckIndex, message.value);
            else
                mixer.setChannelEcho (deckIndex, message.value);
            break;

        case Action::channelCueToggle:
            if (pressed)
                mixer.toggleChannelCue (deckIndex);
            break;

        case Action::crossfader:
            mixer.setCrossfaderPosition (message.value * 2.0f - 1.0f);
            break;

        case Action::masterGain:
            mixer.setMasterGain (message.value);
            break;

        // The unit is the deck number as sent, not clamped to a deck: there
        // are two units, and a mapping naming a third should do nothing
        // rather than quietly work the second.
        case Action::masterFxToggle:
            if (pressed)
                mixer.getMasterEffects().toggleEnabled (message.deck);
            break;

        case Action::masterFxOn:
            mixer.getMasterEffects().setEnabled (message.deck, pressed);
            break;

        case Action::masterFxWet:
            mixer.getMasterEffects().setWet (message.deck, message.value);
            break;

        case Action::masterFxParam:
            mixer.getMasterEffects().setParam (message.deck, message.slot, message.value);
            break;

        case Action::masterFxType:
            if (pressed && juce::isPositiveAndBelow (message.slot, MasterEffects::numTypes))
                mixer.getMasterEffects().setType (message.deck, (MasterEffects::Type) message.slot);
            break;

        case Action::masterFxNextType:
            if (pressed)
                mixer.getMasterEffects().stepType (message.deck);
            break;

        case Action::cueGain:
            mixer.setCueGain (message.value);
            break;

        case Action::cueMix:
            mixer.setCueMix (message.value);
            break;
    }

    if (notify && onStateChanged != nullptr)
        onStateChanged();
}

} // namespace opendj
