/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "control/KeyMap.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace opendj
{

namespace
{
    constexpr int numSlots = 8;

    bool isMasterFx (Action action)
    {
        return action == Action::masterFxToggle || action == Action::masterFxOn
            || action == Action::masterFxWet    || action == Action::masterFxParam
            || action == Action::masterFxType   || action == Action::masterFxNextType;
    }

    juce::String deckName (int deck)
    {
        if (deck == KeyBinding::leftDeck)   return "left";
        if (deck == KeyBinding::rightDeck)  return "right";

        return juce::String::charToString ((juce::juce_wchar) ('A' + deck));
    }

    std::optional<int> parseDeck (const juce::var& value)
    {
        if (value.isVoid())
            return KeyBinding::leftDeck;

        // A number means what it means in a controller's mapping.
        if (value.isInt() || value.isInt64())
        {
            const auto index = static_cast<int> (value);
            return juce::isPositiveAndBelow (index, AudioEngine::numDecks) ? std::optional<int> (index)
                                                                           : std::nullopt;
        }

        const auto text = value.toString().trim();

        if (text.equalsIgnoreCase ("left"))   return KeyBinding::leftDeck;
        if (text.equalsIgnoreCase ("right"))  return KeyBinding::rightDeck;

        for (int i = 0; i < AudioEngine::numDecks; ++i)
            if (text.equalsIgnoreCase (deckName (i)))
                return i;

        return {};
    }
}

juce::String KeyBinding::describe() const
{
    juce::String text;

    if (actionTakesDeck (action))
    {
        if (isMasterFx (action))
            text << "FX " << (resolveDeck ({ 0, 1 }) + 1) << ": ";
        else if (deck < 0)
            text << (deck == leftDeck ? "Left deck: " : "Right deck: ");
        else
            text << "Deck " << deckName (deck) << ": ";
    }

    text << toString (action);

    if (actionTakesSlot (action))
        text << " " << (slot + 1);

    if (KeyMap::isStepped (action))
        text << (value > 0.0f ? " +" : " ") << juce::roundToInt (value);
    else if (isContinuous (action))
        text << " to " << juce::roundToInt (value * 100.0f) << "%";

    return text;
}

int KeyBinding::resolveDeck (const std::array<int, 2>& visibleDecks) const
{
    if (deck >= 0)
        return deck;

    const auto side = deck == rightDeck ? 1 : 0;

    // A master effect's deck is which of the two units it is, and they do not
    // move when the decks are swapped.
    return isMasterFx (action) ? side : visibleDecks[(size_t) side];
}

//==============================================================================

KeyMap KeyMap::defaults()
{
    KeyMap map;

    map.set ({ "Q", Action::deckCue, KeyBinding::leftDeck });
    map.set ({ "W", Action::deckPlayToggle, KeyBinding::leftDeck });
    map.set ({ "O", Action::deckCue, KeyBinding::rightDeck });
    map.set ({ "P", Action::deckPlayToggle, KeyBinding::rightDeck });

    // So a machine with no controller on it still has eight sounds under one
    // hand.
    for (int pad = 0; pad < Sampler::numPads; ++pad)
        map.set ({ juce::String (pad + 1), Action::samplerTrigger, KeyBinding::leftDeck, pad });

    return map;
}

juce::Result KeyMap::loadFromFile (const juce::File& file, KeyMap& destination, juce::StringArray& warnings)
{
    juce::var json;

    if (const auto parsed = juce::JSON::parse (file.loadFileAsString(), json); parsed.failed())
        return juce::Result::fail (file.getFileName() + ": " + parsed.getErrorMessage());

    return loadFromJson (json, destination, warnings);
}

juce::Result KeyMap::loadFromJson (const juce::var& json, KeyMap& destination, juce::StringArray& warnings)
{
    // An empty list is a keyboard somebody cleared, which is allowed. No list
    // at all is some other file.
    const auto* list = json.getProperty ("keys", {}).getArray();

    if (list == nullptr)
        return juce::Result::fail ("Not a key map: it has no list of keys.");

    destination = {};

    for (const auto& entry : *list)
    {
        KeyBinding binding;
        binding.key = entry.getProperty ("key", {}).toString().trim();

        const auto actionName = entry.getProperty ("action", {}).toString();
        binding.action = actionFromString (actionName);

        const auto what = "\"" + binding.key + "\": ";

        if (binding.key.isEmpty())
        {
            warnings.add ("A binding names no key.");
            continue;
        }

        if (isReserved (binding.key))
        {
            warnings.add (what + "OpenDJ keeps this key for itself.");
            continue;
        }

        if (! canBind (binding.action))
        {
            warnings.add (what + "a key cannot do \"" + actionName + "\".");
            continue;
        }

        const auto deck = parseDeck (entry.getProperty ("deck", {}));

        if (! deck.has_value())
        {
            warnings.add (what + "there is no deck \"" + entry.getProperty ("deck", {}).toString() + "\".");
            continue;
        }

        binding.deck = *deck;
        binding.slot = juce::jlimit (0, numSlots - 1, static_cast<int> (entry.getProperty ("slot", 0)));

        const auto value = static_cast<float> (static_cast<double> (entry.getProperty ("value", 1.0)));
        binding.value = ! std::isfinite (value)     ? 1.0f
                      : isStepped (binding.action) ? juce::jlimit (-100.0f, 100.0f, value)
                                                   : juce::jlimit (0.0f, 1.0f, value);

        if (const auto replaced = destination.set (binding); replaced.isNotEmpty())
            warnings.add (what + "bound twice, so it no longer does " + replaced + ".");
    }

    return juce::Result::ok();
}

juce::var KeyMap::toJson() const
{
    juce::Array<juce::var> list;

    for (const auto& binding : bindings)
    {
        auto* entry = new juce::DynamicObject();
        entry->setProperty ("key", binding.key);
        entry->setProperty ("action", toString (binding.action));

        if (actionTakesDeck (binding.action))
            entry->setProperty ("deck", deckName (binding.deck));

        if (actionTakesSlot (binding.action))
            entry->setProperty ("slot", binding.slot);

        if (isContinuous (binding.action))
            entry->setProperty ("value", binding.value);

        list.add (juce::var (entry));
    }

    auto* root = new juce::DynamicObject();
    root->setProperty ("keys", list);
    return juce::var (root);
}

juce::Result KeyMap::saveToFile (const juce::File& file) const
{
    if (const auto made = file.getParentDirectory().createDirectory(); made.failed())
        return made;

    const auto temporary = file.getSiblingFile (file.getFileName() + ".tmp");

    if (! temporary.replaceWithText (juce::JSON::toString (toJson(), false)) || ! temporary.moveFileTo (file))
        return juce::Result::fail ("Could not write " + file.getFullPathName());

    return juce::Result::ok();
}

const KeyBinding* KeyMap::find (const juce::String& key) const
{
    const auto exact = [this] (const juce::String& name) -> const KeyBinding*
    {
        for (const auto& binding : bindings)
            if (binding.key.equalsIgnoreCase (name))
                return &binding;

        return nullptr;
    };

    if (const auto* binding = exact (key))
        return binding;

    return key.startsWithIgnoreCase ("shift + ") ? exact (key.substring (8)) : nullptr;
}

juce::String KeyMap::set (const KeyBinding& binding)
{
    for (auto& existing : bindings)
    {
        if (existing.key.equalsIgnoreCase (binding.key))
        {
            const auto replaced = existing.describe();
            existing = binding;
            return replaced;
        }
    }

    bindings.push_back (binding);
    return {};
}

bool KeyMap::remove (const juce::String& key)
{
    const auto before = bindings.size();

    bindings.erase (std::remove_if (bindings.begin(), bindings.end(),
                                    [&key] (const auto& binding) { return binding.key.equalsIgnoreCase (key); }),
                    bindings.end());

    return bindings.size() != before;
}

bool KeyMap::isReserved (const juce::String& key)
{
    return key.equalsIgnoreCase ("F11") || key.equalsIgnoreCase ("escape");
}

bool KeyMap::canBind (Action action)
{
    return action != Action::none && action != Action::jogTouch
        && action != Action::jogTurn && action != Action::padMode;
}

bool KeyMap::isStepped (Action action)
{
    return action == Action::browseScroll || action == Action::deckWaveformZoom;
}

bool KeyMap::repeats (Action action)
{
    return isStepped (action)
        || action == Action::gridShiftEarlier
        || action == Action::gridShiftLater;
}

juce::String KeyMap::displayName (const juce::String& key)
{
    // The # key itself is described as "#", which has no number after it.
    const auto hash = key.lastIndexOfChar ('#');

    if (hash < 0 || hash == key.length() - 1)
        return key;

    auto code = key.substring (hash + 1).getHexValue32();

    // Above Latin-1 the number may be one of the platform's own for a key that
    // is not a letter at all.
    if (code < 0xa1 || code > 0xff)
        return key;

    // Capitals by hand, since the C library only knows the ASCII ones unless
    // the locale has been set. Latin-1 keeps its small letters 32 further on,
    // all but the division sign and the last, which has no capital here.
    if (code >= 0xe0 && code <= 0xfe && code != 0xf7)
        code -= 0x20;

    return key.substring (0, hash) + juce::String::charToString ((juce::juce_wchar) code);
}

//==============================================================================

bool KeyboardInput::keyPressed (const juce::String& key, int keyCode, const std::array<int, 2>& visibleDecks)
{
    const auto heldKey = std::find_if (held.begin(), held.end(),
                                       [keyCode] (const auto& h) { return h.keyCode == keyCode; });

    if (heldKey != held.end())
    {
        // Still the same press. Comparing the name as well keeps ctrl and Q
        // from turning into Q when the ctrl is let go of first.
        if (heldKey->key.equalsIgnoreCase (key) && KeyMap::repeats (heldKey->message.action))
            dispatcher.dispatch (heldKey->message);

        return true;
    }

    const auto* binding = keyMap.find (key);

    if (binding == nullptr)
        return false;

    const ActionMessage message { binding->action, binding->resolveDeck (visibleDecks), binding->slot,
                                  isContinuous (binding->action) ? binding->value : 1.0f };

    held.push_back ({ key, keyCode, message });
    dispatcher.dispatch (message);
    return true;
}

void KeyboardInput::releaseKeys (const std::function<bool (int keyCode)>& isDown)
{
    for (size_t i = 0; i < held.size();)
    {
        if (isDown (held[i].keyCode))
        {
            ++i;
            continue;
        }

        auto message = held[i].message;
        held.erase (held.begin() + (std::ptrdiff_t) i);

        // A level stays where the key put it.
        if (! isContinuous (message.action))
        {
            message.value = 0.0f;
            dispatcher.dispatch (message);
        }
    }
}

} // namespace opendj
