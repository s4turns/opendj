/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "control/MidiMapping.h"

#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    opendj::MidiMapping parse (const juce::String& json, juce::StringArray& warnings)
    {
        juce::var parsed;
        REQUIRE (juce::JSON::parse (json, parsed).wasOk());

        opendj::MidiMapping mapping;
        const auto result = opendj::MidiMapping::loadFromJson (parsed, mapping, warnings);
        INFO (result.getErrorMessage());
        REQUIRE (result.wasOk());

        return mapping;
    }

    /** The mapping that ships with the application, found by walking up from the
        test binary the same way the application finds it. */
    juce::File findShippedMapping()
    {
        auto directory = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                             .getParentDirectory();

        while (directory.exists() && directory != directory.getParentDirectory())
        {
            if (const auto candidate = directory.getChildFile ("mappings/roland-dj-202.json");
                candidate.existsAsFile())
                return candidate;

            directory = directory.getParentDirectory();
        }

        return {};
    }

    /** Every mapping in the shipped folder, each already required to load clean. */
    std::vector<std::pair<juce::String, opendj::MidiMapping>> shippedMappings()
    {
        const auto anchor = findShippedMapping();
        REQUIRE (anchor.existsAsFile());

        std::vector<std::pair<juce::String, opendj::MidiMapping>> all;

        for (const auto& entry : juce::RangedDirectoryIterator (anchor.getParentDirectory(), false, "*.json"))
        {
            opendj::MidiMapping mapping;
            juce::StringArray warnings;
            const auto result = opendj::MidiMapping::loadFromFile (entry.getFile(), mapping, warnings);

            INFO (entry.getFile().getFileName() << ": " << result.getErrorMessage()
                  << " " << warnings.joinIntoString ("; "));
            REQUIRE (result.wasOk());
            REQUIRE (warnings.isEmpty());

            all.emplace_back (entry.getFile().getFileName(), std::move (mapping));
        }

        return all;
    }

    opendj::MidiMapping shippedMapping (const juce::String& fileName)
    {
        const auto file = findShippedMapping().getParentDirectory().getChildFile (fileName);

        opendj::MidiMapping mapping;
        juce::StringArray warnings;
        const auto result = opendj::MidiMapping::loadFromFile (file, mapping, warnings);

        INFO (fileName << ": " << result.getErrorMessage());
        REQUIRE (result.wasOk());
        return mapping;
    }

    struct Message
    {
        int status = 0;
        int number = 0;
    };

    const opendj::MidiControl& requireControl (const opendj::MidiMapping& mapping, Message message,
                                               opendj::Action action, int deck)
    {
        const auto* control = mapping.findControl (message.status, message.number, false);

        INFO ("status " << message.status << " number " << message.number);
        REQUIRE (control != nullptr);
        REQUIRE (control->action == action);
        REQUIRE (control->deck == deck);
        return *control;
    }
}

TEST_CASE ("a mapping reads hexadecimal and decimal numbers alike", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "controls": [
            { "name": "hex",     "status": "0x90", "number": "0x0A", "action": "deck.play_toggle" },
            { "name": "decimal", "status": 176,    "number": 9,      "action": "deck.tempo" }
        ]
    })", warnings);

    REQUIRE (warnings.isEmpty());
    REQUIRE (mapping.controls.size() == 2);
    REQUIRE (mapping.controls[0].status == 0x90);
    REQUIRE (mapping.controls[0].number == 10);
    REQUIRE (mapping.controls[1].status == 0xB0);
    REQUIRE (mapping.controls[1].number == 9);
}

TEST_CASE ("a control's mode defaults to what its action needs", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "controls": [
            { "name": "button", "status": "0x90", "number": "0x00", "action": "deck.play_toggle" },
            { "name": "knob",   "status": "0xB0", "number": "0x17", "action": "mixer.eq" },
            { "name": "fader",  "status": "0xB0", "number": "0x09",
              "fineNumber": "0x3B", "action": "deck.tempo" }
        ]
    })", warnings);

    REQUIRE (mapping.controls[0].mode == opendj::ValueMode::button);
    REQUIRE (mapping.controls[1].mode == opendj::ValueMode::absolute);

    // A fine half implies a 14-bit pair without having to say so.
    REQUIRE (mapping.controls[2].mode == opendj::ValueMode::absolute14Bit);
}

TEST_CASE ("one bad control does not take the mapping down with it", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "controls": [
            { "name": "good", "status": "0x90", "number": "0x00", "action": "deck.play_toggle" },
            { "name": "typo", "status": "0x90", "number": "0x01", "action": "deck.plya" },
            { "name": "bare", "action": "deck.cue" }
        ]
    })", warnings);

    REQUIRE (mapping.controls.size() == 1);
    REQUIRE (warnings.size() == 2);
    REQUIRE (warnings[0].contains ("typo"));
    REQUIRE (warnings[1].contains ("bare"));
}

TEST_CASE ("a mapping with no usable controls is an error", "[midi][mapping]")
{
    juce::var parsed;
    juce::JSON::parse (R"({ "name": "Test", "controls": [] })", parsed);

    opendj::MidiMapping mapping;
    juce::StringArray warnings;

    REQUIRE (opendj::MidiMapping::loadFromJson (parsed, mapping, warnings).failed());
}

