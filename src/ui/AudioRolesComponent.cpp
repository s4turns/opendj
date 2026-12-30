/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/AudioRolesComponent.h"

#include <algorithm>
#include <cmath>

namespace opendj
{

namespace
{
    const juce::Colour background (0xff1c1c22);
    const juce::Colour textColour (0xffe8e8ec);
    const juce::Colour quietColour (0xff9a9aa6);
    const juce::Colour warningColour (0xffe0a040);

    juce::String pairName (int first, int count)
    {
        return first + 1 < count ? juce::String (first + 1) + "-" + juce::String (first + 2)
                                 : juce::String (first + 1);
    }
}

AudioRolesComponent::AudioRolesComponent (AudioEngine& engineToUse)
    : engine (engineToUse)
{
    explanation.setText ("Each of these can share the master device chosen on the Device page, "
                         "or have a device of its own. Changes are heard at once.",
                         juce::dontSendNotification);
    explanation.setColour (juce::Label::textColourId, quietColour);
    explanation.setFont (juce::FontOptions (12.0f));
    explanation.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (explanation);

    const char* names[] = { "Headphones", "Booth", "Mic", "Aux" };

    for (int r = 0; r < numRoles; ++r)
    {
        auto row = std::make_unique<Row>();
        row->role = (Role) r;

        row->name.setText (names[r], juce::dontSendNotification);
        row->name.setColour (juce::Label::textColourId, textColour);
        addAndMakeVisible (row->name);

        row->status.setColour (juce::Label::textColourId, quietColour);
        row->status.setFont (juce::FontOptions (12.0f));
        addAndMakeVisible (row->status);

        auto* raw = row.get();
        row->place.setTooltip (isInput ((Role) r) ? "Where it is heard from" : "Where it plays");
        row->place.onChange = [this, raw] { placeChosen (*raw); };
        addAndMakeVisible (row->place);

        row->channels.setTooltip (isInput ((Role) r) ? "Which inputs" : "Which outputs");
        row->channels.setTextWhenNothingSelected ("-");
        row->channels.setTextWhenNoChoicesAvailable ("-");
        row->channels.onChange = [this, raw] { channelChosen (*raw); };
        addAndMakeVisible (row->channels);

        rows[(size_t) r] = std::move (row);
    }

    auto setUpSlider = [this] (juce::Slider& slider, juce::Label& label, const juce::String& text,
                               double maximum, const juce::String& suffix)
    {
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 20);
        slider.setRange (0.0, maximum, 1.0);
        slider.setTextValueSuffix (suffix);
        addAndMakeVisible (slider);

        label.setText (text, juce::dontSendNotification);
        label.setColour (juce::Label::textColourId, quietColour);
        label.setFont (juce::FontOptions (12.0f));
        addAndMakeVisible (label);
    };

    auto& boothRow = *rows[booth];
    boothRow.hasLevel = boothRow.hasDelay = true;
    setUpSlider (boothRow.level, boothRow.levelLabel, "Level", 100.0, " %");
    setUpSlider (boothRow.delay, boothRow.delayLabel, "Delay", AudioEngine::maxOutputDelay * 1000.0, " ms");
    boothRow.level.setValue (engine.getBoothLevel() * 100.0, juce::dontSendNotification);
    boothRow.delay.setValue (engine.getBoothDelay() * 1000.0, juce::dontSendNotification);
    boothRow.level.onValueChange = [this] { engine.setBoothLevel ((float) (rows[booth]->level.getValue() / 100.0)); };
    boothRow.delay.onValueChange = [this] { engine.setBoothDelay (rows[booth]->delay.getValue() / 1000.0); };
    boothRow.delay.setTooltip ("Later, to line the booth up with the main speakers' sound arriving from across the room");

    auto& headphonesRow = *rows[headphones];
    headphonesRow.hasDelay = true;
    setUpSlider (headphonesRow.delay, headphonesRow.delayLabel, "Delay", AudioEngine::maxOutputDelay * 1000.0, " ms");
    headphonesRow.delay.setValue (engine.getHeadphonesDelay() * 1000.0, juce::dontSendNotification);
    headphonesRow.delay.onValueChange = [this] { engine.setHeadphonesDelay (rows[headphones]->delay.getValue() / 1000.0); };
    headphonesRow.delay.setTooltip ("Later, for headphones on a device that plays ahead of the master");

