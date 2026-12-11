/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/LightsComponent.h"

#include "light/SerialPort.h"

namespace opendj
{

namespace
{
    const juce::Colour backgroundColour { 0xff1c1c22 };
    const juce::Colour fieldColour { 0xff111114 };
    const juce::Colour textColour { 0xffd8d8d8 };
    const juce::Colour litColour { 0xff27ae60 };

    constexpr int rowHeight = 26;
    constexpr int gap = 8;

    void styleLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setColour (juce::Label::textColourId, textColour);
        label.setFont (juce::FontOptions (14.0f));
    }

    void styleNote (juce::Label& label, const juce::String& text)
    {
        styleLabel (label, text);
        label.setColour (juce::Label::textColourId, juce::Colours::grey);
        label.setFont (juce::FontOptions (12.5f));
        label.setJustificationType (juce::Justification::topLeft);
        label.setMinimumHorizontalScale (1.0f);
    }

    /** Calls back when somebody has finished with it, and not before: half an
        address is an address too. */
    void whenDone (juce::TextEditor& editor, std::function<void()> callback)
    {
        editor.onReturnKey = callback;
        editor.onFocusLost = std::move (callback);
    }

    template <typename Change>
    void change (LightController& lights, Change&& what)
    {
        auto settings = lights.getSettings();
        what (settings);
        lights.apply (settings);
    }
}

//==============================================================================