TEST_CASE ("shifted controls take priority over unshifted ones", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "controls": [
            { "name": "plain",   "status": "0x94", "number": "0x01", "action": "pad.hotcue" },
            { "name": "shifted", "status": "0x94", "number": "0x01",
              "action": "pad.hotcue_clear", "shift": true }
        ]
    })", warnings);

    const auto* unshifted = mapping.findControl (0x94, 0x01, false);
    const auto* shifted = mapping.findControl (0x94, 0x01, true);

    REQUIRE (unshifted != nullptr);
    REQUIRE (shifted != nullptr);
    REQUIRE (unshifted->name == "plain");
    REQUIRE (shifted->name == "shifted");
}

TEST_CASE ("a 14-bit control answers to both halves of its pair", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "controls": [
            { "name": "crossfader", "status": "0xBF", "number": "0x08",
              "fineNumber": "0x58", "action": "mixer.crossfader" }
        ]
    })", warnings);

    REQUIRE (mapping.findControl (0xBF, 0x08, false) != nullptr);
    REQUIRE (mapping.findControl (0xBF, 0x58, false) != nullptr);
    REQUIRE (mapping.findControl (0xBF, 0x09, false) == nullptr);
}

TEST_CASE ("device name hints are matched loosely", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "deviceNameHints": ["DJ-202"],
        "controls": [
            { "name": "play", "status": "0x90", "number": "0x00", "action": "deck.play_toggle" }
        ]
    })", warnings);

    REQUIRE (mapping.matchesDeviceName ("DJ-202"));
    REQUIRE (mapping.matchesDeviceName ("2- DJ-202 MIDI 1"));
    REQUIRE_FALSE (mapping.matchesDeviceName ("DDJ-400"));
}

TEST_CASE ("the shipped DJ-202 mapping loads without warnings", "[midi][mapping][dj202]")
{
    const auto file = findShippedMapping();
    INFO ("looked for mappings/roland-dj-202.json above " << file.getFullPathName());
    REQUIRE (file.existsAsFile());

    opendj::MidiMapping mapping;
    juce::StringArray warnings;

    const auto result = opendj::MidiMapping::loadFromFile (file, mapping, warnings);
    INFO (result.getErrorMessage());
    REQUIRE (result.wasOk());
    REQUIRE (warnings.isEmpty());

    REQUIRE (mapping.matchesDeviceName ("DJ-202"));

    // Measured, not taken from the documentation: two turns of the platter on
    // real hardware produced 1590 ticks on CC 0x06, so a revolution is about
    // 800 rather than the 512 the Mixxx mapping states. This is what decides
    // whether a scratch tracks the hand, so it is worth pinning.
    REQUIRE (mapping.jogTicksPerRevolution == 800);

    // The controls a two-deck mix cannot happen without.
    const auto hasControl = [&mapping] (int status, int number)
    {
        return mapping.findControl (status, number, false) != nullptr;
    };

    REQUIRE (hasControl (0x90, 0x00));   // deck A play
    REQUIRE (hasControl (0x91, 0x00));   // deck B play
    REQUIRE (hasControl (0x90, 0x01));   // deck A cue
    REQUIRE (hasControl (0x90, 0x06));   // deck A platter touch
    REQUIRE (hasControl (0xB0, 0x06));   // deck A platter turn
    REQUIRE (hasControl (0xB0, 0x09));   // deck A tempo fader
    REQUIRE (hasControl (0xBF, 0x08));   // crossfader
    REQUIRE (hasControl (0x94, 0x01));   // deck A pad 1

    // The platter has to be relative, or a scratch would read as a seek.
    const auto* platter = mapping.findControl (0xB0, 0x06, false);
    REQUIRE (platter->action == opendj::Action::jogTurn);
    REQUIRE (platter->mode == opendj::ValueMode::relativeOffset);

    // Measured on the hardware: the fader reports 0x3FFF at the top and 0 at
    // the bottom, and Roland prints the + at the bottom. `deck.tempo` wants
    // 1 at the fast end, so the raw value has to be turned over.
    for (int deck = 0; deck < 2; ++deck)
    {
        const auto* tempo = mapping.findControl (0xB0 + deck, 0x09, false);
        REQUIRE (tempo != nullptr);
        REQUIRE (tempo->action == opendj::Action::deckTempo);
        REQUIRE (tempo->mode == opendj::ValueMode::absolute14Bit);
        REQUIRE (tempo->inverted);
    }

    // Both decks map every EQ band, in the right order.
    for (int deck = 0; deck < 2; ++deck)
    {
        for (int band = 0; band < 3; ++band)
        {
            const auto* knob = mapping.findControl (0xB0 + deck, 0x19 - band, false);
            REQUIRE (knob != nullptr);
            REQUIRE (knob->action == opendj::Action::channelEq);
            REQUIRE (knob->deck == deck);
            REQUIRE (knob->slot == band);
        }
    }
}

