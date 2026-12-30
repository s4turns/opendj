/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/AudioEngine.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <map>
#include <memory>
#include <vector>

namespace opendj
{

/** The Roles page of Audio setup (#66): where the headphones, the booth, the
    mic and the aux are. Each can stay on the master device, chosen on the
    Device page, or go to a device of its own, or nowhere.

    Changes take effect at once, as the rest of the dialog's do. The page
    looks again at what is plugged in every second, and says under each row
    whether that device is playing and how far behind the master it is, or
    why it is not, which is the only place a missing device is mentioned. */
class AudioRolesComponent final : public juce::Component,
                                  private juce::Timer
{
public:
    explicit AudioRolesComponent (AudioEngine& engine);
    ~AudioRolesComponent() override;

    void resized() override;
    void paint (juce::Graphics& g) override;

    /** The text under a role, for a test or the accessibility tree. */
    juce::String getStatusText (int role) const;

    enum Role { headphones, booth, mic, aux, numRoles };

private:
    struct DeviceEntry
    {
        juce::String typeName, deviceName;
        bool connected = true;
        juce::String label;         // for an app, what to call it; empty for a device
        bool playing = false;

        bool isApp() const { return typeName == appcapture::getTypeName(); }

        bool matches (const DeviceEndpoint::Choice& choice) const
        {
            return typeName == choice.typeName && deviceName == choice.deviceName;
        }
    };

    struct Row
    {
        Role role;
        juce::Label name, status;
        juce::ComboBox place, channels;
        juce::Slider level, delay;
        juce::Label levelLabel, delayLabel;
        bool hasLevel = false, hasDelay = false;
        std::vector<DeviceEntry> devices;      // what the place box lists, in order
    };

    // Place box ids: the master device, none, and each device from here on.
    static constexpr int masterDeviceId = 1, noneId = 2, firstDeviceId = 10;

    void timerCallback() override;

    bool isInput (Role role) const noexcept { return role == mic || role == aux; }
    DeviceEndpoint& endpointFor (Role role);
    DevicePlace placeOf (Role role) const;

    /** Every device of every type the master device's manager knows, the
        master device itself left out. */
    std::vector<DeviceEntry> listDevices (bool inputs) const;
    juce::String deviceListSignature() const;

    /** The aux can hear another application (#66): these are listed after
        the devices, those playing first. */
    std::vector<DeviceEntry> listApps() const;

    /** What to call what a role is on: an app by its name, a device by its. */
    juce::String nameOf (const DeviceEndpoint::Choice& choice) const;

    void fillPlaceBox (Row& row);
    void fillChannelBox (Row& row);
    void placeChosen (Row& row);
    void channelChosen (Row& row);
    void updateStatus (Row& row);

    /** How many channels a device has, asked once and remembered. */
    int channelCount (const DeviceEntry& device, bool inputs);

    /** Puts a role where the boxes say. */
    void apply (Row& row, DevicePlace place, const DeviceEndpoint::Choice& choice, int boothFirstChannel);

    AudioEngine& engine;
    std::array<std::unique_ptr<Row>, numRoles> rows;
    juce::Label explanation;
    juce::String lastSignature;
    std::map<juce::String, int> channelCounts;
    int ticks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioRolesComponent)
};

} // namespace opendj