    lastSignature = deviceListSignature();

    for (auto& row : rows)
    {
        fillPlaceBox (*row);
        fillChannelBox (*row);
        updateStatus (*row);
    }

    startTimer (250);
}

AudioRolesComponent::~AudioRolesComponent()
{
    stopTimer();
}

juce::String AudioRolesComponent::getStatusText (int role) const
{
    return juce::isPositiveAndBelow (role, (int) numRoles) ? rows[(size_t) role]->status.getText() : juce::String();
}

//==============================================================================

DeviceEndpoint& AudioRolesComponent::endpointFor (Role role)
{
    switch (role)
    {
        case headphones: return engine.getHeadphonesEndpoint();
        case booth:      return engine.getBoothEndpoint();
        case mic:        return engine.getMicEndpoint();
        case aux:
        case numRoles:   break;
    }

    return engine.getAuxEndpoint();
}

DevicePlace AudioRolesComponent::placeOf (Role role) const
{
    switch (role)
    {
        case headphones: return engine.getHeadphonesPlace();
        case booth:      return engine.getBoothPlace();
        case mic:        return engine.getMicPlace();
        case aux:
        case numRoles:   break;
    }

    return engine.getAuxPlace();
}

std::vector<AudioRolesComponent::DeviceEntry> AudioRolesComponent::listDevices (bool inputs) const
{
    std::vector<DeviceEntry> devices;
    auto& manager = engine.getDeviceManager();
    const auto* master = manager.getCurrentAudioDevice();

    for (auto* type : manager.getAvailableDeviceTypes())
    {
        for (const auto& name : type->getDeviceNames (inputs))
        {
            // The master device is the first choice in every box already.
            if (master != nullptr && master->getTypeName() == type->getTypeName() && master->getName() == name)
                continue;

            devices.push_back ({ type->getTypeName(), name, true, {}, false });
        }
    }

    return devices;
}

std::vector<AudioRolesComponent::DeviceEntry> AudioRolesComponent::listApps() const
{
    std::vector<DeviceEntry> apps;

    if (! appcapture::isSupported())
        return apps;

    apps.push_back ({ appcapture::getTypeName(), appcapture::getEverythingId(), true,
                      appcapture::displayNameOf (appcapture::getEverythingId()), false });

    for (const auto& app : appcapture::listApps())
        apps.push_back ({ appcapture::getTypeName(), app.id, true, app.name, app.playing });

    return apps;
}

juce::String AudioRolesComponent::nameOf (const DeviceEndpoint::Choice& choice) const
{
    for (const auto& row : rows)
        for (const auto& entry : row->devices)
            if (entry.matches (choice) && entry.label.isNotEmpty())
                return entry.label;

    return choice.typeName == appcapture::getTypeName() ? appcapture::displayNameOf (choice.deviceName)
                                                         : choice.deviceName;
}

juce::String AudioRolesComponent::deviceListSignature() const
{
    juce::String signature;
    auto& manager = engine.getDeviceManager();

    if (const auto* master = manager.getCurrentAudioDevice())
        signature << master->getTypeName() << "/" << master->getName() << "|";

    for (auto* type : manager.getAvailableDeviceTypes())
        signature << type->getTypeName() << ":" << type->getDeviceNames (false).joinIntoString (",")
                  << ";" << type->getDeviceNames (true).joinIntoString (",") << "|";

    // Apps by who they are, not whether they are playing, so that the list
    // is not rebuilt under the mouse every time a tab starts or stops.
    for (const auto& app : appcapture::listApps())
        signature << app.id << ",";

    return signature;
}

//==============================================================================

