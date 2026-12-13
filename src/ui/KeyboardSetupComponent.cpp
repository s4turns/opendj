/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/KeyboardSetupComponent.h"

#include <map>

namespace opendj
{

namespace
{
    const juce::Colour panelColour { 0xff1c1c22 };
    const juce::Colour accentColour { 0xff35c2f0 };

    // The deck box's ids. A combo box keeps 0 for nothing chosen.
    constexpr int leftId = 1;
    constexpr int rightId = 2;
    constexpr int firstDeckId = 3;
}

KeyboardSetupComponent::KeyboardSetupComponent (KeyMap& keyMapToEdit, std::function<juce::Result()> save,
                                                const juce::StringArray& notes)
    : keyMap (keyMapToEdit), saveKeyMap (std::move (save))
{
    list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff101014));
    list.setRowHeight (20);
    addAndMakeVisible (list);

    {
        std::map<juce::String, juce::PopupMenu> groups;

        for (int i = 1; i <= (int) lastAction; ++i)
            if (KeyMap::canBind ((Action) i))
                groups[toString ((Action) i).upToFirstOccurrenceOf (".", false, false)]
                    .addItem (i, toString ((Action) i));

        for (auto& [group, menu] : groups)
            actionBox.getRootMenu()->addSubMenu (group, menu);
    }

    actionBox.setTextWhenNothingSelected ("Choose what a key should do...");
    actionBox.onChange = [this] { refreshControls(); };
    addAndMakeVisible (actionBox);

    deckBox.addItem ("Left", leftId);
    deckBox.addItem ("Right", rightId);

    for (int deck = 0; deck < AudioEngine::numDecks; ++deck)
        deckBox.addItem (juce::String::charToString ((juce::juce_wchar) ('A' + deck)), firstDeckId + deck);

    deckBox.setSelectedId (leftId, juce::dontSendNotification);
    deckBox.setTooltip ("Which deck it works on. Left and right are whichever deck is on that side of the "
                        "window. For a master effect, left is FX 1 and right is FX 2");
    addAndMakeVisible (deckBox);

    for (int slot = 0; slot < 8; ++slot)
        slotBox.addItem (juce::String (slot + 1), slot + 1);

    slotBox.setSelectedId (1, juce::dontSendNotification);
    slotBox.setTooltip ("Which one of several: a hot cue, a pad, a loop length, an EQ band");
    addAndMakeVisible (slotBox);

    valueSlider.setSliderStyle (juce::Slider::LinearBar);
    valueSlider.setTooltip ("The level the key sets, or how many rows or steps it moves");
    addAndMakeVisible (valueSlider);

    captureButton.setTooltip ("Then press the key it should be on. It is saved straight away");
    captureButton.onClick = [this] { setCapturing (! capturing); };
    addAndMakeVisible (captureButton);

    removeButton.onClick = [this] { removeSelected(); };
    addAndMakeVisible (removeButton);

    defaultsButton.setTooltip ("Puts every key back the way OpenDJ came");
    defaultsButton.onClick = [safe = juce::Component::SafePointer<KeyboardSetupComponent> (this)]
    {
        juce::NativeMessageBox::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon,
            "Put back the default keys?", "Every shortcut of your own will be lost.", nullptr,
            juce::ModalCallbackFunction::create ([safe] (int result)
            {
                if (safe == nullptr || result != 1)
                    return;

                safe->keyMap = KeyMap::defaults();
                safe->save ("The default keys are back");
            }));
    };
    addAndMakeVisible (defaultsButton);

    // The keyboard has to be this panel's for it to catch the key, and a button
    // that has just been clicked would otherwise be holding it.
    for (auto* component : std::initializer_list<juce::Component*> { &captureButton, &removeButton, &defaultsButton })
        component->setWantsKeyboardFocus (false);

    setWantsKeyboardFocus (true);

    status.setFont (juce::FontOptions (12.0f));
    status.setColour (juce::Label::textColourId, notes.isEmpty() ? juce::Colours::grey : juce::Colours::orange);
    status.setText (notes.isEmpty() ? juce::String ("Pick a key from the list to change it, or choose an action and set a key for it.")
                                    : notes.joinIntoString ("  "),
                    juce::dontSendNotification);
    status.setTooltip (notes.joinIntoString ("\n"));
    addAndMakeVisible (status);

    refreshControls();
    setSize (620, 580);
}