TEST_CASE ("a mapping reads init and keep-alive messages", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "initMessages": [ "F0 00 20 7F 00 F7", "F0 00 20 7F 01 F7" ],
        "keepAlive": { "message": "BF 64 00", "intervalMs": 500 },
        "controls": [ { "name": "play", "status": "0x90", "number": "0x00", "action": "deck.play_toggle" } ]
    })", warnings);

    REQUIRE (warnings.isEmpty());
    REQUIRE (mapping.initMessages.size() == 2);

    // JUCE stores a system exclusive message with its start and end bytes on.
    REQUIRE (mapping.initMessages[0].isSysEx());
    REQUIRE (mapping.initMessages[0].getSysExDataSize() == 4);

    const auto* data = mapping.initMessages[0].getSysExData();
    REQUIRE (data[0] == 0x00);
    REQUIRE (data[1] == 0x20);
    REQUIRE (data[2] == 0x7F);
    REQUIRE (data[3] == 0x00);

    REQUIRE (mapping.keepAliveIntervalMs == 500);
    REQUIRE (mapping.keepAliveMessages.size() == 1);
    REQUIRE (mapping.keepAliveMessages[0].isController());
    REQUIRE (mapping.keepAliveMessages[0].getControllerNumber() == 0x64);
    REQUIRE (mapping.keepAliveMessages[0].getControllerValue() == 0x00);
}

TEST_CASE ("a mapping with no handshake asks for none", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({ "name": "Test", "controls": [ { "name": "play", "status": "0x90", "number": "0x00", "action": "deck.play_toggle" } ] })", warnings);

    REQUIRE (mapping.initMessages.empty());
    REQUIRE (mapping.keepAliveMessages.empty());
    REQUIRE (mapping.keepAliveIntervalMs == 0);
}

TEST_CASE ("a malformed handshake message is reported, not sent", "[midi][mapping]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "initMessages": [ "F0 00 20 7F 00 F7", "not hex", "F0 11" ],
        "controls": [ { "name": "play", "status": "0x90", "number": "0x00", "action": "deck.play_toggle" } ]
    })", warnings);

    // The good one still goes; the two broken ones are named so they can be fixed.
    REQUIRE (mapping.initMessages.size() == 1);
    REQUIRE (warnings.size() == 2);
}

TEST_CASE ("the shipped DJ-202 mapping wakes the controller up", "[midi][mapping][dj202]")
{
    const auto file = findShippedMapping();

    if (! file.existsAsFile())
        SUCCEED ("mapping file not found beside the test binary");
    else
    {
        opendj::MidiMapping mapping;
        juce::StringArray warnings;
        REQUIRE (opendj::MidiMapping::loadFromFile (file, mapping, warnings).wasOk());

        // Without these the DJ-202 stays in standalone mode and not one button
        // on it produces a MIDI message.
        REQUIRE (mapping.initMessages.size() == 2);
        REQUIRE (mapping.keepAliveMessages.size() == 1);

        // It drops back to standalone about 1.5 seconds after the last one.
        REQUIRE (mapping.keepAliveIntervalMs > 0);
        REQUIRE (mapping.keepAliveIntervalMs <= 1000);
    }
}

TEST_CASE ("a platter reporting absolute position is read as movement", "[midi][mapping][jog]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "controls": [
            { "name": "platter", "status": "0xE0", "number": "0x00", "action": "jog.turn",
              "deck": 0, "mode": "position14", "ticksPerRevolution": 16384 }
        ]
    })", warnings);

    REQUIRE (warnings.isEmpty());
    REQUIRE (mapping.controls.size() == 1);
    REQUIRE (mapping.controls[0].mode == opendj::ValueMode::absolutePosition14);
    REQUIRE (mapping.controls[0].ticksPerRevolution == 16384);

    // Pitch bend is addressed by status alone, since its second byte is part of
    // the value rather than a controller number.
    REQUIRE (mapping.findControl (0xE0, 0, false) != nullptr);
}

TEST_CASE ("a control without its own tick count defers to the mapping", "[midi][mapping][jog]")
{
    juce::StringArray warnings;
    const auto mapping = parse (R"({
        "name": "Test",
        "jogTicksPerRevolution": 512,
        "controls": [
            { "name": "platter", "status": "0xb0", "number": "0x06", "action": "jog.turn",
              "deck": 0, "mode": "relative_offset" }
        ]
    })", warnings);

    REQUIRE (mapping.jogTicksPerRevolution == 512);
    REQUIRE (mapping.controls[0].ticksPerRevolution == 0);   // meaning "use the mapping's"
}

