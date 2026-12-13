#!/usr/bin/env python3
"""Turn Mixxx controller mappings into OpenDJ ones.

    python scripts/import-mixxx-mapping.py [--source DIR] [--out DIR] [model ...]

This is a developer's tool. OpenDJ reads the JSON it writes and never runs this,
and the JSON is committed, so a change to a generated mapping belongs here rather
than in the file.

A Mixxx mapping is XML that binds MIDI messages to Mixxx's own controls, plus
JavaScript for whatever a plain binding cannot do. The XML can be translated
mechanically. The JavaScript cannot, so each model below has a table saying what
the script functions it uses amount to in OpenDJ, written by reading that script.
Anything with no translation is listed in the mapping's description rather than
quietly dropped.

Mixxx's mappings are GPLv2 or later, which OpenDJ's GPLv3 or later can take in.
Their authors are credited in each file.

Files come from the commit named below, so the output is reproducible. Give
--source a checkout's res/controllers folder to read from that instead.
"""

import argparse
import json
import re
import sys
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

MIXXX_COMMIT = "64c1cbec91a86bf72fdbaedd5cf750275b29a729"
MIXXX_URL = "https://raw.githubusercontent.com/mixxxdj/mixxx/" + MIXXX_COMMIT + "/res/controllers/"

# The lengths OpenDJ's loop and beat jump slots stand for: loopBeatsForSlot().
BEAT_SLOTS = {"0.25": 0, "0.5": 1, "1": 2, "2": 3, "4": 4, "8": 5, "16": 6, "32": 7}

# Actions that belong to the whole mix, so "deck" would mean nothing.
GLOBAL_ACTIONS = {
    "modifier.shift", "mixer.crossfader", "mixer.master", "mixer.phones", "mixer.cue_mix",
    "browse.scroll", "sampler.trigger", "sampler.stop", "sampler.gain",
}

# Which of Mixxx's outputs reports what, for the actions OpenDJ can light.
# A key may contain {n}, the hot cue number.
LIGHTS = {
    "deck.play_toggle": ["play_indicator", "play"],
    "deck.cue": ["cue_indicator"],
    "deck.sync": ["sync_enabled"],
    "deck.keylock_toggle": ["keylock"],
    "deck.quantize_toggle": ["quantize"],
    "mixer.cue_toggle": ["pfl"],
    "pad.hotcue": ["hotcue_{n}_enabled", "hotcue_{n}_status"],
}

CHANNEL_KEYS = {
    "play": ("deck.play_toggle", "play"),
    "cue_default": ("deck.cue", "cue"),
    "sync_enabled": ("deck.sync", "sync"),
    "keylock": ("deck.keylock_toggle", "key lock"),
    "quantize": ("deck.quantize_toggle", "quantize"),
    "slip_enabled": ("deck.slip_toggle", "slip"),
    "reverseroll": ("deck.censor", "censor"),
    "bpm_tap": ("deck.tap_tempo", "tap tempo"),
    "LoadSelectedTrack": ("deck.load", "load"),
    "volume": ("mixer.fader", "fader"),
    "pregain": ("deck.trim", "trim"),
    "rate": ("deck.tempo", "tempo fader"),
    "pfl": ("mixer.cue_toggle", "headphone cue"),
    "loop_in": ("loop.in", "loop in"),
    "loop_out": ("loop.out", "loop out"),
    "loop_halve": ("loop.halve", "loop halve"),
    "loop_double": ("loop.double", "loop double"),
    # Not loop.reloop, which can only start a loop. This button has to end one too.
    "reloop_toggle": ("loop.toggle", "loop on/off"),
    "reloop_exit": ("loop.toggle", "loop on/off"),
}

MASTER_KEYS = {
    "crossfader": ("mixer.crossfader", "Crossfader"),
    "gain": ("mixer.master", "Master level"),
    "headGain": ("mixer.phones", "Headphone level"),
    "headMix": ("mixer.cue_mix", "Headphone mix"),
}


def number(text):
    return int(text.strip(), 0)


def deck_of(group):
    match = re.fullmatch(r"\[Channel(\d)\]", group or "")
    return int(match[1]) - 1 if match else None