KeyBinding KeyboardSetupComponent::chosenBinding() const
{
    KeyBinding binding;
    binding.action = (Action) actionBox.getSelectedId();

    if (actionTakesDeck (binding.action))
    {
        const auto id = deckBox.getSelectedId();
        binding.deck = id == leftId  ? KeyBinding::leftDeck
                     : id == rightId ? KeyBinding::rightDeck
                                     : id - firstDeckId;
    }

    if (actionTakesSlot (binding.action))
        binding.slot = slotBox.getSelectedId() - 1;

    if (isContinuous (binding.action))
        binding.value = (float) valueSlider.getValue();

    return binding;
}

void KeyboardSetupComponent::showBinding (const KeyBinding& binding)
{
    actionBox.setSelectedId ((int) binding.action, juce::dontSendNotification);
    deckBox.setSelectedId (binding.deck == KeyBinding::leftDeck  ? leftId
                         : binding.deck == KeyBinding::rightDeck ? rightId
                                                                 : firstDeckId + binding.deck,
                           juce::dontSendNotification);
    slotBox.setSelectedId (binding.slot + 1, juce::dontSendNotification);

    // The range first: it depends on the action, and the value is cut to it.
    refreshControls();
    valueSlider.setValue (binding.value, juce::dontSendNotification);
}

void KeyboardSetupComponent::setCapturing (bool shouldCapture)
{
    capturing = shouldCapture && actionBox.getSelectedId() > 0;

    if (capturing)
    {
        grabKeyboardFocus();
        status.setColour (juce::Label::textColourId, accentColour);
        status.setText ("Press the key for " + chosenBinding().describe() + ", or Escape to leave it...",
                        juce::dontSendNotification);
    }
    else
    {
        status.setText ({}, juce::dontSendNotification);
    }

    refreshControls();
}

void KeyboardSetupComponent::refreshControls()
{
    const auto action = (Action) actionBox.getSelectedId();
    const auto chosen = action != Action::none;

    const auto stepped = KeyMap::isStepped (action);
    const juce::Range<double> range { stepped ? -16.0 : 0.0, stepped ? 16.0 : 1.0 };

    if (valueSlider.getRange() != range)
    {
        valueSlider.setRange (range, stepped ? 1.0 : 0.01);
        valueSlider.setValue (1.0, juce::dontSendNotification);
    }

    actionBox.setEnabled (! capturing);
    deckBox.setEnabled (! capturing && chosen && actionTakesDeck (action));
    slotBox.setEnabled (! capturing && chosen && actionTakesSlot (action));
    valueSlider.setEnabled (! capturing && chosen && isContinuous (action));
    captureButton.setEnabled (chosen);
    captureButton.setButtonText (capturing ? "Cancel" : "Set key");
    removeButton.setEnabled (! capturing && list.getNumSelectedRows() > 0);
    defaultsButton.setEnabled (! capturing);
}

void KeyboardSetupComponent::save (const juce::String& whatHappened)
{
    list.updateContent();
    list.repaint();

    const auto result = saveKeyMap != nullptr ? saveKeyMap() : juce::Result::ok();

    status.setColour (juce::Label::textColourId, result.failed() ? juce::Colours::orange : accentColour);
    status.setText (result.failed() ? result.getErrorMessage() : whatHappened, juce::dontSendNotification);
    refreshControls();
}