class LightsComponent::DmxTab final : public juce::Component,
                                      private juce::ListBoxModel,
                                      private juce::Timer
{
public:
    explicit DmxTab (LightController& lightsToUse) : lights (lightsToUse)
    {
        const auto settings = lights.getSettings();

        on.setButtonText ("Drive lights from OpenDJ");
        on.setToggleState (settings.dmx, juce::dontSendNotification);
        on.onClick = [this] { change (lights, [this] (auto& s) { s.dmx = on.getToggleState(); }); };
        addAndMakeVisible (on);

        styleNote (status, {});
        status.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (status);

        styleLabel (connectionLabel, "Through");
        addAndMakeVisible (connectionLabel);
        connection.addItemList ({ "Art-Net", "sACN", "USB Pro" }, 1);
        connection.setSelectedId ((int) settings.connection + 1, juce::dontSendNotification);
        connection.onChange = [this]
        {
            change (lights, [this] (auto& s) { s.connection = (DmxConnection) connection.getSelectedItemIndex(); });
            connectionChanged();
        };
        addAndMakeVisible (connection);

        styleLabel (addressLabel, "Address");
        addAndMakeVisible (addressLabel);
        address.setText (settings.address, juce::dontSendNotification);
        whenDone (address, [this] { storeAddress(); });
        addAndMakeVisible (address);

        find.setTooltip ("Look for Art-Net nodes on this network");
        find.onClick = [this] { findNodes(); };
        addAndMakeVisible (find);

        port.setTextWhenNothingSelected ("Choose a port");
        port.setTextWhenNoChoicesAvailable ("No USB interface found");
        fillPorts();
        port.onChange = [this] { change (lights, [this] (auto& s) { s.serialPort = port.getText(); }); };
        addChildComponent (port);

        styleLabel (universeLabel, "Universe");
        addAndMakeVisible (universeLabel);
        universe.setInputRestrictions (5, "0123456789");
        universe.setText (juce::String (settings.universe), juce::dontSendNotification);
        whenDone (universe, [this] { storeAddress(); });
        addAndMakeVisible (universe);

        styleLabel (programLabel, "Show");
        addAndMakeVisible (programLabel);
        program.addItemList ({ "Colour wash", "Pulse on the beat", "Chase", "Follow the sound" }, 1);
        program.onChange = [this] { lights.setProgram ((LightProgram) program.getSelectedItemIndex()); };
        addAndMakeVisible (program);

        styleLabel (brightnessLabel, "Brightness");
        addAndMakeVisible (brightnessLabel);
        brightness.setRange (0.0, 100.0, 1.0);
        brightness.setTextValueSuffix ("%");
        brightness.onValueChange = [this] { lights.setBrightness ((float) brightness.getValue() / 100.0f); };
        addAndMakeVisible (brightness);

        blackout.onClick = [this] { lights.setBlackout (! lights.isBlackout()); refresh(); };
        addAndMakeVisible (blackout);

        styleLabel (leadLabel, "Early by");
        addAndMakeVisible (leadLabel);
        lead.setRange (-300.0, 300.0, 5.0);
        lead.setTextValueSuffix (" ms");
        lead.setValue (settings.leadMs, juce::dontSendNotification);
        lead.setDoubleClickReturnValue (true, 0.0);
        lead.setTooltip ("For lights that are slow: how much sooner than the music they are told. Double-click for none.");
        lead.onValueChange = [this] { change (lights, [this] (auto& s) { s.leadMs = lead.getValue(); }); };
        addAndMakeVisible (lead);

        for (auto* slider : { &brightness, &lead })
            slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);

        list.setRowHeight (24);
        list.setColour (juce::ListBox::backgroundColourId, fieldColour);
        addAndMakeVisible (list);

        for (auto* label : { &nameLabel, &startLabel, &channelsLabel })
            addAndMakeVisible (*label);

        styleLabel (nameLabel, "Name");
        styleLabel (startLabel, "Starts at");
        styleLabel (channelsLabel, "Channels");

        start.setInputRestrictions (3, "0123456789");
        channels.setEditableText (true);
        channels.addItemList ({ "RGB", "RGBW", "DRGB", "DRGBW", "D" }, 1);

        whenDone (name, [this] { storeEdited(); });
        whenDone (start, [this] { storeEdited(); });
        channels.onChange = [this] { storeEdited(); };

        addAndMakeVisible (name);
        addAndMakeVisible (start);
        addAndMakeVisible (channels);

        add.onClick = [this] { addLight(); };
        remove.onClick = [this] { removeLight(); };
        addAndMakeVisible (add);
        addAndMakeVisible (remove);

        styleNote (note, "Channels, in the light's own order: D dimmer, R G B W A (amber) colours, "
                         "F held full, - left at nothing.");
        addAndMakeVisible (note);

        connectionChanged();
        list.selectRow (settings.fixtures.empty() ? -1 : 0);
        showSelected();
        refresh();
        startTimerHz (25);
    }

    ~DmxTab() override
    {
        stopTimer();
        finding->store (false);

        // What was being typed when the window was closed.
        storeEdited();
        storeAddress();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (backgroundColour);
        g.setColour (fieldColour);
        g.fillRoundedRectangle (preview.toFloat(), 4.0f);

        const auto settings = lights.getSettings();

        if (settings.fixtures.empty())
        {
            g.setColour (juce::Colours::grey);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText ("Add your lights below, one at a time.", preview, juce::Justification::centred);
            return;
        }

        const auto width = juce::jmin (72.0f, (float) preview.getWidth() / (float) settings.fixtures.size());
        auto area = preview.toFloat().withSizeKeepingCentre (width * (float) settings.fixtures.size(), (float) preview.getHeight());

        for (size_t i = 0; i < settings.fixtures.size(); ++i)
        {
            auto cell = area.removeFromLeft (width);
            const auto colour = i < shown.size() ? shown[i] : LightColour();

            auto text = cell.removeFromBottom (18.0f);
            const auto size = juce::jmin (cell.getWidth() - 6.0f, cell.getHeight() - 8.0f);
            const auto bulb = cell.withSizeKeepingCentre (size, size);

            g.setColour (juce::Colour::fromFloatRGBA (colour.r, colour.g, colour.b, 1.0f));
            g.fillEllipse (bulb);
            g.setColour (juce::Colour (0xff3a3a44));
            g.drawEllipse (bulb, 1.0f);

            if (width >= 40.0f)
            {
                g.setColour (textColour);
                g.setFont (juce::FontOptions (11.0f));
                g.drawText (settings.fixtures[i].name, text.reduced (2.0f, 0.0f), juce::Justification::centredTop);
            }
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);

        const auto nextRow = [&area]
        {
            auto row = area.removeFromTop (rowHeight);
            area.removeFromTop (gap);
            return row;
        };

        auto row = nextRow();
        on.setBounds (row.removeFromLeft (210));
        status.setBounds (row);

        row = nextRow();
        connectionLabel.setBounds (row.removeFromLeft (76));
        connection.setBounds (row.removeFromLeft (110));
        row.removeFromLeft (gap);
        universe.setBounds (row.removeFromRight (64));
        universeLabel.setBounds (row.removeFromRight (70));
        row.removeFromRight (gap);
        addressLabel.setBounds (row.removeFromLeft (64));
        port.setBounds (row);
        find.setBounds (row.removeFromRight (56));
        row.removeFromRight (4);
        address.setBounds (row);

        row = nextRow();
        programLabel.setBounds (row.removeFromLeft (76));
        program.setBounds (row.removeFromLeft (180));
        row.removeFromLeft (gap);
        blackout.setBounds (row.removeFromRight (90));
        row.removeFromRight (gap);
        brightnessLabel.setBounds (row.removeFromLeft (82));
        brightness.setBounds (row);

        row = nextRow();
        leadLabel.setBounds (row.removeFromLeft (76));
        lead.setBounds (row.removeFromLeft (300));

        preview = area.removeFromTop (76);
        area.removeFromTop (gap);

        note.setBounds (area.removeFromBottom (20));
        area.removeFromBottom (4);

        row = area.removeFromBottom (rowHeight);
        remove.setBounds (row.removeFromRight (74));
        row.removeFromRight (4);
        add.setBounds (row.removeFromRight (60));
        row.removeFromRight (gap);
        nameLabel.setBounds (row.removeFromLeft (48));
        name.setBounds (row.removeFromLeft (110));
        row.removeFromLeft (gap);
        startLabel.setBounds (row.removeFromLeft (66));
        start.setBounds (row.removeFromLeft (44));
        row.removeFromLeft (gap);
        channelsLabel.setBounds (row.removeFromLeft (68));
        channels.setBounds (row);

        area.removeFromBottom (gap);
        list.setBounds (area);
    }

