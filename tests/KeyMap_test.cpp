/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "control/ActionDispatcher.h"
#include "control/KeyMap.h"
#include "core/AudioEngine.h"

#include <set>
#include <vector>

using namespace opendj;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr std::array<int, 2> decksAandB { 0, 1 };
    constexpr std::array<int, 2> decksCandD { 2, 3 };

    const auto nothingDown = [] (int) { return false; };

    /** An engine with a keyboard on it. */
    struct Keyboard
    {
        AudioEngine engine;
        ActionDispatcher dispatcher { engine };
        KeyboardInput input { dispatcher };

        bool press (const juce::String& key, int code, std::array<int, 2> visible = decksAandB)
        {
            return input.keyPressed (key, code, visible);
        }
    };

    KeyMap parse (const juce::String& text, juce::StringArray& warnings)
    {
        KeyMap map;
        REQUIRE (KeyMap::loadFromJson (juce::JSON::parse (text), map, warnings).wasOk());
        return map;
    }
}

TEST_CASE ("The default keys are the ones OpenDJ always had", "[keymap]")
{
    const auto map = KeyMap::defaults();

    REQUIRE (map.getBindings().size() == 12);

    REQUIRE (map.find ("Q")->action == Action::deckCue);
    REQUIRE (map.find ("W")->action == Action::deckPlayToggle);
    REQUIRE (map.find ("O")->action == Action::deckCue);
    REQUIRE (map.find ("P")->action == Action::deckPlayToggle);

    REQUIRE (map.find ("Q")->resolveDeck (decksCandD) == 2);
    REQUIRE (map.find ("P")->resolveDeck (decksCandD) == 3);

    for (int pad = 0; pad < 8; ++pad)
    {
        const auto* binding = map.find (juce::String (pad + 1));
        REQUIRE (binding != nullptr);
        REQUIRE (binding->action == Action::samplerTrigger);
        REQUIRE (binding->slot == pad);
    }

    REQUIRE (map.find ("X") == nullptr);
}

TEST_CASE ("A key map survives being written and read back", "[keymap]")
{
    KeyMap map;
    map.set ({ "ctrl + F5", Action::hotCue, 2, 5 });
    map.set ({ "spacebar", Action::deckPlayToggle, KeyBinding::rightDeck });
    map.set ({ "Z", Action::crossfader, KeyBinding::leftDeck, 0, 0.25f });
    map.set ({ "page up", Action::browseScroll, KeyBinding::leftDeck, 0, -10.0f });

    const juce::TemporaryFile file (".json");
    REQUIRE (map.saveToFile (file.getFile()).wasOk());

    KeyMap read;
    juce::StringArray warnings;
    REQUIRE (KeyMap::loadFromFile (file.getFile(), read, warnings).wasOk());
    REQUIRE (warnings.isEmpty());
    REQUIRE (read.getBindings().size() == 4);

    REQUIRE (read.find ("ctrl + F5")->action == Action::hotCue);
    REQUIRE (read.find ("ctrl + F5")->deck == 2);
    REQUIRE (read.find ("ctrl + F5")->slot == 5);
    REQUIRE (read.find ("spacebar")->deck == KeyBinding::rightDeck);
    REQUIRE_THAT (read.find ("Z")->value, WithinAbs (0.25, 1.0e-6));
    REQUIRE_THAT (read.find ("page up")->value, WithinAbs (-10.0, 1.0e-6));

    // A keyboard with every key taken away stays that way.
    REQUIRE (KeyMap().saveToFile (file.getFile()).wasOk());
    REQUIRE (KeyMap::loadFromFile (file.getFile(), read, warnings).wasOk());
    REQUIRE (read.getBindings().empty());
}

TEST_CASE ("Every action a key can do survives the file", "[keymap]")
{
    KeyMap map;
    int number = 0;

    for (int i = 1; i <= (int) lastAction; ++i)
        if (KeyMap::canBind ((Action) i))
            map.set ({ "key " + juce::String (++number), (Action) i, 1, 1, 0.5f });

    KeyMap read;
    juce::StringArray warnings;
    REQUIRE (KeyMap::loadFromJson (map.toJson(), read, warnings).wasOk());
    REQUIRE (warnings.isEmpty());
    REQUIRE (read.getBindings().size() == map.getBindings().size());

    for (size_t i = 0; i < map.getBindings().size(); ++i)
        REQUIRE (read.getBindings()[i].action == map.getBindings()[i].action);
}