bool KeyboardSetupComponent::keyPressed (const juce::KeyPress& key)
{
    if (! capturing)
        return false;

    if (key.isKeyCode (juce::KeyPress::escapeKey))
    {
        setCapturing (false);
        return true;
    }

    const auto name = key.getTextDescription();

    if (name.isEmpty())
        return true;

    if (KeyMap::isReserved (name))
    {
        status.setText (name + " is for full screen. Press another key, or Escape to leave it...",
                        juce::dontSendNotification);
        return true;
    }

    auto binding = chosenBinding();
    binding.key = name;

    const auto replaced = keyMap.set (binding);

    setCapturing (false);
    save (KeyMap::displayName (name) + " is now " + binding.describe()
            + (replaced.isNotEmpty() && replaced != binding.describe() ? ", instead of " + replaced : juce::String()));

    const auto& bindings = keyMap.getBindings();

    for (size_t i = 0; i < bindings.size(); ++i)
        if (bindings[i].key.equalsIgnoreCase (name))
            list.selectRow ((int) i);

    return true;
}

void KeyboardSetupComponent::focusLost (FocusChangeType)
{
    // Waiting for a key that will go somewhere else would look like a hang.
    if (capturing)
        setCapturing (false);
}

int KeyboardSetupComponent::getNumRows()
{
    return (int) keyMap.getBindings().size();
}

void KeyboardSetupComponent::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    const auto& bindings = keyMap.getBindings();

    if (! juce::isPositiveAndBelow (row, (int) bindings.size()))
        return;

    if (selected)
        g.fillAll (juce::Colour (0xff2c2c34));

    const auto& binding = bindings[(size_t) row];
    constexpr int keyWidth = 180;

    g.setFont (juce::FontOptions (13.0f));
    g.setColour (juce::Colours::lightgrey);
    g.drawText (KeyMap::displayName (binding.key), 8, 0, keyWidth - 8, height, juce::Justification::centredLeft);

    g.setColour (accentColour);
    g.drawText (binding.describe(), keyWidth, 0, width - keyWidth - 6, height, juce::Justification::centredLeft);
}

void KeyboardSetupComponent::selectedRowsChanged (int row)
{
    const auto& bindings = keyMap.getBindings();

    if (! capturing && juce::isPositiveAndBelow (row, (int) bindings.size()))
        showBinding (bindings[(size_t) row]);
    else
        refreshControls();
}

void KeyboardSetupComponent::deleteKeyPressed (int)
{
    removeSelected();
}

void KeyboardSetupComponent::removeSelected()
{
    const auto row = list.getSelectedRow();
    const auto& bindings = keyMap.getBindings();

    if (! juce::isPositiveAndBelow (row, (int) bindings.size()))
        return;

    // Copied: removing it takes the string it is named by away with it.
    const auto key = bindings[(size_t) row].key;

    keyMap.remove (key);
    list.deselectAllRows();
    save (KeyMap::displayName (key) + " does nothing now");
}

void KeyboardSetupComponent::paint (juce::Graphics& g)
{
    g.fillAll (panelColour);
}

void KeyboardSetupComponent::resized()
{
    auto area = getLocalBounds().reduced (10);

    status.setBounds (area.removeFromBottom (22));
    area.removeFromBottom (6);

    auto row = area.removeFromBottom (26);
    captureButton.setBounds (row.removeFromLeft (110));
    row.removeFromLeft (6);
    removeButton.setBounds (row.removeFromLeft (90));
    defaultsButton.setBounds (row.removeFromRight (90));
    area.removeFromBottom (6);

    row = area.removeFromBottom (26);
    valueSlider.setBounds (row.removeFromRight (90));
    row.removeFromRight (6);
    slotBox.setBounds (row.removeFromRight (56));
    row.removeFromRight (4);
    deckBox.setBounds (row.removeFromRight (80));
    row.removeFromRight (6);
    actionBox.setBounds (row);
    area.removeFromBottom (8);

    list.setBounds (area);
}

} // namespace opendj