TEST_CASE ("the shipped DJ-202 mapping covers the platters and the toggled decks",
           "[midi][mapping][dj202]")
{
    const auto file = findShippedMapping();

    if (! file.existsAsFile())
        SUCCEED ("mapping file not found beside the test binary");
    else
    {
        opendj::MidiMapping mapping;
        juce::StringArray warnings;
        REQUIRE (opendj::MidiMapping::loadFromFile (file, mapping, warnings).wasOk());
        INFO (warnings.joinIntoString ("; "));
        REQUIRE (warnings.isEmpty());

        // The platters are the relative encoder on CC 0x06. They also stream
        // absolute position as pitch bend, but that flows whenever a hand rests
        // on the wheel, so mapping it too would feed the deck a hand's tremor
        // and fight the encoder for the tick scale.
        for (const auto status : { 0xB0, 0xB1 })
        {
            const auto* platter = mapping.findControl (status, 0x06, false);
            REQUIRE (platter != nullptr);
            REQUIRE (platter->action == opendj::Action::jogTurn);
            REQUIRE (platter->mode == opendj::ValueMode::relativeOffset);
        }

        for (const auto status : { 0xE0, 0xE1 })
            REQUIRE (mapping.findControl (status, 0, false) == nullptr);

        // Pressing DECK moves a side onto channels 3 and 4. Leaving those
        // unmapped is what makes a stray press kill half the controller.
        REQUIRE (mapping.findControl (0x92, 0x00, false) != nullptr);   // deck A play
        REQUIRE (mapping.findControl (0x93, 0x01, false) != nullptr);   // deck B cue
        REQUIRE (mapping.findControl (0xB2, 0x17, false) != nullptr);   // deck A EQ high

        // And the filter, which the hardware has always had.
        for (const auto status : { 0xB0, 0xB1 })
        {
            const auto* filter = mapping.findControl (status, 0x1A, false);
            REQUIRE (filter != nullptr);
            REQUIRE (filter->action == opendj::Action::channelFilter);
        }
    }
}

TEST_CASE ("the shipped DJ-202 mapping reaches the loop section", "[midi][mapping][dj202]")
{
    const auto file = findShippedMapping();

    if (! file.existsAsFile())
        SUCCEED ("mapping file not found beside the test binary");
    else
    {
        opendj::MidiMapping mapping;
        juce::StringArray warnings;
        REQUIRE (opendj::MidiMapping::loadFromFile (file, mapping, warnings).wasOk());
        INFO (warnings.joinIntoString ("; "));
        REQUIRE (warnings.isEmpty());

        struct Expected { int status, number; opendj::Action action; };

        // The pads are on 0x94 and 0x95, and the loop section sits with them.
        const Expected expected[]
        {
            { 0x94, 0x15, opendj::Action::loopIn },
            { 0x94, 0x16, opendj::Action::loopOut },
            { 0x94, 0x45, opendj::Action::loopHalve },
            { 0x94, 0x46, opendj::Action::loopDouble },
            { 0x95, 0x15, opendj::Action::loopIn },
            { 0x95, 0x16, opendj::Action::loopOut },
        };

        for (const auto& e : expected)
        {
            INFO (juce::String::toHexString (e.status) << " " << juce::String::toHexString (e.number));
            const auto* control = mapping.findControl (e.status, e.number, false);
            REQUIRE (control != nullptr);
            REQUIRE (control->action == e.action);
        }

        // And a stray press of DECK must not take the loop section away either.
        REQUIRE (mapping.findControl (0x96, 0x15, false) != nullptr);
        REQUIRE (mapping.findControl (0x97, 0x16, false) != nullptr);
    }
}

TEST_CASE ("the shipped DJ-202 mapping reaches the pad modes", "[midi][mapping][dj202]")
{
    const auto file = findShippedMapping();

    if (! file.existsAsFile())
        SUCCEED ("mapping file not found beside the test binary");
    else
    {
        opendj::MidiMapping mapping;
        juce::StringArray warnings;
        REQUIRE (opendj::MidiMapping::loadFromFile (file, mapping, warnings).wasOk());
        INFO (warnings.joinIntoString ("; "));
        REQUIRE (warnings.isEmpty());

        using opendj::Action;
        struct Expected { int status, number; Action action; int deck, slot; };

        // Every pad channel, deck toggled or not: the mode note, loop and roll
        // pads 1 to 4, exit and reloop, sampler mode's pads, which slice in the
        // slicer modes, and their stops, and the PARAM buttons of each mode.
        const Expected expected[]
        {
            { 0x94, 0x00, Action::padMode,        0, 0 },
            { 0x97, 0x00, Action::padMode,        1, 0 },
            { 0x94, 0x11, Action::padLoop,        0, 0 },
            { 0x96, 0x12, Action::padLoop,        0, 1 },
            { 0x95, 0x14, Action::padLoop,        1, 3 },
            { 0x94, 0x17, Action::loopToggle,     0, 0 },
            { 0x97, 0x18, Action::loopReloop,     1, 0 },
            { 0x94, 0x21, Action::padSample,      0, 0 },
            { 0x95, 0x28, Action::padSample,      1, 7 },
            { 0x96, 0x24, Action::padSample,      0, 3 },
            { 0x96, 0x29, Action::samplerStop,    0, 0 },
            { 0x97, 0x30, Action::samplerStop,    1, 7 },
            { 0x94, 0x41, Action::padParam,       0, 0 },
            { 0x95, 0x44, Action::padParam,       1, 1 },
            { 0x96, 0x49, Action::padParamShift,  0, 0 },
            { 0x97, 0x4C, Action::padParamShift,  1, 1 },
        };

        for (const auto& e : expected)
        {
            INFO (juce::String::toHexString (e.status) << " " << juce::String::toHexString (e.number));
            const auto* control = mapping.findControl (e.status, e.number, false);
            REQUIRE (control != nullptr);
            REQUIRE (control->action == e.action);
            REQUIRE (control->deck == e.deck);
            REQUIRE (control->slot == e.slot);
        }

        // The mode is carried in the velocity, so it is read as a value.
        REQUIRE (mapping.findControl (0x94, 0x00, false)->mode == opendj::ValueMode::absolute);

        // Loop in and out share the loop pads' note range and are unchanged.
        REQUIRE (mapping.findControl (0x94, 0x15, false)->action == Action::loopIn);
        REQUIRE (mapping.findControl (0x95, 0x16, false)->action == Action::loopOut);
    }
}

