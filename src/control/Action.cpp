/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "control/Action.h"

#include <array>
#include <iterator>

namespace opendj
{

namespace
{
    struct Entry { Action action; const char* name; };

    // One table, read in both directions, so a name can never disagree with
    // itself between the parser and the writer.
    constexpr std::array<Entry, 101> actionNames
    {{
        { Action::deckPlayToggle,   "deck.play_toggle" },
        { Action::deckPlay,         "deck.play" },
        { Action::deckPause,        "deck.pause" },
        { Action::deckCue,          "deck.cue" },
        { Action::deckSync,         "deck.sync" },
        { Action::deckLoadSelected, "deck.load" },
        { Action::deckKeyLockToggle, "deck.keylock_toggle" },
        { Action::deckSlipToggle,   "deck.slip_toggle" },
        { Action::deckTimecodeToggle, "deck.timecode_toggle" },
        { Action::deckKeyUp,        "deck.key_up" },
        { Action::deckKeyDown,      "deck.key_down" },
        { Action::deckKeyReset,     "deck.key_reset" },
        { Action::deckKeyMatch,     "deck.key_match" },
        { Action::deckBrake,        "deck.brake" },
        { Action::deckBackspin,     "deck.backspin" },
        { Action::deckReverseToggle, "deck.reverse_toggle" },
        { Action::deckCensor,       "deck.censor" },
        { Action::deckSelect,       "deck.select" },
        { Action::deckSwap,         "deck.swap" },
        { Action::deckPreviewToggle, "deck.preview_toggle" },
        { Action::deckPreviewForward, "deck.preview_forward" },
        { Action::deckPreviewBack,  "deck.preview_back" },
        { Action::deckTempo,        "deck.tempo" },
        { Action::deckTrim,         "deck.trim" },
        { Action::deckSeek,         "deck.seek" },
        { Action::deckStem,         "deck.stem" },
        { Action::deckStemToggle,   "deck.stem_toggle" },
        { Action::deckStemPad,      "deck.stem_pad" },
        { Action::deckStemPadToggle, "deck.stem_pad_toggle" },
        { Action::deckStemFx,       "deck.stem_fx" },
        { Action::deckStemFxTarget, "deck.stem_fx_target" },
        { Action::deckStemFxType,   "deck.stem_fx_type" },
        { Action::deckStemFxBeats,  "deck.stem_fx_beats" },
        { Action::deckStemFxAmount, "deck.stem_fx_amount" },
        { Action::jogTouch,         "jog.touch" },
        { Action::jogTurn,          "jog.turn" },
        { Action::hotCue,           "pad.hotcue" },
        { Action::hotCueClear,      "pad.hotcue_clear" },
        { Action::padMode,          "pad.mode" },
        { Action::padLoop,          "pad.loop" },
        { Action::padSample,        "pad.sample" },
        { Action::padParam,         "pad.param" },
        { Action::padParamShift,    "pad.param_shift" },
        { Action::loopIn,           "loop.in" },
        { Action::loopOut,          "loop.out" },
        { Action::loopToggle,       "loop.toggle" },
        { Action::loopBeats,        "loop.beats" },
        { Action::loopRoll,         "loop.roll" },
        { Action::loopHalve,        "loop.halve" },
        { Action::loopDouble,       "loop.double" },
        { Action::loopReloop,       "loop.reloop" },
        { Action::beatJumpForward,  "deck.beatjump_forward" },
        { Action::beatJumpBack,     "deck.beatjump_back" },
        { Action::deckQuantizeToggle, "deck.quantize_toggle" },
        { Action::deckTapTempo,     "deck.tap_tempo" },
        { Action::gridDownbeatHere, "grid.downbeat_here" },
        { Action::gridShiftEarlier, "grid.shift_earlier" },
        { Action::gridShiftLater,   "grid.shift_later" },
        { Action::channelFader,     "mixer.fader" },
        { Action::channelEq,        "mixer.eq" },
        { Action::channelCueToggle, "mixer.cue_toggle" },
        { Action::channelCue,       "mixer.cue" },
        { Action::channelFilter,    "mixer.filter" },
        { Action::channelEcho,      "mixer.echo" },
        { Action::channelReverb,    "mixer.reverb" },
        { Action::channelEchoOutToggle, "mixer.echo_out_toggle" },
        { Action::autoGainToggle,   "mixer.auto_gain_toggle" },
        { Action::channelFxSelect,  "mixer.fx_select" },
        { Action::channelFxDepth,   "mixer.fx_depth" },
        { Action::channelCrossfaderAssign, "mixer.crossfader_assign" },
        { Action::crossfader,       "mixer.crossfader" },
        { Action::masterGain,       "mixer.master" },
        { Action::cueGain,          "mixer.phones" },
        { Action::cueMix,           "mixer.cue_mix" },
        { Action::masterFxToggle,   "master_fx.toggle" },
        { Action::masterFxOn,       "master_fx.on" },
        { Action::masterFxWet,      "master_fx.wet" },
        { Action::masterFxParam,    "master_fx.param" },
        { Action::masterFxType,     "master_fx.type" },
        { Action::masterFxNextType, "master_fx.next_type" },
        { Action::samplerTrigger,   "sampler.trigger" },
        { Action::samplerStop,      "sampler.stop" },
        { Action::samplerBank,      "sampler.bank" },
        { Action::samplerNextBank,  "sampler.next_bank" },
        { Action::samplerGain,      "sampler.gain" },
        { Action::micToggle,        "mic.toggle" },
        { Action::micGain,          "mic.gain" },
        { Action::micTalkover,      "mic.talkover" },
        { Action::auxToggle,        "aux.toggle" },
        { Action::auxGain,          "aux.gain" },
        { Action::linkToggle,       "link.toggle" },
        { Action::lightBlackout,    "lights.blackout" },
        { Action::lightProgram,     "lights.program" },
        { Action::lightBrightness,  "lights.brightness" },
        { Action::lightButton,      "lights.button" },
        { Action::lightCommand,     "lights.command" },
        { Action::deckWaveformZoom, "deck.waveform_zoom" },
        { Action::browseScroll,     "browse.scroll" },
        { Action::stemsPrepareSelected, "stems.prepare_selected" },
        { Action::stemsPrepareCancel, "stems.prepare_cancel" },
        { Action::shift,            "modifier.shift" }
    }};
}

juce::String toString (Action action)
{
    for (const auto& entry : actionNames)
        if (entry.action == action)
            return entry.name;

    return "none";
}

Action actionFromString (const juce::String& name)
{
    for (const auto& entry : actionNames)
        if (name == entry.name)
            return entry.action;

    return Action::none;
}

double loopBeatsForSlot (int slot)
{
    // A quarter beat up to thirty-two, doubling each step. Short enough at one
    // end to stutter a single hit, long enough at the other to hold a phrase.
    constexpr double lengths[] = { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0, 32.0 };
    constexpr auto count = static_cast<int> (std::size (lengths));

    return lengths[juce::jlimit (0, count - 1, slot)];
}

bool actionTakesDeck (Action action)
{
    switch (action)
    {
        case Action::none:
        case Action::shift:
        case Action::deckSwap:
        case Action::deckWaveformZoom:
        case Action::crossfader:
        case Action::masterGain:
        case Action::cueGain:
        case Action::cueMix:
        case Action::autoGainToggle:
        case Action::samplerTrigger:
        case Action::samplerStop:
        case Action::samplerBank:
        case Action::samplerNextBank:
        case Action::samplerGain:
        case Action::micToggle:
        case Action::micGain:
        case Action::micTalkover:
        case Action::auxToggle:
        case Action::auxGain:
        case Action::linkToggle:
        case Action::lightBlackout:
        case Action::lightProgram:
        case Action::lightBrightness:
        case Action::lightButton:
        case Action::lightCommand:
        case Action::browseScroll:
        case Action::stemsPrepareSelected:
        case Action::stemsPrepareCancel:
            return false;

        default:
            return true;
    }
}

bool actionTakesSlot (Action action)
{
    switch (action)
    {
        case Action::deckStem:
        case Action::deckStemToggle:
        case Action::deckStemPad:
        case Action::deckStemPadToggle:
        case Action::deckStemFxTarget:
        case Action::deckStemFxType:
        case Action::deckStemFxBeats:
        case Action::hotCue:
        case Action::hotCueClear:
        case Action::padLoop:
        case Action::padSample:
        case Action::padParam:
        case Action::padParamShift:
        case Action::loopBeats:
        case Action::loopRoll:
        case Action::beatJumpForward:
        case Action::beatJumpBack:
        case Action::deckPreviewForward:
        case Action::deckPreviewBack:
        case Action::channelEq:
        case Action::channelFxSelect:
        case Action::channelCrossfaderAssign:
        case Action::masterFxParam:
        case Action::masterFxType:
        case Action::samplerTrigger:
        case Action::samplerStop:
        case Action::samplerBank:
        case Action::lightProgram:
        case Action::lightButton:
        case Action::lightCommand:
            return true;

        default:
            return false;
    }
}

bool isContinuous (Action action)
{
    switch (action)
    {
        case Action::deckTempo:
        case Action::deckTrim:
        case Action::deckSeek:
        case Action::deckStem:
        case Action::deckStemFxAmount:
        case Action::jogTurn:
        case Action::channelFader:
        case Action::channelEq:
        case Action::channelFilter:
        case Action::channelEcho:
        case Action::channelReverb:
        case Action::channelFxDepth:
        case Action::crossfader:
        case Action::masterGain:
        case Action::cueGain:
        case Action::cueMix:
        case Action::masterFxWet:
        case Action::masterFxParam:
        case Action::samplerGain:
        case Action::micGain:
        case Action::auxGain:
        case Action::lightBrightness:
        case Action::lightCommand:
        case Action::padMode:       // a code carried in the velocity, not a press
        case Action::deckWaveformZoom:
        case Action::browseScroll:
            return true;

        default:
            return false;
    }
}

} // namespace opendj