void AudioRolesComponent::fillPlaceBox (Row& row)
{
    row.place.clear (juce::dontSendNotification);
    row.place.addItem ("Master device", masterDeviceId);
    row.place.addItem ("None", noneId);

    row.devices = listDevices (isInput (row.role));

    const auto& endpoint = endpointFor (row.role);
    const auto chosen = endpoint.getChoice();
    const auto withApps = row.role == aux;
    const auto chosenIsApp = chosen.typeName == appcapture::getTypeName();

    // A device chosen before and not here now is still the choice, and is
    // shown as one, waiting.
    if (! chosen.isEmpty() && ! chosenIsApp
        && std::none_of (row.devices.begin(), row.devices.end(), [&] (const DeviceEntry& d) { return d.matches (chosen); }))
        row.devices.push_back ({ chosen.typeName, chosen.deviceName, false, {}, false });

    const auto numDevices = row.devices.size();

    if (withApps)
    {
        for (auto& app : listApps())
            row.devices.push_back (app);

        // An app chosen before and not running now is still the choice.
        if (chosenIsApp
            && std::none_of (row.devices.begin(), row.devices.end(), [&] (const DeviceEntry& d) { return d.matches (chosen); }))
            row.devices.push_back ({ chosen.typeName, chosen.deviceName, false, appcapture::displayNameOf (chosen.deviceName), false });
    }

    if (numDevices > 0)
        row.place.addSeparator();

    for (size_t i = 0; i < row.devices.size(); ++i)
    {
        const auto& device = row.devices[i];

        if (i == numDevices)
            row.place.addSectionHeading ("Applications");

        if (device.isApp())
            row.place.addItem (device.label + (device.playing ? ", playing" : device.connected ? "" : ", not running"),
                               firstDeviceId + (int) i);
        else
            row.place.addItem (device.deviceName + " (" + device.typeName + ")" + (device.connected ? "" : ", not connected"),
                               firstDeviceId + (int) i);
    }

    // Said where the apps would be, so nobody looks for them in vain.
    if (withApps && ! appcapture::isSupported())
    {
        row.place.addSectionHeading ("Applications");
        row.place.addItem (appcapture::whyNotSupported(), firstDeviceId + (int) row.devices.size());
        row.place.setItemEnabled (firstDeviceId + (int) row.devices.size(), false);
    }

    auto selected = masterDeviceId;

    switch (placeOf (row.role))
    {
        case DevicePlace::masterDevice: selected = masterDeviceId; break;
        case DevicePlace::none:         selected = noneId; break;
        case DevicePlace::ownDevice:
            for (size_t i = 0; i < row.devices.size(); ++i)
                if (row.devices[i].matches (chosen))
                    selected = firstDeviceId + (int) i;
            break;
    }

    row.place.setSelectedId (selected, juce::dontSendNotification);
}

int AudioRolesComponent::channelCount (const DeviceEntry& device, bool inputs)
{
    if (device.isApp())
        return 2;

    const auto key = device.typeName + "|" + device.deviceName + (inputs ? "|in" : "|out");

    if (const auto found = channelCounts.find (key); found != channelCounts.end())
        return found->second;

    auto count = 2;

    // Making a device object does not open it; it is only asked its channels.
    for (auto* type : engine.getDeviceManager().getAvailableDeviceTypes())
    {
        if (type->getTypeName() != device.typeName)
            continue;

        std::unique_ptr<juce::AudioIODevice> probe (inputs ? type->createDevice ({}, device.deviceName)
                                                           : type->createDevice (device.deviceName, {}));

        if (probe != nullptr)
            count = inputs ? probe->getInputChannelNames().size() : probe->getOutputChannelNames().size();
    }

    channelCounts[key] = count;
    return count;
}

void AudioRolesComponent::fillChannelBox (Row& row)
{
    row.channels.clear (juce::dontSendNotification);
    row.channels.setEnabled (false);

    const auto place = placeOf (row.role);

    if (place == DevicePlace::ownDevice)
    {
        const auto chosen = endpointFor (row.role).getChoice();
        const auto entry = std::find_if (row.devices.begin(), row.devices.end(),
                                         [&] (const DeviceEntry& d) { return d.matches (chosen); });

        const auto count = entry != row.devices.end() && entry->connected
                             ? channelCount (*entry, isInput (row.role))
                             : chosen.firstChannel + 2;

        for (int first = 0; first < count; first += 2)
            row.channels.addItem (pairName (first, count), first + 1);

        row.channels.setSelectedId (chosen.firstChannel + 1, juce::dontSendNotification);
        row.channels.setEnabled (count > 2);
        return;
    }

    // The booth on the master device takes a pair from the third output on.
    if (place == DevicePlace::masterDevice && row.role == booth)
    {
        const auto outputs = engine.getNumOutputChannels();

        for (int first = 2; first < outputs; first += 2)
            row.channels.addItem (pairName (first, outputs), first + 1);

        row.channels.setSelectedId (engine.getBoothFirstChannel() + 1, juce::dontSendNotification);
        row.channels.setEnabled (outputs > 4);
    }
}