//==============================================================================
// The action registry itself. A mapping file names actions as strings, so a
// name that does not round-trip is a control that silently stops working.

TEST_CASE ("every action has a name and every name finds its action", "[mapping][actions]")
{
    using namespace opendj;

    // Action::none is the answer for anything unrecognised, so it is deliberately
    // not in the table and is checked separately below.
    for (int i = 1; i <= (int) Action::shift; ++i)
    {
        const auto action = (Action) i;
        const auto name = toString (action);

        INFO ("action number " << i << " named " << name);

        // A name of "none" here means the table is shorter than the enum, which
        // is what happens when an action is added and its entry is not.
        REQUIRE (name != "none");
        REQUIRE (actionFromString (name) == action);
    }

    REQUIRE (toString (Action::none) == "none");
    REQUIRE (actionFromString ("no such action") == Action::none);
    REQUIRE (actionFromString ("") == Action::none);
}

TEST_CASE ("the four deck and sampler actions are reachable from a mapping", "[mapping][actions]")
{
    using namespace opendj;

    REQUIRE (actionFromString ("deck.select") == Action::deckSelect);
    REQUIRE (actionFromString ("deck.swap") == Action::deckSwap);
    REQUIRE (actionFromString ("mixer.crossfader_assign") == Action::channelCrossfaderAssign);
    REQUIRE (actionFromString ("sampler.trigger") == Action::samplerTrigger);
    REQUIRE (actionFromString ("sampler.stop") == Action::samplerStop);
    REQUIRE (actionFromString ("sampler.gain") == Action::samplerGain);
    REQUIRE (actionFromString ("mic.toggle") == Action::micToggle);
    REQUIRE (actionFromString ("mic.gain") == Action::micGain);
    REQUIRE (actionFromString ("mic.talkover") == Action::micTalkover);

    // The sampler and mic levels are knobs; the pads and switches are buttons.
    REQUIRE (isContinuous (Action::samplerGain));
    REQUIRE (isContinuous (Action::micGain));
    REQUIRE (! isContinuous (Action::micToggle));
    REQUIRE (! isContinuous (Action::micTalkover));
    REQUIRE (! isContinuous (Action::samplerTrigger));
    REQUIRE (! isContinuous (Action::deckSwap));
}

TEST_CASE ("the shipped DJ-202 mapping reaches the deck select and sampler", "[midi][mapping][dj202]")
{
    const auto file = findShippedMapping();

    if (! file.existsAsFile())
        SUCCEED ("mapping file not found beside the test binary");
    else
    {
        opendj::MidiMapping mapping;
        juce::StringArray warnings;
        REQUIRE (opendj::MidiMapping::loadFromFile (file, mapping, warnings).wasOk());
        INFO (warnings.joinIntoString ("; "));
        REQUIRE (warnings.isEmpty());

        // DECK swaps the A/B pair for C/D: the DJ-202 has two jog wheels, so
        // there is never a reason to look at one side of each pair at once.
        for (const auto status : { 0x90, 0x91 })
        {
            const auto* control = mapping.findControl (status, 0x08, false);
            REQUIRE (control != nullptr);
            REQUIRE (control->action == opendj::Action::deckSwap);
        }

        // And it survives a stray press of DECK itself.
        REQUIRE (mapping.findControl (0x92, 0x08, false) != nullptr);
        REQUIRE (mapping.findControl (0x93, 0x08, false) != nullptr);

        // The TR/SAMPLER row is global, not per deck, which is where OpenDJ's
        // sampler lives too.
        struct Expected { int number; int slot; };

        const Expected triggers[]
        {
            { 0x21, 0 }, { 0x22, 1 }, { 0x23, 2 }, { 0x24, 3 },
            { 0x25, 4 }, { 0x26, 5 }, { 0x2E, 6 }, { 0x2F, 7 },
        };

        for (const auto& e : triggers)
        {
            INFO ("note " << juce::String::toHexString (e.number));
            const auto* control = mapping.findControl (0x9F, e.number, false);
            REQUIRE (control != nullptr);
            REQUIRE (control->action == opendj::Action::samplerTrigger);
            REQUIRE (control->slot == e.slot);
        }

        const auto* level = mapping.findControl (0xBF, 0x1A, false);
        REQUIRE (level != nullptr);
        REQUIRE (level->action == opendj::Action::samplerGain);
    }
}