TEST_CASE ("One bad binding does not cost the rest", "[keymap]")
{
    juce::StringArray warnings;

    const auto map = parse (R"({ "keys": [
        { "key": "A", "action": "deck.sync", "deck": "right" },
        { "key": "B", "action": "deck.snyc" },
        { "key": "",  "action": "deck.sync" },
        { "key": "F11", "action": "deck.sync" },
        { "key": "C", "action": "jog.turn" },
        { "key": "D", "action": "deck.sync", "deck": "E" },
        { "key": "E", "action": "deck.sync", "deck": 7 },
        { "key": "F", "action": "pad.hotcue", "deck": "c", "slot": 99 },
        { "key": "G", "action": "mixer.crossfader", "value": 12 },
        "nonsense",
        { "key": "a", "action": "deck.cue", "deck": 1 }
    ] })", warnings);

    REQUIRE (map.getBindings().size() == 3);
    REQUIRE (map.find ("A")->action == Action::deckCue);
    REQUIRE (map.find ("A")->deck == 1);
    REQUIRE (map.find ("F")->deck == 2);
    REQUIRE (map.find ("F")->slot == 7);
    REQUIRE_THAT (map.find ("G")->value, WithinAbs (1.0, 1.0e-6));
    REQUIRE (warnings.size() == 8);
    REQUIRE (warnings.joinIntoString ("\n").contains ("deck.snyc"));
}

TEST_CASE ("A file that is not a key map is refused", "[keymap]")
{
    KeyMap map;
    juce::StringArray warnings;

    REQUIRE (KeyMap::loadFromJson (juce::JSON::parse ("[]"), map, warnings).failed());
    REQUIRE (KeyMap::loadFromJson (juce::JSON::parse (R"({ "controls": [] })"), map, warnings).failed());

    const juce::TemporaryFile file (".json");
    file.getFile().replaceWithText ("{ \"keys\": [ {");
    REQUIRE (KeyMap::loadFromFile (file.getFile(), map, warnings).failed());
}

TEST_CASE ("A key does one thing, and says what it used to do", "[keymap]")
{
    auto map = KeyMap::defaults();

    REQUIRE (map.set ({ "q", Action::deckSync, KeyBinding::rightDeck }) == "Left deck: deck.cue");
    REQUIRE (map.find ("Q")->action == Action::deckSync);
    REQUIRE (map.getBindings().size() == 12);

    REQUIRE (map.set ({ "X", Action::deckSync, 2 }).isEmpty());
    REQUIRE (map.remove ("x"));
    REQUIRE_FALSE (map.remove ("x"));
    REQUIRE (map.find ("X") == nullptr);
}

TEST_CASE ("Shift alone is looked past, and other modifiers are not", "[keymap]")
{
    auto map = KeyMap::defaults();

    REQUIRE (map.find ("shift + 1") == map.find ("1"));
    REQUIRE (map.find ("ctrl + Q") == nullptr);
    REQUIRE (map.find ("ctrl + shift + Q") == nullptr);

    map.set ({ "shift + 1", Action::samplerStop });
    REQUIRE (map.find ("shift + 1")->action == Action::samplerStop);
    REQUIRE (map.find ("1")->action == Action::samplerTrigger);
}

TEST_CASE ("A key with no name of its own is shown as its letter", "[keymap]")
{
    REQUIRE (KeyMap::displayName ("#c5") == juce::String::fromUTF8 ("\xc3\x85"));
    REQUIRE (KeyMap::displayName ("ctrl + #f6") == juce::String::fromUTF8 ("ctrl + \xc3\x96"));
    REQUIRE (KeyMap::displayName ("#") == "#");
    REQUIRE (KeyMap::displayName ("ctrl + #") == "ctrl + #");
    REQUIRE (KeyMap::displayName ("#1f000") == "#1f000");
    REQUIRE (KeyMap::displayName ("spacebar") == "spacebar");
}