def translate_direct(group, key):
    """What a plain, script-free Mixxx binding means in OpenDJ, or None."""
    deck = deck_of(group)

    if deck is not None:
        if key in CHANNEL_KEYS:
            action, label = CHANNEL_KEYS[key]
            return {"action": action, "label": label, "deck": deck}

        if match := re.fullmatch(r"hotcue_(\d+)_(activate|clear)", key):
            if int(match[1]) <= 8:
                activate = match[2] == "activate"
                return {"action": "pad.hotcue" if activate else "pad.hotcue_clear",
                        "label": ("hot cue " if activate else "clear hot cue ") + match[1],
                        "deck": deck, "slot": int(match[1]) - 1, "hotcue": int(match[1])}

        if match := re.fullmatch(r"beatloop_([\d.]+)_(toggle|activate)", key):
            if match[1] in BEAT_SLOTS:
                return {"action": "loop.beats", "label": "loop " + match[1],
                        "deck": deck, "slot": BEAT_SLOTS[match[1]]}

        if match := re.fullmatch(r"beatlooproll_([\d.]+)_activate", key):
            if match[1] in BEAT_SLOTS:
                return {"action": "loop.roll", "label": "roll " + match[1],
                        "deck": deck, "slot": BEAT_SLOTS[match[1]]}

        # A jump of beatjump_size, which other controls halve and double. With no
        # pad mode reported, pad.param and pad.param_shift are exactly that pair.
        if key in ("beatjump_forward", "beatjump_backward"):
            forward = key.endswith("forward")
            return {"action": "pad.param", "label": "jump " + ("forward" if forward else "back"),
                    "deck": deck, "slot": int(forward)}

        if match := re.fullmatch(r"beatjump_([\d.]+)_(forward|backward)", key):
            if match[1] in BEAT_SLOTS:
                forward = match[2] == "forward"
                return {"action": "deck.beatjump_forward" if forward else "deck.beatjump_back",
                        "label": "jump " + ("forward " if forward else "back ") + match[1],
                        "deck": deck, "slot": BEAT_SLOTS[match[1]]}

        return None

    if match := re.fullmatch(r"\[EqualizerRack1_\[Channel(\d)\]_Effect1\]", group or ""):
        if band := re.fullmatch(r"parameter([123])", key):
            slot = int(band[1]) - 1
            return {"action": "mixer.eq", "label": ("EQ low", "EQ mid", "EQ high")[slot],
                    "deck": int(match[1]) - 1, "slot": slot}
        return None

    if match := re.fullmatch(r"\[QuickEffectRack1_\[Channel(\d)\]\]", group or ""):
        if key == "super1":
            return {"action": "mixer.filter", "label": "filter", "deck": int(match[1]) - 1}
        return None

    if group in ("[Master]", "[Main]") and key in MASTER_KEYS:
        action, label = MASTER_KEYS[key]
        return {"action": action, "label": label}

    if group == "[Library]" and key in ("MoveVertical", "ScrollVertical"):
        # Mixxx reads these as signed seven-bit however the binding is marked.
        return {"action": "browse.scroll", "label": "Browse", "mode": "relative_twos"}

    if match := re.fullmatch(r"\[Sampler(\d+)\]", group or ""):
        # OpenDJ has eight pads to a bank, so a second row reaches the same eight.
        slot = (int(match[1]) - 1) % 8
        if key in ("cue_gotoandplay", "start_play"):
            return {"action": "sampler.trigger", "label": f"Sampler {slot + 1}", "slot": slot}
        if key in ("cue_gotoandstop", "stop"):
            return {"action": "sampler.stop", "label": f"Sampler {slot + 1} stop", "slot": slot}
        return None

    # Mixxx has racks of three effects. OpenDJ has one effect in each of two
    # units, so the first effect of the first two units is what lines up.
    if match := re.fullmatch(r"\[EffectRack1_EffectUnit([12])_Effect1\]", group or ""):
        unit = int(match[1]) - 1
        if key == "enabled":
            return {"action": "master_fx.toggle", "label": f"FX {unit + 1} on/off", "deck": unit}
        if key == "next_effect":
            return {"action": "master_fx.next_type", "label": f"FX {unit + 1} next", "deck": unit}
        if key == "meta":
            return {"action": "master_fx.param", "label": f"FX {unit + 1} amount", "deck": unit, "slot": 0}
        return None

    if match := re.fullmatch(r"\[EffectRack1_EffectUnit([12])\]", group or ""):
        unit = int(match[1]) - 1
        if key == "mix":
            return {"action": "master_fx.wet", "label": f"FX {unit + 1} wet", "deck": unit}
        if key == "super1":
            return {"action": "master_fx.param", "label": f"FX {unit + 1} amount", "deck": unit, "slot": 0}

    return None


#==============================================================================
# What the scripts do
#==============================================================================

JOG_TOUCH = {"action": "jog.touch", "label": "platter touch"}
JOG_OFFSET = {"action": "jog.turn", "label": "platter", "mode": "relative_offset"}
JOG_TWOS = {"action": "jog.turn", "label": "platter", "mode": "relative_twos"}
SHIFT = {"action": "modifier.shift", "label": "Shift"}