TEST_CASE ("the shipped DJ-202 mapping reaches the FX section", "[midi][mapping][dj202]")
{
    const auto file = findShippedMapping();

    if (! file.existsAsFile())
        SUCCEED ("mapping file not found beside the test binary");
    else
    {
        opendj::MidiMapping mapping;
        juce::StringArray warnings;
        REQUIRE (opendj::MidiMapping::loadFromFile (file, mapping, warnings).wasOk());
        INFO (warnings.joinIntoString ("; "));
        REQUIRE (warnings.isEmpty());

        // FX1 arms echo, FX2 arms reverb, on both sides and on both halves of
        // the deck toggle. Notes 0x98/0x99 are the untoggled pair; 0x9A/0x9B
        // are what DECK moves them to.
        struct Select { int status, number, deck, slot; };

        const Select selects[]
        {
            { 0x98, 0x00, 0, 0 }, { 0x98, 0x01, 0, 1 },
            { 0x99, 0x00, 1, 0 }, { 0x99, 0x01, 1, 1 },
            { 0x9A, 0x00, 0, 0 }, { 0x9A, 0x01, 0, 1 },
            { 0x9B, 0x00, 1, 0 }, { 0x9B, 0x01, 1, 1 },
        };

        for (const auto& e : selects)
        {
            INFO (juce::String::toHexString (e.status) << " " << juce::String::toHexString (e.number));
            const auto* control = mapping.findControl (e.status, e.number, false);
            REQUIRE (control != nullptr);
            REQUIRE (control->action == opendj::Action::channelFxSelect);
            REQUIRE (control->deck == e.deck);
            REQUIRE (control->slot == e.slot);
        }

        // FX3 and FX ON/TAP are recognised by the hardware but have nothing to
        // reach: OpenDJ has two effects, not three, and the depth knob is
        // already how an effect is switched off.
        REQUIRE (mapping.findControl (0x98, 0x02, false) == nullptr);
        REQUIRE (mapping.findControl (0x98, 0x04, false) == nullptr);

        // The depth knob only binds CC 0x00 of the three the hardware sends at
        // once for a single turn, or one hand movement would write the mapping
        // three times.
        for (const auto status : { 0xB8, 0xB9, 0xBA, 0xBB })
        {
            const auto* depth = mapping.findControl (status, 0x00, false);
            REQUIRE (depth != nullptr);
            REQUIRE (depth->action == opendj::Action::channelFxDepth);

            REQUIRE (mapping.findControl (status, 0x01, false) == nullptr);
            REQUIRE (mapping.findControl (status, 0x02, false) == nullptr);
        }
    }
}

TEST_CASE ("every shipped mapping loads without warnings", "[midi][mapping][shipped]")
{
    // At least the DJ-202 and the ten taken from Mixxx.
    REQUIRE (shippedMappings().size() >= 11);
}

TEST_CASE ("no shipped mapping gives one message two meanings", "[midi][mapping][shipped]")
{
    for (const auto& [file, mapping] : shippedMappings())
    {
        std::set<std::tuple<int, int, bool>> seen;

        for (const auto& control : mapping.controls)
        {
            INFO (file << ": " << control.name);
            REQUIRE (seen.insert ({ control.status, control.number, control.requiresShift }).second);

            if (control.fineNumber >= 0)
                REQUIRE (seen.insert ({ control.status, control.fineNumber, control.requiresShift }).second);
        }
    }
}

TEST_CASE ("no shipped mapping drives one light from two controls", "[midi][mapping][shipped]")
{
    // Two controls on one light that disagree would flip it every feedback tick.
    for (const auto& [file, mapping] : shippedMappings())
    {
        std::map<std::pair<int, int>, juce::String> lights;

        for (const auto& control : mapping.controls)
        {
            if (control.feedbackNumber < 0)
                continue;

            auto& holder = lights[{ control.status & 0x0F, control.feedbackNumber }];

            INFO (file << ": " << control.name << " and " << holder);
            REQUIRE (holder.isEmpty());
            holder = control.name;
        }
    }
}

TEST_CASE ("a shipped mapping's device hints cannot catch another controller", "[midi][mapping][shipped]")
{
    // Hints are substrings and the first match wins, so a loose one would take
    // over a model it was not written for.
    const auto all = shippedMappings();

    for (const auto& [file, mapping] : all)
    {
        REQUIRE_FALSE (mapping.deviceNameHints.isEmpty());

        for (const auto& hint : mapping.deviceNameHints)
        {
            for (const auto& [otherFile, other] : all)
            {
                if (otherFile == file)
                    continue;

                INFO (file << " hint " << hint << " against " << otherFile);
                REQUIRE_FALSE (other.matchesDeviceName (hint));
            }
        }
    }
}