//==============================================================================

void AudioRolesComponent::apply (Row& row, DevicePlace place, const DeviceEndpoint::Choice& choice,
                                 int boothFirstChannel)
{
    switch (row.role)
    {
        case headphones: engine.setHeadphonesPlace (place, choice); break;
        case booth:      engine.setBoothPlace (place, boothFirstChannel, choice); break;
        case mic:        engine.setMicPlace (place, choice); break;
        case aux:        engine.setAuxPlace (place, choice); break;
        case numRoles:   break;
    }
}

void AudioRolesComponent::placeChosen (Row& row)
{
    const auto id = row.place.getSelectedId();
    auto boothFirst = engine.getBoothFirstChannel();

    // A booth newly put on the master device goes past the headphones' pair
    // when the headphones are there too and the device has room.
    if (row.role == booth && engine.getBoothPlace() != DevicePlace::masterDevice)
        boothFirst = engine.getHeadphonesPlace() == DevicePlace::masterDevice
                  && engine.getOutputMode() == OutputMode::separatePairs
                  && engine.getNumOutputChannels() >= 6 ? 4 : 2;

    if (id == masterDeviceId)
        apply (row, DevicePlace::masterDevice, {}, boothFirst);
    else if (id == noneId)
        apply (row, DevicePlace::none, {}, boothFirst);
    else if (juce::isPositiveAndBelow (id - firstDeviceId, (int) row.devices.size()))
    {
        const auto& device = row.devices[(size_t) (id - firstDeviceId)];
        const auto previous = endpointFor (row.role).getChoice();
        const auto first = device.matches (previous) ? previous.firstChannel : 0;
        apply (row, DevicePlace::ownDevice, { device.typeName, device.deviceName, first }, boothFirst);
    }

    fillChannelBox (row);
    updateStatus (row);
}

void AudioRolesComponent::channelChosen (Row& row)
{
    const auto first = row.channels.getSelectedId() - 1;

    if (first < 0)
        return;

    const auto place = placeOf (row.role);

    if (place == DevicePlace::ownDevice)
    {
        auto choice = endpointFor (row.role).getChoice();
        choice.firstChannel = first;
        apply (row, place, choice, engine.getBoothFirstChannel());
    }
    else if (place == DevicePlace::masterDevice && row.role == booth)
    {
        apply (row, place, {}, first);
    }

    updateStatus (row);
}