private:
    //==========================================================================

    int getNumRows() override { return (int) lights.getSettings().fixtures.size(); }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool selected) override
    {
        const auto settings = lights.getSettings();

        if (! juce::isPositiveAndBelow (rowNumber, (int) settings.fixtures.size()))
            return;

        const auto& fixture = settings.fixtures[(size_t) rowNumber];
        const auto last = fixture.address + juce::jmax (1, fixture.channels.length()) - 1;

        if (selected)
            g.fillAll (juce::Colour (0xff2c3a44));

        // Two lights on the same channels do as each other, which is worth
        // pointing out, since it is mostly not what was meant.
        auto wrong = last > 512;

        for (size_t i = 0; i < settings.fixtures.size(); ++i)
        {
            const auto& other = settings.fixtures[i];

            if ((int) i != rowNumber && other.address <= last
                && fixture.address < other.address + juce::jmax (1, other.channels.length()))
                wrong = true;
        }

        g.setFont (juce::FontOptions (13.5f));
        g.setColour (textColour);
        g.drawText (fixture.name, 8, 0, width / 2 - 8, height, juce::Justification::centredLeft);
        g.setColour (juce::Colours::grey);
        g.drawText (fixture.channels, width / 2, 0, width / 4, height, juce::Justification::centredLeft);
        g.setColour (wrong ? juce::Colour (0xffe67e22) : juce::Colours::grey);
        g.drawText ((last == fixture.address ? "channel " + juce::String (last)
                                             : "channels " + juce::String (fixture.address) + " to " + juce::String (last))
                        + (last > 512 ? ", past the end" : wrong ? ", shared" : ""),
                    width * 11 / 16, 0, width * 5 / 16 - 8, height, juce::Justification::centredRight);
    }

    void selectedRowsChanged (int) override
    {
        // What was typed for the last one, which the click did not wait for.
        storeEdited();
        showSelected();
    }

    void deleteKeyPressed (int) override { removeLight(); }

    void showSelected()
    {
        const auto settings = lights.getSettings();
        const auto row = list.getSelectedRow();
        const auto chosen = juce::isPositiveAndBelow (row, (int) settings.fixtures.size());
        editedRow = chosen ? row : -1;
        const auto fixture = chosen ? settings.fixtures[(size_t) row] : LightFixture { {}, 1, {} };

        name.setText (fixture.name, juce::dontSendNotification);
        start.setText (chosen ? juce::String (fixture.address) : juce::String(), juce::dontSendNotification);
        channels.setText (fixture.channels, juce::dontSendNotification);

        for (auto* component : { static_cast<juce::Component*> (&name), static_cast<juce::Component*> (&start),
                                 static_cast<juce::Component*> (&channels), static_cast<juce::Component*> (&remove) })
            component->setEnabled (chosen);
    }

    void storeAddress()
    {
        change (lights, [this] (auto& settings)
        {
            settings.address = address.getText().trim();
            settings.universe = juce::jlimit (0, 63999, universe.getText().getIntValue());
        });
    }

    void storeEdited()
    {
        change (lights, [this, row = editedRow] (auto& settings)
        {
            if (! juce::isPositiveAndBelow (row, (int) settings.fixtures.size()))
                return;

            auto& fixture = settings.fixtures[(size_t) row];
            fixture.name = name.getText().trim();
            fixture.address = juce::jlimit (1, 512, start.getText().getIntValue());

            if (const auto typed = channels.getText().removeCharacters (" ,").toUpperCase().substring (0, 64); typed.isNotEmpty())
                fixture.channels = typed;
        });

        list.updateContent();
        list.repaint();

        if (editedRow == list.getSelectedRow())
            showSelected();
    }

    void addLight()
    {
        auto row = 0;

        change (lights, [&row] (auto& settings)
        {
            // Another like the last, on the channels after it.
            LightFixture fixture;

            if (! settings.fixtures.empty())
            {
                const auto& last = settings.fixtures.back();
                fixture.channels = last.channels;
                fixture.address = juce::jmin (512, last.address + juce::jmax (1, last.channels.length()));
            }

            row = (int) settings.fixtures.size();
            fixture.name = "Light " + juce::String (row + 1);
            settings.fixtures.push_back (std::move (fixture));
        });

        list.updateContent();
        list.selectRow (row);
        showSelected();
    }

    void removeLight()
    {
        const auto row = list.getSelectedRow();
        editedRow = -1;

        change (lights, [row] (auto& settings)
        {
            if (juce::isPositiveAndBelow (row, (int) settings.fixtures.size()))
                settings.fixtures.erase (settings.fixtures.begin() + row);
        });

        list.updateContent();
        list.selectRow (juce::jmin (row, getNumRows() - 1));
        showSelected();
        list.repaint();
    }

    //==========================================================================

    void fillPorts()
    {
        const auto chosen = lights.getSettings().serialPort;
        port.clear (juce::dontSendNotification);
        port.addItemList (SerialPort::findPorts(), 1);

        if (chosen.isNotEmpty())
            port.setText (chosen, juce::dontSendNotification);
    }

    void connectionChanged()
    {
        const auto kind = (DmxConnection) connection.getSelectedItemIndex();
        const auto usb = kind == DmxConnection::usbPro;

        if (usb)
            fillPorts();

        port.setVisible (usb);
        address.setVisible (! usb);
        find.setVisible (! usb);
        find.setEnabled (kind == DmxConnection::artNet && ! finding->load());
        universe.setEnabled (! usb);
        addressLabel.setText (usb ? "Port" : "Address", juce::dontSendNotification);
        address.setTextToShowWhenEmpty (kind == DmxConnection::sAcn ? "everyone (multicast)" : "such as 2.0.0.10",
                                        juce::Colours::grey);
        address.repaint();
    }

    void findNodes()
    {
        find.setEnabled (false);
        find.setButtonText ("...");
        finding->store (true);

        const auto looking = finding;
        const juce::Component::SafePointer<DmxTab> self (this);

        juce::Thread::launch ([looking, self]
        {
            juce::String error;
            const auto nodes = findArtNetNodes (error, [looking] { return ! looking->load(); });

            juce::MessageManager::callAsync ([self, nodes, error]
            {
                if (self != nullptr)
                    self->foundNodes (nodes, error);
            });
        });
    }

    void foundNodes (const std::vector<ArtNetNode>& nodes, const juce::String& error)
    {
        finding->store (false);
        find.setButtonText ("Find");
        connectionChanged();

        juce::PopupMenu menu;

        for (int i = 0; i < (int) nodes.size(); ++i)
            menu.addItem (i + 1, nodes[(size_t) i].name + "  (" + nodes[(size_t) i].address + ")");

        if (nodes.empty())
            menu.addItem (-1, error.isNotEmpty() ? error : juce::String ("No Art-Net node answered."), false);

        const juce::Component::SafePointer<DmxTab> self (this);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (find), [self, nodes] (int chosen)
        {
            if (self == nullptr || chosen <= 0)
                return;

            self->address.setText (nodes[(size_t) chosen - 1].address, juce::dontSendNotification);
            change (self->lights, [&] (auto& s) { s.address = nodes[(size_t) chosen - 1].address; });
        });
    }

    void timerCallback() override { refresh(); }

    void refresh()
    {
        // A controller may have changed these as well.
        const auto settings = lights.getSettings();
        status.setText (lights.getDmxStatus(), juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, lights.isDmxConnected() ? litColour : juce::Colours::grey);

        if (! program.isPopupActive())
            program.setSelectedItemIndex ((int) settings.program, juce::dontSendNotification);

        if (! brightness.isMouseButtonDown() && ! brightness.hasKeyboardFocus (true))
            brightness.setValue (settings.brightness * 100.0, juce::dontSendNotification);

        blackout.setColour (juce::TextButton::buttonColourId,
                            lights.isBlackout() ? juce::Colour (0xffc0392b) : juce::Colour (0xff2c2c34));

        shown = lights.getShown();
        repaint (preview);
    }

    LightController& lights;

    juce::ToggleButton on;
    juce::Label status, connectionLabel, addressLabel, universeLabel, programLabel, brightnessLabel, leadLabel;
    juce::Label nameLabel, startLabel, channelsLabel, note;
    juce::ComboBox connection, port, program, channels;
    juce::TextEditor address, universe, name, start;
    juce::Slider brightness, lead;
    juce::TextButton find { "Find" }, blackout { "Blackout" }, add { "Add" }, remove { "Remove" };
    juce::ListBox list { "Lights", this };
    juce::Rectangle<int> preview;
    std::vector<LightColour> shown;
    int editedRow = -1;     // the one whose name and channels are there to edit

    /** Whether it is still worth looking, which outlives the window. */
    std::shared_ptr<std::atomic<bool>> finding { std::make_shared<std::atomic<bool>> (false) };
};