TEST_CASE ("the mappings taken from Mixxx reach the essentials of each controller", "[midi][mapping][imported]")
{
    using opendj::Action;
    using opendj::ValueMode;

    struct Expected
    {
        const char* file;
        int ticks;
        Message playA, playB, touchA, touchB, turnA, turnB, tempoA, tempoB;
        ValueMode jogMode, tempoMode;
        bool tempoInverted;
        size_t initMessages;
    };

    const Expected models[] = {
        { "pioneer-ddj-flx4.json", 720, { 0x90, 0x0B }, { 0x91, 0x0B }, { 0x90, 0x36 }, { 0x91, 0x36 },
          { 0xB0, 0x22 }, { 0xB1, 0x22 }, { 0xB0, 0x00 }, { 0xB1, 0x00 },
          ValueMode::relativeOffset, ValueMode::absolute14Bit, true, 1 },
        { "pioneer-ddj-400.json", 720, { 0x90, 0x0B }, { 0x91, 0x0B }, { 0x90, 0x36 }, { 0x91, 0x36 },
          { 0xB0, 0x22 }, { 0xB1, 0x22 }, { 0xB0, 0x00 }, { 0xB1, 0x00 },
          ValueMode::relativeOffset, ValueMode::absolute14Bit, true, 1 },
        { "hercules-djcontrol-inpulse-200.json", 248, { 0x91, 0x07 }, { 0x92, 0x07 }, { 0x91, 0x08 }, { 0x92, 0x08 },
          { 0xB1, 0x0A }, { 0xB2, 0x0A }, { 0xB1, 0x08 }, { 0xB2, 0x08 },
          ValueMode::relativeTwosComplement, ValueMode::absolute14Bit, false, 1 },
        { "hercules-djcontrol-inpulse-300.json", 248, { 0x91, 0x07 }, { 0x92, 0x07 }, { 0x91, 0x08 }, { 0x92, 0x08 },
          { 0xB1, 0x0A }, { 0xB2, 0x0A }, { 0xB1, 0x08 }, { 0xB2, 0x08 },
          ValueMode::relativeTwosComplement, ValueMode::absolute14Bit, false, 1 },
        { "hercules-djcontrol-starlight.json", 248, { 0x91, 0x07 }, { 0x92, 0x07 }, { 0x91, 0x08 }, { 0x92, 0x08 },
          { 0xB1, 0x0A }, { 0xB2, 0x0A }, { 0xB1, 0x08 }, { 0xB2, 0x08 },
          ValueMode::relativeTwosComplement, ValueMode::absolute14Bit, false, 1 },
        { "denon-mc4000.json", 605, { 0x90, 0x00 }, { 0x91, 0x00 }, { 0x90, 0x06 }, { 0x91, 0x06 },
          { 0xB0, 0x06 }, { 0xB1, 0x06 }, { 0xB0, 0x09 }, { 0xB1, 0x09 },
          ValueMode::relativeTwosComplement, ValueMode::absolute14Bit, false, 1 },
        { "reloop-mixage.json", 620, { 0x90, 0x0C }, { 0x90, 0x1A }, { 0x90, 0x24 }, { 0x90, 0x25 },
          { 0xB0, 0x24 }, { 0xB0, 0x25 }, { 0xE0, 0x00 }, { 0xE1, 0x00 },
          ValueMode::relativeOffset, ValueMode::pitchBend14, false, 0 },
        { "numark-mixtrack-platinum-fx.json", 1024, { 0x90, 0x00 }, { 0x91, 0x00 }, { 0x90, 0x06 }, { 0x91, 0x06 },
          { 0xB0, 0x06 }, { 0xB1, 0x06 }, { 0xB0, 0x09 }, { 0xB1, 0x09 },
          ValueMode::relativeTwosComplement, ValueMode::absolute14Bit, true, 5 },
        { "pioneer-ddj-sb3.json", 720, { 0x90, 0x0B }, { 0x91, 0x0B }, { 0x90, 0x36 }, { 0x91, 0x36 },
          { 0xB0, 0x22 }, { 0xB1, 0x22 }, { 0xB0, 0x00 }, { 0xB1, 0x00 },
          ValueMode::relativeOffset, ValueMode::absolute14Bit, false, 2 },
        { "hercules-djcontrol-inpulse-500.json", 720, { 0x91, 0x07 }, { 0x92, 0x07 }, { 0x91, 0x08 }, { 0x92, 0x08 },
          { 0xB1, 0x0A }, { 0xB2, 0x0A }, { 0xB1, 0x08 }, { 0xB2, 0x08 },
          ValueMode::relativeTwosComplement, ValueMode::absolute14Bit, false, 1 },
    };

    for (const auto& model : models)
    {
        INFO (model.file);
        const auto mapping = shippedMapping (model.file);

        REQUIRE (mapping.jogTicksPerRevolution == model.ticks);
        REQUIRE (mapping.initMessages.size() == model.initMessages);

        REQUIRE (requireControl (mapping, model.playA, Action::deckPlayToggle, 0).feedbackNumber == model.playA.number);
        requireControl (mapping, model.playB, Action::deckPlayToggle, 1);

        requireControl (mapping, model.touchA, Action::jogTouch, 0);
        requireControl (mapping, model.touchB, Action::jogTouch, 1);

        REQUIRE (requireControl (mapping, model.turnA, Action::jogTurn, 0).mode == model.jogMode);
        REQUIRE (requireControl (mapping, model.turnB, Action::jogTurn, 1).mode == model.jogMode);

        const auto& tempoA = requireControl (mapping, model.tempoA, Action::deckTempo, 0);
        const auto& tempoB = requireControl (mapping, model.tempoB, Action::deckTempo, 1);

        REQUIRE (tempoA.mode == model.tempoMode);
        REQUIRE (tempoB.mode == model.tempoMode);
        REQUIRE (tempoA.inverted == model.tempoInverted);
        REQUIRE (tempoB.inverted == model.tempoInverted);
    }
}