def pioneer_pad(control):
    """Pads whose script works out what to do from which pad it was."""
    if control.function == "beatjumpPadPressed":
        pad = control.number - 0x20
        slot = 2 + pad // 2             # pads run 1, 1, 2, 2, 4, 4, 8, 8 beats
        forward = pad % 2 == 1
        return {"action": "deck.beatjump_forward" if forward else "deck.beatjump_back",
                "label": "jump " + ("forward " if forward else "back ") + str(2 ** (pad // 2)),
                "deck": 0 if control.status == 0x97 else 1, "slot": slot}

    if control.function == "samplerPadPressed":
        return translate_direct(control.group, "cue_gotoandplay")

    if control.function == "samplerPadShiftPressed":
        return translate_direct(control.group, "cue_gotoandstop")

    if control.function == "stemMutePadPressed":
        slot = control.number - 0x40    # Mixxx and OpenDJ both number stems drums, bass, other, vocals
        return {"action": "deck.stem_toggle", "label": f"stem {slot + 1} mute",
                "deck": 0 if control.status == 0x97 else 1, "slot": slot}

    return None


PIONEER = {
    "shiftPressed": SHIFT,
    "jogTouch": JOG_TOUCH,      # both notes: the shifted one is what a release sends if Shift went down meanwhile
    "jogTurn": JOG_OFFSET,
    "jogSearch": JOG_OFFSET,
    "tempoSliderMSB": {"action": "deck.tempo", "label": "tempo fader", "pair": "msb", "inverted": True},
    "tempoSliderLSB": {"action": "deck.tempo", "label": "tempo fader", "pair": "lsb", "inverted": True},
    "syncPressed": {"action": "deck.sync", "label": "sync"},
    "toggleQuantize": {"action": "deck.quantize_toggle", "label": "quantize"},
    "quickJumpForward": {"action": "deck.beatjump_forward", "label": "jump forward 32", "slot": 7},
    "quickJumpBack": {"action": "deck.beatjump_back", "label": "jump back 32", "slot": 7},
    "cueLoopCallLeft": {"action": "loop.halve", "label": "loop halve"},
    "cueLoopCallRight": {"action": "loop.double", "label": "loop double"},
    "beatFxOnOffPressed": {"action": "master_fx.toggle", "label": "Beat FX on/off", "deck": 0},
    "beatFxSelectPressed": {"action": "master_fx.next_type", "label": "Beat FX next", "deck": 0},
    "beatFxLevelDepthRotate": {"action": "master_fx.wet", "label": "Beat FX level", "deck": 0},
    "beatjumpPadPressed": pioneer_pad,
    "samplerPadPressed": pioneer_pad,
    "samplerPadShiftPressed": pioneer_pad,
    "stemMutePadPressed": pioneer_pad,
}

HERCULES = {
    "wheelTouch": JOG_TOUCH,
    "wheelTouchShift": JOG_TOUCH,
    "scratchWheel": JOG_TWOS,
    "scratchWheelShift": JOG_TWOS,
    "bendWheel": JOG_TWOS,
    "jogWheel": JOG_TWOS,
}

# Hercules sends each deck on two MIDI channels, the second while Shift is held.
HERCULES_DECKS = {1: 0, 2: 1, 4: 0, 5: 1}

MC4000 = {
    "platterTouch": JOG_TOUCH,
    "jogWheel": JOG_TWOS,
    "samplerLevel": {"action": "sampler.gain", "label": "Sampler level"},
}

MIXAGE = {
    "handleShift": SHIFT,
    "wheelTouch": JOG_TOUCH,
    "wheelTurn": JOG_OFFSET,
    "handlePlay": {"action": "deck.play_toggle", "label": "play"},
    "handleTrackLoading": {"action": "deck.load", "label": "load"},
    "handleLoop": {"action": "loop.beats", "label": "loop", "slot": BEAT_SLOTS["4"]},
    "handleLoopIn": {"action": "loop.in", "label": "loop in"},
    "handleLoopOut": {"action": "loop.out", "label": "loop out"},
    "handleReloop": {"action": "loop.toggle", "label": "loop on/off"},
    "handleFilter": {"action": "mixer.filter", "label": "filter"},
    "handleFxPress": {"action": "master_fx.toggle", "label": "FX on/off", "unit_from_deck": True},
    "nextEffect": {"action": "master_fx.next_type", "label": "FX next", "unit_from_deck": True},
    "handleFxAmount": {"action": "master_fx.param", "label": "FX amount", "slot": 0, "unit_from_deck": True},
    "selectTrack": {"action": "browse.scroll", "label": "Browse", "mode": "relative_offset"},
}


# Numark Mixtrack Platinum FX and Hercules DJControl Inpulse 500 are written with
# Mixxx's components library: nearly every key ends in ".input", so the part of
# the key before it says which control it is, and one callable reads that.

def mixtrack_deck(binding):
    match = re.search(r"\.deck\[(\d)\]\.", binding.key)
    return int(match[1]) if match else binding.status & 0x0F


def mixtrack_input(binding):
    """A components-library control: the part of the key before .input says which."""
    part = binding.key.split(".")[-2]
    deck = mixtrack_deck(binding)
    channel = f"[Channel{deck + 1}]"
    n = binding.number

    plain = {
        "playButton": (channel, "play"),
        "pflButton": (channel, "pfl"),
        "loadButton": (channel, "LoadSelectedTrack"),
        "volume": (channel, "volume"),
        "gain": (channel, "pregain"),
        "treble": (f"[EqualizerRack1_{channel}_Effect1]", "parameter3"),
        "mid": (f"[EqualizerRack1_{channel}_Effect1]", "parameter2"),
        "bass": (f"[EqualizerRack1_{channel}_Effect1]", "parameter1"),
        "filter": (f"[QuickEffectRack1_{channel}]", "super1"),
        "mainGain": ("[Master]", "gain"),
        "cueGain": ("[Master]", "headGain"),
        "cueMix": ("[Master]", "headMix"),
    }

    if part in plain:
        return translate_direct(*plain[part])

    by_note = {
        ("cueButton", 0x01): (channel, "cue_default"),
        ("syncButton", 0x02): (channel, "sync_enabled"),
        ("syncButton", 0x03): (channel, "quantize"),       # shift
        ("pitchBendUp", 0x2B): (channel, "keylock"),       # shift
        ("loop", 0x41): (channel, "reloop_toggle"),        # shift
        ("loopHalf", 0x34): (channel, "loop_halve"),
        ("loopHalf", 0x36): (channel, "loop_in"),          # shift
        ("loopDouble", 0x35): (channel, "loop_double"),
        ("loopDouble", 0x37): (channel, "loop_out"),       # shift
    }

    if (part, n) in by_note:
        return translate_direct(*by_note[(part, n)])

    if (part, n) == ("loop", 0x40):
        return {"action": "loop.beats", "label": "loop", "deck": deck, "slot": BEAT_SLOTS["4"]}

    # One knob bound to both units' mix: the first unit takes it.
    if part == "dryWetKnob" and binding.group == "[EffectRack1_EffectUnit1]":
        return translate_direct("[EffectRack1_EffectUnit1]", "mix")

    return None


def mixtrack_pad(binding):
    """Pads 0x14-0x1B, and 0x1C-0x23 for the same pads with shift."""
    pad = (binding.number - 0x14) % 8 + 1
    channel = f"[Channel{mixtrack_deck(binding) + 1}]"
    return translate_direct(channel, f"hotcue_{pad}_" + ("activate" if binding.number < 0x1C else "clear"))


def mixtrack_effect1(binding):
    unit = int(re.search(r"effect\[(\d)\]", binding.key)[1]) + 1
    return translate_direct(f"[EffectRack1_EffectUnit{unit}_Effect1]", "enabled")


def mixtrack_tempo(half):
    def spec(binding):
        return {"action": "deck.tempo", "label": "tempo fader", "pair": half, "inverted": True,
                "deck": mixtrack_deck(binding)}
    return spec


MIXTRACK_PLATINUM_FX = {
    "input": mixtrack_input,
    "padPress": mixtrack_pad,
    "effect1": mixtrack_effect1,
    "inputMSB": mixtrack_tempo("msb"),
    "inputLSB": mixtrack_tempo("lsb"),
    "wheelTouch": JOG_TOUCH,
    "wheelTurn": JOG_TWOS,
    "shiftToggle": SHIFT,
    # deckSwitch is left out. Mixxx's own comment says the controller answers a
    # deck button with a press for the deck it leaves as well, at a value the
    # script tells apart and OpenDJ would not, so the screen could land on the
    # wrong deck. Decks C and D have channels of their own and need no select.
}

MIXTRACK_PLATINUM_FX_LIGHTS = [
    (f"[Channel{deck + 1}]", key, 0x90 + deck, note)
    for deck in range(4)
    for key, note in (("play_indicator", 0x00), ("cue_indicator", 0x01), ("sync_enabled", 0x02),
                      ("quantize", 0x03), ("pfl", 0x1B))
] + [
    (f"[Channel{deck + 1}]", f"hotcue_{pad + 1}_enabled", 0x94 + deck, 0x14 + pad)
    for deck in range(4)
    for pad in range(8)
] + [
    # The XML names deck 4's cue button (0x93 0x01) [Channel3], and a light is
    # looked up by the binding's group.
    ("[Channel3]", "cue_indicator", 0x93, 0x01),
]


# Channel to deck: 1/2 decks, 4/5 the same with Shift, 6/7 the pads.
INPULSE_500_DECKS = {1: 0, 2: 1, 4: 0, 5: 1, 6: 0, 7: 1}

_INPULSE_500_KEY = re.compile(r"DJCi500\.deck([AB])\.(\w+)(?:\[(\d+)\])?\.(\w+)")
_FRACTIONS = ["0.125", "0.25", "0.5", "1", "2", "4", "8", "16"]
_SHIFT_FRACTIONS = ["0.03125", "0.0625", "32", "64", "128", "256", "512", "512"]
_JUMPS = ["1", "1", "2", "2", "4", "4", "8", "8"]
_JUMPS_SHIFT = ["16", "16", "32", "32", "64", "64", "128", "128"]

# (unshifted, shifted) Mixxx keys of the deck buttons; None where OpenDJ has nothing.
_INPULSE_500_BUTTONS = {
    "playButton": ("play", None),                    # shift: play_stutter
    "cueButton": ("cue_default", None),              # shift: start_play
    "syncButton": ("sync_enabled", "sync_key"),
    "pflButton": ("pfl", "pfl"),
    "loadButton": ("LoadSelectedTrack", None),       # shift: eject
    "slipButton": ("slip_enabled", "slip_enabled"),
    "quantButton": ("quantize", "keylock"),
    "loopInButton": ("loop_in", None),               # shift: loop_in_goto
    "loopOutButton": ("loop_out", None),             # shift: loop_out_goto
    "loopEncoderPush": ("reloop_toggle", "beatloop_4_activate"),
}

# Faders and knobs: the action each wraps.
_INPULSE_500_POTS = {
    "volume": {"action": "mixer.fader", "label": "fader"},
    "gainKnob": {"action": "deck.trim", "label": "trim"},
    "pitchFader": {"action": "deck.tempo", "label": "tempo fader"},
    "filterKnob": {"action": "mixer.filter", "label": "filter"},
}


def inpulse500_component(binding):
    """A components-library control of the Inpulse 500 script."""
    match = _INPULSE_500_KEY.fullmatch(binding.key)

    if match is None:
        return None

    component, index, method = match[2], int(match[3] or 0), match[4]
    channel = binding.status & 0x0F
    deck = INPULSE_500_DECKS.get(channel)

    if deck is None:
        return None

    group = f"[Channel{deck + 1}]"
    shifted = channel in (4, 5)
    pad = binding.number & 0x0F          # 0-7 unshifted, 8-15 with Shift
    pad_shifted = pad >= 8

    def on_deck(spec):
        if spec is not None:
            spec["deck"] = deck
        return spec

    if component == "shiftButton":
        return dict(SHIFT)

    if component == "jogWheel" or component == "jogWheelShift":
        if method == "inputTouch":
            return on_deck(dict(JOG_TOUCH))
        if method == "inputWheel":
            return on_deck(dict(JOG_TWOS))
        return None

    if method in ("inputMSB", "inputLSB"):
        half = "msb" if method == "inputMSB" else "lsb"
        if component == "eqKnob":
            spec = translate_direct(f"[EqualizerRack1_{group}_Effect1]", f"parameter{index}")
        elif component in _INPULSE_500_POTS:
            spec = dict(_INPULSE_500_POTS[component])
        else:
            return None
        spec["pair"] = half
        return on_deck(spec)

    if component in _INPULSE_500_POTS:          # the filter, seven-bit
        return on_deck(dict(_INPULSE_500_POTS[component]))

    if component in _INPULSE_500_BUTTONS:
        key = _INPULSE_500_BUTTONS[component][1 if shifted else 0]
        if key == "sync_key":
            return on_deck({"action": "deck.key_match", "label": "key match"})
        return on_deck(translate_direct(group, key)) if key else None

    if component == "hotcueButtons":
        return on_deck(translate_direct(group, f"hotcue_{index}_{'clear' if pad_shifted else 'activate'}"))

    if component == "loopButtons":
        return on_deck(translate_direct(group, f"beatloop_{_FRACTIONS[index - 1]}_toggle"))

    if component == "loopShiftButtons":
        return on_deck(translate_direct(group, f"beatloop_{_SHIFT_FRACTIONS[index - 1]}_toggle"))

    if component == "rollButtons":
        return on_deck(translate_direct(group, f"beatlooproll_{_FRACTIONS[index - 1]}_activate"))

    if component == "beatJumpButtons":
        size = (_JUMPS_SHIFT if pad_shifted else _JUMPS)[index - 1]
        way = "forward" if index % 2 == 0 else "backward"
        return on_deck(translate_direct(group, f"beatjump_{size}_{way}"))

    if component == "samplerButtons":
        # The XML's group is the sampler, [Sampler1] to [Sampler8].
        return translate_direct(f"[Sampler{index}]", "stop" if pad_shifted else "cue_gotoandplay")

    if component == "pitchDownSemiTone":
        return on_deck({"action": "deck.key_down", "label": "key down"})

    if component == "pitchUpSemiTone":
        return on_deck({"action": "deck.key_up", "label": "key up"})

    if component == "effectButtons" and index == 1:
        # Effect 1 of unit 1 on the left, of unit 2 on the right.
        unit = f"[EffectRack1_EffectUnit{deck + 1}_Effect1]"
        return translate_direct(unit, "next_effect" if pad_shifted else "enabled")

    # vinylButton, loopEncoder, padSelectButtons, slicerButtons, pitchDownTone,
    # pitchUpTone, pitchSlider*, the other effectButtons: see NOTES.
    return None


INPULSE_500 = {
    "input": inpulse500_component,
    "inputMSB": inpulse500_component,
    "inputLSB": inpulse500_component,
    "inputTouch": inpulse500_component,
    "inputWheel": inpulse500_component,
    "crossfader": {"action": "mixer.crossfader", "label": "Crossfader"},
    "moveLibrary": {"action": "browse.scroll", "label": "Browse", "mode": "relative_twos"},
    # deckSelector, crossfaderEnable, crossfaderSetCurve: nothing to reach.
}

# The LEDs the script's components light, which the XML's <outputs> leaves out.
INPULSE_500_LIGHTS = [
    (f"[Channel{d}]", key, 0x90 + d, note)
    for d in (1, 2)
    for key, note in (("play_indicator", 0x07), ("cue_indicator", 0x06), ("sync_enabled", 0x05),
                      ("pfl", 0x0C), ("quantize", 0x02))
] + [
    (f"[Channel{d}]", f"hotcue_{n}_status", 0x95 + d, n - 1)
    for d in (1, 2)
    for n in range(1, 9)
]


SB3_JOG_SHIFT = dict(JOG_OFFSET, label="platter (shift)")
SB3_RING = dict(JOG_OFFSET, label="jog ring")
SB3_RING_SHIFT = dict(JOG_OFFSET, label="jog ring (shift)")

# Pad 0x50 + i rolls this many beats; None where OpenDJ has no slot that short.
SB3_ROLLS = [None, None, "0.25", "0.5", "1", "2", "4", "8"]

SB3_EQ_LABELS = ("EQ low", "EQ mid", "EQ high")


def sb3_deck(group):
    """0 to 3 from [Channel1] to [Channel4]."""
    return int(group.strip("[]")[-1]) - 1


def sb3_button(binding):
    """Components buttons, whose script function is always "input"."""
    key, note = binding.key, binding.number

    if ".playButton." in key:
        if note == 0x0B:
            return {"action": "deck.play_toggle", "label": "play"}
        return {"action": "deck.censor", "label": "reverse"}             # SHIFT, 0x47

    if ".cueButton." in key:
        if note == 0x0C:
            return {"action": "deck.cue", "label": "cue"}
        return None                                                         # SHIFT: start_stop

    if ".syncButton." in key:
        if note == 0x58:
            return {"action": "deck.sync", "label": "sync"}
        return {"action": "deck.quantize_toggle", "label": "quantize"}     # SHIFT, 0x5C

    if match := re.search(r"effectUnit\[(\d)\]\.button\[(\d)\]", key):
        unit, button = int(match[1]) - 1, int(match[2])
        if button == 1:
            return {"action": "master_fx.toggle", "label": f"FX {unit + 1} on/off", "deck": unit}
        return None                                                         # effects 2 and 3, focus

    return None


def sb3_fourteen(binding):
    """Components Pots, sent as a coarse and a fine CC."""
    key = binding.key
    pair = "msb" if binding.function == "inputMSB" else "lsb"

    if ".tempoFader." in key:
        if binding.number in (0x00, 0x20):
            return {"action": "deck.tempo", "label": "tempo fader", "pair": pair}
        # SHIFT 0x05/0x25: the same fader, sent on its own pair while SHIFT is held.
        return {"action": "deck.tempo", "label": "tempo fader (shift)", "pair": pair}

    if ".gainKnob." in key:
        return {"action": "deck.trim", "label": "trim", "pair": pair}

    if match := re.search(r"\.eqKnob\[(\d)\]\.", key):
        slot = int(match[1]) - 1
        return {"action": "mixer.eq", "label": SB3_EQ_LABELS[slot], "slot": slot, "pair": pair}

    if ".quickEffectKnob." in key:
        return {"action": "mixer.filter", "label": "filter", "pair": pair}

    if match := re.search(r"effectUnit\[(\d)\]\.(knob|shiftKnob)\.", key):
        unit = int(match[1]) - 1
        if match[2] == "knob":
            return {"action": "master_fx.wet", "label": f"FX {unit + 1} wet", "deck": unit, "pair": pair}
        return {"action": "master_fx.param", "label": f"FX {unit + 1} amount", "deck": unit, "slot": 0,
                "pair": pair}

    return None


def sb3_roll(binding):
    beats = SB3_ROLLS[binding.number - 0x50]

    if beats is None:
        return None

    return {"action": "loop.roll", "label": "roll " + beats, "slot": BEAT_SLOTS[beats]}


def sb3_other_side_cue(binding):
    """SHIFT with a headphone CUE button reaches the other deck on that side."""
    other = (2, 3, 0, 1)[sb3_deck(binding.group)]
    return {"action": "mixer.cue_toggle", "label": "headphone cue (shift)", "deck": other}


DDJ_SB3 = {
    "input": sb3_button,
    "inputMSB": sb3_fourteen,
    "inputLSB": sb3_fourteen,
    "shiftButton": SHIFT,
    "deckFaderMSB": {"action": "mixer.fader", "label": "fader", "pair": "msb"},
    "deckFaderLSB": {"action": "mixer.fader", "label": "fader", "pair": "lsb"},
    "jogTouch": JOG_TOUCH,          # 0x36 vinyl, 0x35 no vinyl, 0x67 shifted: all a hand on the platter
    "jogPlatterTick": JOG_OFFSET,
    "jogPlatterTickShift": SB3_JOG_SHIFT,
    "jogRingTick": SB3_RING,
    "jogRingTickShift": SB3_RING_SHIFT,
    "slipButton": {"action": "deck.slip_toggle", "label": "slip"},
    "keyLockButton": {"action": "deck.keylock_toggle", "label": "key lock"},
    "loadButton": {"action": "deck.load", "label": "load"},
    "headphoneCueButton": {"action": "mixer.cue_toggle", "label": "headphone cue"},
    "headphoneShiftCueButton": sb3_other_side_cue,
    "autoLoopButton": {"action": "loop.beats", "label": "auto loop", "slot": BEAT_SLOTS["4"]},
    "reloopButton": {"action": "loop.toggle", "label": "loop on/off"},
    "beatJumpDivide": {"action": "pad.param_shift", "label": "jump length halve", "slot": 0},
    "beatJumpMultiply": {"action": "pad.param_shift", "label": "jump length double", "slot": 1},
    "beatloopRollButtons": sb3_roll,
    "deck1Button": {"action": "deck.select", "label": "show"},
    "deck2Button": {"action": "deck.select", "label": "show"},
    "deck3Button": {"action": "deck.select", "label": "show"},
    "deck4Button": {"action": "deck.select", "label": "show"},
    "rotarySelector": {"action": "browse.scroll", "label": "Browse", "mode": "relative_twos"},
    # Nothing to reach in OpenDJ; named so the table says so.
    "vinylButton": None,
    "shiftKeyLockButton": None,
    "masterCueButton": None,
    "autodjSkipNext": None,
    "autodjToggle": None,
    "shiftedRotarySelector": None,
    "rotarySelectorClick": None,
    "rotarySelectorShiftedClick": None,
    **{mode: None for mode in ("hotcueMode", "beatJumpMode", "fxFadeMode", "rollMode", "padScratchMode",
                               "slicerMode", "samplerMode", "transMode")},
    **{f"slicerButtons[{n}]": None for n in range(1, 9)},
}

# The script's LEDs, in place of the outputs the XML does not list.
DDJ_SB3_LIGHTS = [
    (f"[Channel{deck + 1}]", key, 0x90 + deck, note)
    for deck in range(4)
    for key, note in (("play_indicator", 0x0B), ("cue_indicator", 0x0C), ("sync_enabled", 0x58),
                      ("keylock", 0x1A), ("pfl", 0x54), ("pfl", 0x68))
] + [
    (f"[Channel{deck + 1}]", f"hotcue_{n}_enabled", 0x97 + deck, n - 1)
    for deck in range(4)
    for n in range(1, 9)
]


#==============================================================================
# The models
#==============================================================================

@dataclass
class Model:
    filename: str               # what this is written as
    source: str                 # the Mixxx file
    name: str
    hints: list
    ticks: int
    script: dict
    decks_by_channel: dict = field(default_factory=dict)
    init: list = field(default_factory=list)
    keep_alive: tuple = None
    behaviour: str = ""         # what a reader needs to know that the numbers do not say
    lights: list = field(default_factory=list)  # (group, Mixxx output key, status, note) a script drives


FLX4_HELLO = "F0 00 40 05 00 00 04 05 00 50 02 F7"

# From Mixage.ledMap, in place of the outputs the XML does not list.
MIXAGE_LIGHTS = [
    (group, key, 0x90, note)
    for group, notes in (("[Channel1]", (0x0B, 0x0C, 0x0E, 0x09)), ("[Channel2]", (0x19, 0x1A, 0x1C, 0x17)))
    for key, note in zip(("cue_indicator", "play_indicator", "pfl", "sync_enabled"), notes)
]

NO_VINYL = ("Touching the platter always scratches: OpenDJ has no separate vinyl mode, "
            "so the button that switches one is left alone. ")

MODELS = [
    Model("pioneer-ddj-flx4", "Pioneer-DDJ-FLX4.midi.xml", "Pioneer DDJ-FLX4", ["DDJ-FLX4"], 720, PIONEER,
          init=[FLX4_HELLO], keep_alive=(FLX4_HELLO, 200),
          behaviour="The controller is sent a message every 200 ms to stay talking to the computer. "
                    "The right hand pads reach the same eight sampler slots as the left. "),
    Model("pioneer-ddj-400", "Pioneer-DDJ-400.midi.xml", "Pioneer DDJ-400", ["DDJ-400"], 720, PIONEER,
          init=["F0 00 40 05 00 00 02 06 00 03 01 F7"],
          behaviour="The opening message asks the controller to report where its knobs are. "
                    "The right hand pads reach the same eight sampler slots as the left. "),
    Model("hercules-djcontrol-inpulse-200", "Hercules_DJControl_Inpulse_200.midi.xml",
          "Hercules DJControl Inpulse 200", ["DJControl Inpulse 200"], 248, HERCULES,
          decks_by_channel=HERCULES_DECKS, init=["B0 7F 7F"], behaviour=NO_VINYL),
    Model("hercules-djcontrol-inpulse-300", "Hercules_DJControl_Inpulse_300.midi.xml",
          "Hercules DJControl Inpulse 300", ["DJControl Inpulse 300"], 248,
          {**HERCULES,
           "loopInButton": {"action": "loop.in", "label": "loop in"},
           "loopOutButton": {"action": "loop.out", "label": "loop out"}},
          decks_by_channel=HERCULES_DECKS, init=["B0 7F 7F"], behaviour=NO_VINYL),
    Model("hercules-djcontrol-starlight", "Hercules DJControl Starlight.midi.xml",
          "Hercules DJControl Starlight", ["DJControl Starlight"], 248,
          {**HERCULES, "shiftButton": SHIFT},
          decks_by_channel=HERCULES_DECKS, init=["B0 7F 7F"],
          behaviour=NO_VINYL + "Mixxx's mapping binds no browse or load controls, so this one has none either. "),
    Model("denon-mc4000", "Denon MC4000.midi.xml", "Denon MC4000", ["MC4000"], 605, MC4000,
          init=["F0 00 02 0B 7F 01 60 00 04 04 01 00 00 F7"],
          behaviour="The opening message asks the controller to report where its knobs are. " + NO_VINYL),
    Model("reloop-mixage", "Reloop-Mixage.midi.xml", "Reloop Mixage", ["Mixage"], 620, MIXAGE,
          behaviour="Touching the platter always scratches, where Mixxx waits for the disc button. "
                    "The loop button makes a loop of four beats. "
                    "Each side's FX controls reach OpenDJ's master effect unit of the same number. ",
          lights=MIXAGE_LIGHTS),
    Model("numark-mixtrack-platinum-fx", "Numark Mixtrack Platinum FX.midi.xml", "Numark Mixtrack Platinum FX",
          ["Mixtrack Platinum FX"], 1024, MIXTRACK_PLATINUM_FX,
          init=["F0 7E 00 06 01 F7", "F0 00 20 7F 13 F7", "F0 00 20 7F 03 01 F7", "90 08 7F", "91 08 7F"],
          behaviour="The opening messages take the controller out of its demo light show and put it on decks A and B. "
                    "Touching the platter always scratches: OpenDJ has no separate scratch mode, so the button that "
                    "switches it is left alone. "
                    "The pads send the same notes in every pad mode, and Mixxx keeps the mode in its script, so here "
                    "they are always hot cues 1 to 8, with shift clearing one, and the pad mode buttons do nothing. "
                    "The loop button makes a loop of four beats or ends the one running, and with shift turns the "
                    "last loop on or off. Shift with loop halve and double sets the loop's start and end. "
                    "Shift with sync turns quantize on and off, and shift with pitch bend up turns key lock on and off. "
                    "The pitch bend buttons do nothing, as OpenDJ has no held nudge; the platter does that job. "
                    "Decks C and D arrive on channels of their own, so they always reach OpenDJ's decks C and D, but "
                    "the deck buttons are not mapped: the controller also sends a press for the deck being left, "
                    "which OpenDJ cannot tell from a real one. "
                    "The first effect button on each side turns OpenDJ's master effect unit of that number on and off "
                    "over the whole mix, and the dry/wet knob sets how much of the first unit is heard. The other "
                    "effect buttons, the effect paddles and the endless effect knob do nothing. "
                    "The tap button does nothing, because Mixxx's script guesses which deck it is for. "
                    "Buttons that do something else with shift but send the same message either way, such as "
                    "headphone cue, load and headphone level, do only their unshifted job. ",
          lights=MIXTRACK_PLATINUM_FX_LIGHTS),
    Model("hercules-djcontrol-inpulse-500", "Hercules_DJControl_Inpulse_500.midi.xml",
          "Hercules DJControl Inpulse 500", ["DJControl Inpulse 500"], 720, INPULSE_500,
          decks_by_channel=INPULSE_500_DECKS, init=["B0 7F 7F"],
          behaviour=NO_VINYL
          + "The opening message asks the controller to report where its knobs are. "
            "Only decks A and B are reached: the FX 1 to 4 buttons choose decks in Mixxx's script, "
            "but the controller sends decks C and D on the same channels as A and B. "
            "Both sides' sampler pads reach the same eight sampler slots. "
            "In the FX pad mode the first pad turns master effect unit 1 on or off on the left and unit 2 on the "
            "right, and with Shift steps on to the next effect; the other FX pads are not mapped. "
            "The filter knob is always the filter, where Mixxx turns it into the amount of an effect that is on. "
            "The loop knob is not mapped, because it halves and doubles the loop on one control. "
            "In the key pad mode the semitone pads move the key; the whole tone and tempo range pads are not mapped. "
            "The slicer pads are not mapped, because OpenDJ's slicer needs a pad mode only the Roland DJ-202 "
            "reports. Shift with the platter does not search faster as it does in Mixxx. ",
          lights=INPULSE_500_LIGHTS),
    Model("pioneer-ddj-sb3", "Pioneer-DDJ-SB3.midi.xml", "Pioneer DDJ-SB3", ["DDJ-SB3"], 720, DDJ_SB3,
          init=["F0 00 20 7F 03 01 F7", "9B 09 7F"],
          behaviour="The opening messages greet the controller and ask it to report where its knobs and faders are. "
                    "Touching a platter always scratches: OpenDJ has no separate vinyl mode, so the VINYL button is "
                    "left alone, and with SHIFT held the platter and its edge turn at the usual rate rather than "
                    "searching. "
                    "The tempo faders are not inverted, unlike the DDJ-400's, because Mixxx's script fixes their "
                    "direction so that a higher value is faster. "
                    "Decks 3 and 4 are decks C and D, and the deck buttons bring a deck on screen. "
                    "SHIFT with PLAY plays backwards while held and then carries on from where the track would "
                    "have been. "
                    "The auto loop button makes a loop of four beats. "
                    "In beat jump mode pads 3 and 4 jump back and forward by a length that pads 1 and 2 halve and "
                    "double, four beats to begin with. "
                    "The left sampler pads play sampler slots 1 to 4 and the right ones 5 to 8, and SHIFT stops one. "
                    "The roll pads of 1/16 and 1/8 of a beat are not mapped, since OpenDJ's shortest roll is a "
                    "quarter of a beat, and nor are the slicer pads, since the controller does not say when the "
                    "slicer is on. "
                    "Each FX knob sets the wet level of OpenDJ's master effect unit of the same number, with SHIFT "
                    "its amount, and only the first of its three buttons does anything: it turns that unit on and "
                    "off. "
                    "The pad mode buttons need no mapping, since the pads send different notes in each mode. ",
          lights=DDJ_SB3_LIGHTS),
]


#==============================================================================
# Translation
#==============================================================================

@dataclass
class Binding:
    group: str
    key: str
    function: str               # the script function, or "" for a plain binding
    status: int
    number: int
    tags: set


# The components library's methods, which say nothing about which control it is.
COMPONENT_METHODS = {"input", "inputMSB", "inputLSB", "inputTouch", "inputWheel"}


def left_out_name(binding):
    """What a reader of the description would call a control that was left out."""
    # Checked on the key rather than the function: a component can be bound as
    # a plain control by mistake, as one of the Inpulse 500's is.
    if binding.key.rsplit(".", 1)[-1] in COMPONENT_METHODS:
        parts = binding.key.split(".")
        if len(parts) > 2:
            name = re.sub(r"\[\d+\]$", "", parts[-2])

            # "button" says nothing without what it is a button of.
            if name in ("button", "knob") and len(parts) > 3:
                name = re.sub(r"\[\d+\]$", "", parts[-3]) + " " + name

            return name

    # One function per pad, as slicerButtons[1] to [8], is one row of pads.
    if binding.function:
        return re.sub(r"\[\d+\]$", "", binding.function)

    return binding.key


def read_bindings(root):
    bindings = []

    for control in root.findall(".//controls/control"):
        status = number(control.findtext("status"))

        # A note off finds its note on in the engine, so naming it is redundant.
        if status & 0xF0 == 0x80:
            continue

        midino = control.findtext("midino")
        options = control.find("options")
        tags = {option.tag.lower() for option in options} if options is not None else set()
        key = (control.findtext("key") or "").strip()
        scripted = "script-binding" in tags

        bindings.append(Binding(group=(control.findtext("group") or "").strip(),
                                key=key,
                                function=key.rsplit(".", 1)[-1] if scripted else "",
                                status=status,
                                number=number(midino) if midino else 0,
                                tags=tags))

    return bindings


def read_outputs(root):
    outputs = []

    for output in root.findall(".//outputs/output"):
        on = output.findtext("on")
        off = output.findtext("off")
        outputs.append({"group": (output.findtext("group") or "").strip(),
                        "key": (output.findtext("key") or "").strip(),
                        "status": number(output.findtext("status")),
                        "number": number(output.findtext("midino")),
                        "on": number(on) if on else 0x7F,
                        "off": number(off) if off else 0x00})

    return outputs


def light_for(spec, binding, outputs):
    """The output that lights this control, preferring its own button."""
    names = LIGHTS.get(spec["action"])

    if names is None:
        return None

    names = [name.format(n=spec.get("hotcue", "")) for name in names]
    wanted = [o for o in outputs if o["group"] == binding.group and o["key"] in names]

    for output in wanted:
        if (output["status"], output["number"]) == (binding.status, binding.number):
            return output

    # OpenDJ answers on the channel the control arrived on.
    for output in wanted:
        if output["status"] == binding.status:
            return output

    return None


def hex2(value):
    return f"0x{value:02X}"


def spec_for(model, binding):
    if binding.function:
        entry = model.script.get(binding.function)

        if callable(entry):
            return entry(binding)

        return dict(entry) if entry is not None else None

    return translate_direct(binding.group, binding.key)


def resolve_deck(model, spec, binding):
    """Fills in the deck of a script control, whose table entry cannot know it."""
    if spec["action"] in GLOBAL_ACTIONS or "deck" in spec:
        spec.pop("unit_from_deck", None)
        return True

    channel = binding.status & 0x0F
    deck = model.decks_by_channel.get(channel, deck_of(binding.group))

    if deck is None:
        return False

    spec["deck"] = deck

    if spec.pop("unit_from_deck", False):
        spec["label"] = spec["label"].replace("FX", f"FX {deck + 1}", 1)

    return True


def convert(model, root):
    outputs = read_outputs(root) + [{"group": group, "key": key, "status": status, "number": note,
                                     "on": 0x7F, "off": 0x00}
                                    for group, key, status, note in model.lights]
    controls = []
    taken = set()
    pairs = {}
    left_out = []

    reached = set()

    def add(spec, binding, fine=None):
        if (binding.status, binding.number) in taken:
            left_out.append(left_out_name(binding))
            return

        taken.add((binding.status, binding.number))

        # A script function or a component names one control or row of pads. A
        # plain key such as "enabled" is shared by controls in different groups.
        if binding.function or binding.key.rsplit(".", 1)[-1] in COMPONENT_METHODS:
            reached.add(left_out_name(binding))

        deck = spec.get("deck")

        # A master effect's "deck" is which unit it is, so it is not named after one.
        if deck is None or spec["action"].startswith("master_fx."):
            name = spec["label"]
        else:
            name = f"Deck {'ABCD'[deck]} {spec['label']}"

        control = {"name": name, "status": hex2(binding.status), "number": hex2(binding.number)}

        if fine is not None:
            taken.add((binding.status, fine))
            control["fineNumber"] = hex2(fine)

        control["action"] = spec["action"]

        if deck is not None:
            control["deck"] = deck

        if "slot" in spec:
            control["slot"] = spec["slot"]

        # Written only where the default would be wrong, as a person would.
        if fine is not None:
            control["mode"] = "absolute14"
        elif binding.status & 0xF0 == 0xE0:
            control["mode"] = "pitch14"
        elif "mode" in spec:
            control["mode"] = spec["mode"]
        elif "selectknob" in binding.tags:
            control["mode"] = "relative_twos"

        if spec.get("inverted") or "invert" in binding.tags:
            control["inverted"] = True

        if light := light_for(spec, binding, outputs):
            control["feedbackNumber"] = hex2(light["number"])

            if light["on"] != 0x7F:
                control["feedbackOnVelocity"] = hex2(light["on"])

            if light["off"] != 0x00:
                control["feedbackOffVelocity"] = hex2(light["off"])

        controls.append(control)

    for binding in read_bindings(root):
        spec = spec_for(model, binding)

        if spec is None or not resolve_deck(model, spec, binding):
            left_out.append(left_out_name(binding))
            continue

        half = spec.get("pair") or ("msb" if "fourteen-bit-msb" in binding.tags
                                    else "lsb" if "fourteen-bit-lsb" in binding.tags else None)

        if half is None:
            add(spec, binding)
            continue

        waiting = pairs.setdefault((binding.status, spec["action"], spec.get("deck"), spec.get("slot")), {})
        waiting[half] = (spec, binding)

        if len(waiting) == 2:
            add(waiting["msb"][0], waiting["msb"][1], fine=waiting["lsb"][1].number)

            # Forgotten once written, or a second pair for the same action, such
            # as a fader sent on other numbers while shift is held, would be
            # given this one's fine half.
            del pairs[(binding.status, spec["action"], spec.get("deck"), spec.get("slot"))]

    # A control that is mapped but leaves part of itself out, usually what it
    # does with shift, should not read as though none of it works.
    named = {("part of " + name) if name in reached else name for name in left_out}
    return controls, sorted(named, key=lambda name: name.removeprefix("part of ").lower())


def description(model, info, left_out):
    return ("Translated from the Mixxx mapping by " + info.findtext("author").strip()
            + " (https://github.com/mixxxdj/mixxx/tree/" + MIXXX_COMMIT + "/res/controllers), which is GPLv2 or "
            "later and so compatible with this project, by scripts/import-mixxx-mapping.py. Not yet tried on the "
            "hardware. " + model.behaviour
            + "Mixxx controls with nothing to reach in OpenDJ, and so not mapped: " + ", ".join(left_out) + ".")


def read_source(source, name):
    if source is not None:
        return (source / name).read_bytes()

    request = urllib.request.Request(MIXXX_URL + urllib.parse.quote(name),
                                     headers={"User-Agent": "opendj-import-mixxx-mapping"})

    with urllib.request.urlopen(request, timeout=30) as response:
        return response.read()


def main():
    parser = argparse.ArgumentParser(description="Turn Mixxx controller mappings into OpenDJ ones.")
    parser.add_argument("--source", type=Path, help="a Mixxx res/controllers folder, rather than downloading")
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent.parent / "mappings")
    parser.add_argument("models", nargs="*", help="file names to write, all of them if none are given")
    arguments = parser.parse_args()

    chosen = [m for m in MODELS if not arguments.models or m.filename in arguments.models]

    if len(chosen) != len(arguments.models) and arguments.models:
        sys.exit("Known models: " + ", ".join(m.filename for m in MODELS))

    for model in chosen:
        root = ET.fromstring(read_source(arguments.source, model.source))
        controls, left_out = convert(model, root)

        mapping = {
            "name": model.name,
            "author": "The OpenDJ contributors, from the Mixxx mapping by " + root.find("info").findtext("author").strip(),
            "description": description(model, root.find("info"), left_out),
            "deviceNameHints": model.hints,
            "jogTicksPerRevolution": model.ticks,
        }

        if model.init:
            mapping["initMessages"] = model.init

        if model.keep_alive:
            mapping["keepAlive"] = {"message": model.keep_alive[0], "intervalMs": model.keep_alive[1]}

        mapping["controls"] = controls

        path = arguments.out / (model.filename + ".json")
        path.write_text(json.dumps(mapping, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")

        lit = sum(1 for control in controls if "feedbackNumber" in control)
        print(f"{model.filename}: {len(controls)} controls, {lit} with lights, {len(left_out)} left out")
        print("    left out: " + ", ".join(left_out))


if __name__ == "__main__":
    main()
