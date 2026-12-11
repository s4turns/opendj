/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "control/ActionDispatcher.h"

#include <array>
#include <functional>
#include <vector>

namespace opendj
{

/** One key and what it does.

    The key is held as the text JUCE describes it with, "Q" or "ctrl + F5",
    rather than as a key press. That is what goes in the file, and it keeps this
    free of the interface, so it can be tested without one.
*/
struct KeyBinding
{
    /** Decks named by where they are rather than by letter: whichever deck is
        on that side of the window at the time. */
    static constexpr int leftDeck = -1;
    static constexpr int rightDeck = -2;

    juce::String key;
    Action action = Action::none;
    int deck = leftDeck;    ///< 0 to 3 for A to D, or one of the two above
    int slot = 0;

    /** What a continuous action is given: a level from 0 to 1, or for the ones
        that move by steps, how many. A press of anything else is always 1. */
    float value = 1.0f;

    /** "Left deck: deck.cue", "Deck C: pad.hotcue 3". */
    juce::String describe() const;

    /** The deck to send, given which two are on screen. */
    int resolveDeck (const std::array<int, 2>& visibleDecks) const;
};

/** Which key does what, as data, the way a controller's mapping is.

    A file of one's own replaces the defaults whole rather than being laid over
    them. Otherwise a key taken away on purpose would be back the next time.
*/
class KeyMap
{
public:
    /** What OpenDJ did before keys could be chosen: Q and W for the left deck,
        O and P for the right, and the number row for the sampler. */
    static KeyMap defaults();

    /** Reads a key map. A binding that cannot be read is left out and named in
        `warnings`, so one typo does not cost the whole keyboard. */
    static juce::Result loadFromFile (const juce::File& file, KeyMap& destination, juce::StringArray& warnings);
    static juce::Result loadFromJson (const juce::var& json, KeyMap& destination, juce::StringArray& warnings);

    juce::var toJson() const;

    /** Writes it out through a temporary file, so that a failed write leaves the
        last good copy where it was. */
    juce::Result saveToFile (const juce::File& file) const;

    const std::vector<KeyBinding>& getBindings() const noexcept { return bindings; }

    /** The binding a key press means, or null. Shift on its own is looked past
        when nothing is bound to it, since a keyboard that needs it for the
        number row should still get its sampler pads. */
    const KeyBinding* find (const juce::String& key) const;

    /** Puts a binding in, in place of whatever the key did before. A key can
        only do one thing. Returns what it used to do, or an empty string. */
    juce::String set (const KeyBinding& binding);

    bool remove (const juce::String& key);

    /** Whether the application keeps a key for itself: full screen, and the way
        out of it. */
    static bool isReserved (const juce::String& key);

    /** Whether a key can do an action at all. Some only mean something from a
        controller, such as a turning platter. */
    static bool canBind (Action action);

    /** Whether an action's value is a number of steps rather than a level. */
    static bool isStepped (Action action);

    /** Whether holding the key down should go on doing it. */
    static bool repeats (Action action);

    /** A key as a person would name it. JUCE describes a letter it has no name
        for by its number, which is every Å, Ä and Ö. */
    static juce::String displayName (const juce::String& key);

private:
    std::vector<KeyBinding> bindings;
};

/** Turns key presses into actions.

    Every key is sent as a press and a release, as a controller's button is, so
    that the actions that last as long as they are held work from here too.
    Message thread only.
*/
class KeyboardInput
{
public:
    explicit KeyboardInput (ActionDispatcher& dispatcherToUse) : dispatcher (dispatcherToUse) {}

    KeyMap keyMap = KeyMap::defaults();

    /** Returns true when the key meant something. `visibleDecks` are the decks
        on screen, left and right. */
    bool keyPressed (const juce::String& key, int keyCode, const std::array<int, 2>& visibleDecks);

    /** Lets go of every held key that is no longer down. */
    void releaseKeys (const std::function<bool (int keyCode)>& isDown);

private:
    /** The message is kept as it was sent, so swapping decks with a key held
        does not leave the first deck waiting for a release. */
    struct HeldKey
    {
        juce::String key;
        int keyCode = 0;
        ActionMessage message;
    };

    ActionDispatcher& dispatcher;
    std::vector<HeldKey> held;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyboardInput)
};

} // namespace opendj
