/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "control/KeyMap.h"

namespace opendj
{

/** Choose an action, press a key, and the key does it from then on.

    Built the way the controller's learn is, because it is the same job: the
    same list of actions, and saved as soon as it is made.
*/
class KeyboardSetupComponent final : public juce::Component,
                                     private juce::ListBoxModel
{
public:
    /** `save` is called after every change, and returns why it failed if it did.
        `notes` is what was wrong with the file when it was read. */
    KeyboardSetupComponent (KeyMap& keyMapToEdit, std::function<juce::Result()> save,
                            const juce::StringArray& notes);

    void paint (juce::Graphics& g) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;
    void focusLost (FocusChangeType cause) override;

private:
    KeyBinding chosenBinding() const;
    void showBinding (const KeyBinding& binding);
    void setCapturing (bool shouldCapture);
    void refreshControls();
    void save (const juce::String& whatHappened);

    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRowSelected) override;
    void deleteKeyPressed (int lastRowSelected) override;

    void removeSelected();

    KeyMap& keyMap;
    std::function<juce::Result()> saveKeyMap;

    juce::ListBox list { "Keys", this };
    juce::ComboBox actionBox, deckBox, slotBox;
    juce::Slider valueSlider;
    juce::TextButton captureButton, removeButton { "Remove" }, defaultsButton { "Defaults" };
    juce::Label status;

    bool capturing = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyboardSetupComponent)
};

} // namespace opendj