TEST_CASE ("Left and right name an effect unit, not a deck, for a master effect", "[keymap]")
{
    const KeyBinding binding { "X", Action::masterFxToggle, KeyBinding::rightDeck };

    REQUIRE (binding.resolveDeck (decksCandD) == 1);
    REQUIRE (binding.describe() == "FX 2: master_fx.toggle");

    Keyboard keyboard;
    keyboard.input.keyMap.set (binding);
    REQUIRE (keyboard.press ("X", 'X', decksCandD));
    REQUIRE (keyboard.engine.getMixer().getMasterEffects().isEnabled (1));
}

TEST_CASE ("A key reaches the engine, and one that means nothing is left alone", "[keymap]")
{
    Keyboard keyboard;

    keyboard.input.keyMap.set ({ "X", Action::crossfader, KeyBinding::leftDeck, 0, 0.0f });
    REQUIRE (keyboard.press ("X", 'X'));
    REQUIRE_THAT (keyboard.engine.getMixer().getCrossfaderPosition(), WithinAbs (-1.0, 1.0e-6));

    // Letting go leaves a level where it was put.
    keyboard.engine.getMixer().setCrossfaderPosition (0.5f);
    keyboard.input.releaseKeys (nothingDown);
    REQUIRE_THAT (keyboard.engine.getMixer().getCrossfaderPosition(), WithinAbs (0.5, 1.0e-6));

    REQUIRE_FALSE (keyboard.press ("Y", 'Y'));
}

TEST_CASE ("Holding a key toggles once, and letting go does not toggle back", "[keymap]")
{
    Keyboard keyboard;
    auto& mixer = keyboard.engine.getMixer();
    keyboard.input.keyMap.set ({ "X", Action::channelCueToggle, KeyBinding::rightDeck });

    for (int i = 0; i < 5; ++i)
        REQUIRE (keyboard.press ("X", 'X'));

    REQUIRE (mixer.isChannelCued (1));

    keyboard.input.releaseKeys (nothingDown);
    REQUIRE (mixer.isChannelCued (1));

    keyboard.press ("X", 'X');
    REQUIRE_FALSE (mixer.isChannelCued (1));
}

TEST_CASE ("A held action ends on the deck it began on, when its own key is let go", "[keymap]")
{
    Keyboard keyboard;
    auto& mixer = keyboard.engine.getMixer();
    keyboard.input.keyMap.set ({ "X", Action::channelCue, KeyBinding::leftDeck });
    keyboard.input.keyMap.set ({ "Y", Action::channelCue, KeyBinding::rightDeck });

    keyboard.press ("X", 'X');
    keyboard.press ("Y", 'Y');
    REQUIRE (mixer.isChannelCued (0));
    REQUIRE (mixer.isChannelCued (1));

    // C has taken A's place, and the key is still repeating.
    keyboard.press ("X", 'X', decksCandD);
    REQUIRE_FALSE (mixer.isChannelCued (2));

    keyboard.input.releaseKeys ([] (int code) { return code == 'Y'; });
    REQUIRE_FALSE (mixer.isChannelCued (0));
    REQUIRE (mixer.isChannelCued (1));
}

TEST_CASE ("Letting go of the modifier first does not become the plain key", "[keymap]")
{
    Keyboard keyboard;
    auto& mixer = keyboard.engine.getMixer();
    keyboard.input.keyMap.set ({ "ctrl + X", Action::channelCueToggle, 0 });
    keyboard.input.keyMap.set ({ "X", Action::channelCueToggle, 1 });

    keyboard.press ("ctrl + X", 'X');
    keyboard.press ("X", 'X');

    REQUIRE (mixer.isChannelCued (0));
    REQUIRE_FALSE (mixer.isChannelCued (1));
}

TEST_CASE ("Only the actions that move by steps go on repeating", "[keymap]")
{
    Keyboard keyboard;
    std::vector<int> moves;
    keyboard.dispatcher.browseScrollHandler = [&moves] (int rows) { moves.push_back (rows); };
    keyboard.input.keyMap.set ({ "cursor up", Action::browseScroll, KeyBinding::leftDeck, 0, -2.0f });

    for (int i = 0; i < 3; ++i)
        keyboard.press ("cursor up", 1000);

    keyboard.input.releaseKeys (nothingDown);
    REQUIRE (moves == std::vector<int> { -2, -2, -2 });
}