TEST_CASE ("only the FLX4 needs reminding to keep talking", "[midi][mapping][imported]")
{
    const auto flx4 = shippedMapping ("pioneer-ddj-flx4.json");
    REQUIRE (flx4.keepAliveIntervalMs == 200);
    REQUIRE (flx4.keepAliveMessages.size() == 1);

    REQUIRE (shippedMapping ("pioneer-ddj-400.json").keepAliveIntervalMs == 0);
}

TEST_CASE ("a Hercules platter stays on its deck while Shift is held", "[midi][mapping][imported]")
{
    using opendj::Action;

    // Shift moves these onto MIDI channels of their own, and a hand that lifts
    // after Shift went down has to be heard as released all the same.
    const auto mapping = shippedMapping ("hercules-djcontrol-inpulse-200.json");

    requireControl (mapping, { 0x94, 0x08 }, Action::jogTouch, 0);
    requireControl (mapping, { 0x95, 0x08 }, Action::jogTouch, 1);
    requireControl (mapping, { 0xB4, 0x0A }, Action::jogTurn, 0);
    requireControl (mapping, { 0xB5, 0x0A }, Action::jogTurn, 1);
}

TEST_CASE ("the Pioneer pads reach what their script would have", "[midi][mapping][imported]")
{
    using opendj::Action;

    for (const auto* file : { "pioneer-ddj-flx4.json", "pioneer-ddj-400.json" })
    {
        INFO (file);
        const auto mapping = shippedMapping (file);

        REQUIRE (requireControl (mapping, { 0x97, 0x00 }, Action::hotCue, 0).slot == 0);
        REQUIRE (requireControl (mapping, { 0x99, 0x07 }, Action::hotCue, 1).slot == 7);
        REQUIRE (requireControl (mapping, { 0x98, 0x00 }, Action::hotCueClear, 0).slot == 0);

        // Pads run back 1, forward 1, back 2, forward 2 and so on. Slot 2 is one beat.
        REQUIRE (requireControl (mapping, { 0x97, 0x20 }, Action::beatJumpBack, 0).slot == 2);
        REQUIRE (requireControl (mapping, { 0x97, 0x21 }, Action::beatJumpForward, 0).slot == 2);
        REQUIRE (requireControl (mapping, { 0x99, 0x27 }, Action::beatJumpForward, 1).slot == 5);

        // The right hand's pads reach the same eight slots as the left's.
        const auto* left = mapping.findControl (0x97, 0x30, false);
        const auto* right = mapping.findControl (0x99, 0x37, false);

        REQUIRE (left != nullptr);
        REQUIRE (right != nullptr);
        REQUIRE (left->action == Action::samplerTrigger);
        REQUIRE (left->slot == 0);
        REQUIRE (right->slot == 7);

        requireControl (mapping, { 0x90, 0x67 }, Action::jogTouch, 0);
    }
}

TEST_CASE ("the Mixage's lights come from its script's table", "[midi][mapping][imported]")
{
    using opendj::Action;

    const auto mapping = shippedMapping ("reloop-mixage.json");

    REQUIRE (requireControl (mapping, { 0x90, 0x1A }, Action::deckPlayToggle, 1).feedbackNumber == 0x1A);
    REQUIRE (requireControl (mapping, { 0x90, 0x0E }, Action::channelCueToggle, 0).feedbackNumber == 0x0E);
}

TEST_CASE ("the mappings translated from components scripts reach what the script did", "[midi][mapping][imported]")
{
    using opendj::Action;

    // The Mixtrack sends decks C and D on channels of their own, and its pads
    // are hot cues, shift clearing one.
    const auto mixtrack = shippedMapping ("numark-mixtrack-platinum-fx.json");
    requireControl (mixtrack, { 0x92, 0x00 }, Action::deckPlayToggle, 2);
    requireControl (mixtrack, { 0x93, 0x00 }, Action::deckPlayToggle, 3);
    requireControl (mixtrack, { 0x94, 0x14 }, Action::hotCue, 0);
    REQUIRE (requireControl (mixtrack, { 0x94, 0x1C }, Action::hotCueClear, 0).slot == 0);

    // The SB3 sends its tempo fader again on another pair while shift is held,
    // and each pair keeps its own fine half.
    const auto sb3 = shippedMapping ("pioneer-ddj-sb3.json");
    REQUIRE (requireControl (sb3, { 0xB0, 0x00 }, Action::deckTempo, 0).fineNumber == 0x20);
    REQUIRE (requireControl (sb3, { 0xB0, 0x05 }, Action::deckTempo, 0).fineNumber == 0x25);

    // The Inpulse 500's pads are on channels of their own, deck B's beat jump
    // pads included, which the Mixxx file files under deck A.
    const auto inpulse = shippedMapping ("hercules-djcontrol-inpulse-500.json");
    requireControl (inpulse, { 0x96, 0x00 }, Action::hotCue, 0);
    requireControl (inpulse, { 0x97, 0x00 }, Action::hotCue, 1);
    REQUIRE (requireControl (inpulse, { 0x97, 0x71 }, Action::beatJumpForward, 1).slot == 2);
}