//==============================================================================

class LightsComponent::SoftwareTab final : public juce::Component,
                                           private juce::Timer
{
public:
    explicit SoftwareTab (LightController& lightsToUse) : lights (lightsToUse)
    {
        const auto settings = lights.getSettings();

        on.setButtonText ("Connect to lighting software (OS2L)");
        on.setToggleState (settings.os2l, juce::dontSendNotification);
        on.onClick = [this] { change (lights, [this] (auto& s) { s.os2l = on.getToggleState(); }); };
        addAndMakeVisible (on);

        styleNote (status, {});
        status.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (status);

        styleLabel (addressLabel, "Address");
        addAndMakeVisible (addressLabel);
        address.setText (settings.os2lAddress, juce::dontSendNotification);
        address.setTextToShowWhenEmpty ("found by itself", juce::Colours::grey);
        whenDone (address, [this] { storeAddress(); });
        addAndMakeVisible (address);

        styleNote (note, "Lighting software that has OS2L, such as QLC+, follows the beat of the deck the room hears. The buttons below press the buttons there that have the same names. Keys and controller "
                         "buttons can press them too: choose lights.button under Controller.");
        addAndMakeVisible (note);

        for (int i = 0; i < LightSettings::numButtons; ++i)
        {
            auto& row = rows[(size_t) i];

            row.name.setText (settings.buttons[(size_t) i], juce::dontSendNotification);
            row.name.setTextToShowWhenEmpty ("name of a button there", juce::Colours::grey);
            row.name.onTextChange = [this, i]
            {
                change (lights, [this, i] (auto& s) { s.buttons[(size_t) i] = rows[(size_t) i].name.getText().trim(); });
            };
            addAndMakeVisible (row.name);

            row.press.setButtonText (juce::String (i + 1));
            row.press.onStateChange = [this, i]
            {
                auto& pressed = rows[(size_t) i];

                if (const auto down = pressed.press.isDown(); down != pressed.down)
                {
                    pressed.down = down;
                    lights.pressButton (i, down);
                }
            };
            addAndMakeVisible (row.press);
        }

        refresh();
        startTimerHz (10);
    }

    ~SoftwareTab() override { storeAddress(); }

    void paint (juce::Graphics& g) override { g.fillAll (backgroundColour); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);

        auto row = area.removeFromTop (rowHeight);
        on.setBounds (row.removeFromLeft (290));
        status.setBounds (row);
        area.removeFromTop (gap);

        row = area.removeFromTop (rowHeight);
        addressLabel.setBounds (row.removeFromLeft (76));
        address.setBounds (row.removeFromLeft (260));
        area.removeFromTop (gap);

        note.setBounds (area.removeFromTop (58));
        area.removeFromTop (gap);

        for (int i = 0; i < LightSettings::numButtons; i += 2)
        {
            row = area.removeFromTop (34);
            area.removeFromTop (gap);

            for (int side = 0; side < 2; ++side)
            {
                auto cell = side == 0 ? row.removeFromLeft (row.getWidth() / 2 - gap) : row.withTrimmedLeft (2 * gap);
                auto& button = rows[(size_t) (i + side)];
                button.press.setBounds (cell.removeFromLeft (52));
                cell.removeFromLeft (gap);
                button.name.setBounds (cell.reduced (0, 4));
            }
        }
    }