void AudioRolesComponent::updateStatus (Row& row)
{
    juce::String text;
    auto colour = quietColour;
    const auto input = isInput (row.role);

    switch (placeOf (row.role))
    {
        case DevicePlace::none:
            text = input ? "Hears nothing." : "Off.";
            break;

        case DevicePlace::masterDevice:
        {
            if (row.role == headphones)
            {
                if (! engine.hasCueOutput())
                {
                    text = "The master device has no outputs 3 and 4. Split its output on the Device page, "
                           "or give the headphones a device of their own.";
                    colour = warningColour;
                }
                else
                {
                    text = engine.getOutputMode() == OutputMode::splitStereo
                             ? "The second side of the master device's outputs 1-2, split."
                             : "Outputs 3 and 4 of the master device.";
                }
            }
            else if (row.role == booth)
            {
                const auto first = engine.getBoothFirstChannel();
                const auto outputs = engine.getNumOutputChannels();
                const auto cueThere = engine.getHeadphonesPlace() == DevicePlace::masterDevice
                                   && engine.getOutputMode() == OutputMode::separatePairs
                                   && first < 4;

                if (first >= outputs)
                {
                    text = "The master device has no output " + juce::String (first + 1)
                         + ". Give the booth a device of its own.";
                    colour = warningColour;
                }
                else if (cueThere)
                {
                    text = "Outputs 3 and 4 are the headphones'. Choose other outputs, or move the headphones.";
                    colour = warningColour;
                }
                else
                {
                    text = "Outputs " + pairName (first, outputs) + " of the master device.";
                }
            }
            else
            {
                text = "The master device's inputs. The pair is chosen on the " + juce::String (row.role == mic ? "mic" : "aux")
                     + "'s strip.";
            }

            break;
        }

        case DevicePlace::ownDevice:
        {
            const auto& endpoint = endpointFor (row.role);

            switch (endpoint.getState())
            {
                case DeviceEndpoint::State::running:
                {
                    if (endpoint.getChoice().typeName == appcapture::getTypeName())
                        text << "Listening to " << nameOf (endpoint.getChoice()) << ", ";
                    else
                        text << (input ? "Listening" : "Playing") << ", ";

                    text
                         << juce::roundToInt (endpoint.getLatencySeconds() * 1000.0) << " ms behind the master";

                    if (const auto dropouts = endpoint.getDropouts(); dropouts > 0)
                        text << ", " << dropouts << (dropouts == 1 ? " dropout" : " dropouts");

                    text << ".";

                   #if JUCE_MAC
                    // macOS gives silence, not an error, until it is allowed.
                    if (endpoint.getChoice().typeName == appcapture::getTypeName())
                        text << " Silent? Allow OpenDJ under Privacy & Security, Screen & System Audio Recording.";
                   #endif

                    break;
                }

                case DeviceEndpoint::State::lost:
                case DeviceEndpoint::State::failed:
                {
                    // An app's id means little to anyone; its name does.
                    const auto choice = endpoint.getChoice();
                    text = endpoint.getProblem().replace (choice.deviceName, nameOf (choice)) + ". Waiting for it.";
                    colour = warningColour;
                    break;
                }

                case DeviceEndpoint::State::off:
                    break;
            }

            break;
        }
    }

    row.status.setText (text, juce::dontSendNotification);
    row.status.setColour (juce::Label::textColourId, colour);
}

void AudioRolesComponent::timerCallback()
{
    // What is plugged in, once a second; whether each is playing, four times.
    if (++ticks % 4 == 0)
    {
        if (const auto signature = deviceListSignature(); signature != lastSignature)
        {
            lastSignature = signature;
            channelCounts.clear();

            for (auto& row : rows)
            {
                fillPlaceBox (*row);
                fillChannelBox (*row);
            }
        }
    }

    for (auto& row : rows)
        updateStatus (*row);
}

//==============================================================================

void AudioRolesComponent::paint (juce::Graphics& g)
{
    g.fillAll (background);
    g.setColour (juce::Colours::white.withAlpha (0.06f));

    for (size_t r = 1; r < rows.size(); ++r)
        g.fillRect (rows[r]->name.getX(), rows[r]->name.getY() - 8, getWidth() - 2 * rows[r]->name.getX(), 1);
}

void AudioRolesComponent::resized()
{
    auto area = getLocalBounds().reduced (12);
    explanation.setBounds (area.removeFromTop (34));
    area.removeFromTop (6);

    for (auto& row : rows)
    {
        auto line = area.removeFromTop (26);
        row->name.setBounds (line.removeFromLeft (90));
        row->channels.setBounds (line.removeFromRight (72));
        line.removeFromRight (6);
        row->place.setBounds (line);

        auto statusLine = area.removeFromTop (34);
        statusLine.removeFromLeft (90);
        row->status.setBounds (statusLine);

        if (row->hasLevel || row->hasDelay)
        {
            auto sliders = area.removeFromTop (26);
            sliders.removeFromLeft (90);
            const auto half = sliders.getWidth() / 2;

            if (row->hasLevel)
            {
                auto left = sliders.removeFromLeft (half);
                row->levelLabel.setBounds (left.removeFromLeft (44));
                row->level.setBounds (left.reduced (0, 2));
            }

            if (row->hasDelay)
            {
                auto right = row->hasLevel ? sliders : sliders.removeFromLeft (half);
                row->delayLabel.setBounds (right.removeFromLeft (44));
                row->delay.setBounds (right.reduced (0, 2));
            }
        }

        area.removeFromTop (16);
    }
}

} // namespace opendj