private:
    void storeAddress() { change (lights, [this] (auto& s) { s.os2lAddress = address.getText().trim(); }); }

    void timerCallback() override { refresh(); }

    void refresh()
    {
        status.setText (lights.getOs2lStatus(), juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, lights.isOs2lConnected() ? litColour : juce::Colours::grey);

        for (int i = 0; i < LightSettings::numButtons; ++i)
            rows[(size_t) i].press.setColour (juce::TextButton::buttonColourId,
                                              lights.isButtonLit (i) ? litColour : juce::Colour (0xff2c2c34));
    }

    struct Row
    {
        juce::TextButton press;
        juce::TextEditor name;
        bool down = false;
    };

    LightController& lights;
    juce::ToggleButton on;
    juce::Label status, addressLabel, note;
    juce::TextEditor address;
    std::array<Row, LightSettings::numButtons> rows;
};

//==============================================================================

void LightsComponent::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);
}

LightsComponent::LightsComponent (LightController& lights)
    : juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop)
{
    setTabBarDepth (28);
    setOutline (0);
    addTab ("DMX", backgroundColour, new DmxTab (lights), true);
    addTab ("Lighting software", backgroundColour, new SoftwareTab (lights), true);
    setSize (660, 560);
}

juce::DialogWindow* LightsComponent::show (LightController& lights)
{
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (new LightsComponent (lights));
    options.dialogTitle = "Lights";
    options.dialogBackgroundColour = backgroundColour;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = true;
    return options.launchAsync();
}

} // namespace opendj
