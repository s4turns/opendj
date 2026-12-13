/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <vector>

namespace opendj
{

/** One light: where it listens, and what each of its channels does. */
struct LightFixture
{
    juce::String name;
    int address = 1;                    ///< of its first channel, 1 to 512

    /** A letter for each channel in order: D a dimmer, R G B W A the colours
        (A is amber), F one held full open, and anything else one left at 0. */
    juce::String channels = "RGB";

    bool operator== (const LightFixture& other) const
    {
        return name == other.name && address == other.address && channels == other.channels;
    }
};

/** What the lights do. */
enum class LightProgram
{
    wash,       ///< colours drifting across the lights
    pulse,      ///< every light on the beat, in a colour a bar
    chase,      ///< one light after another, a beat each
    sound       ///< the bass, the middle and the top, as loud as they are
};

constexpr int numLightPrograms = 4;

enum class DmxConnection { artNet, sAcn, usbPro };

/** Everything about the lights that is worth keeping between sessions. */
struct LightSettings
{
    static constexpr int numButtons = 8;

    /** Beats and buttons to lighting software, over OS2L. */
    bool os2l = false;

    /** Host, or host:port. Empty finds one. */
    juce::String os2lAddress;

    /** What the buttons are called there, which is how it knows them. */
    std::array<juce::String, numButtons> buttons;

    /** Lights driven from here, over DMX. */
    bool dmx = false;
    DmxConnection connection = DmxConnection::artNet;
    juce::String address;       ///< the node's. Empty is multicast, for sACN
    int universe = 0;           ///< Art-Net counts from 0 and sACN from 1
    juce::String serialPort;

    std::vector<LightFixture> fixtures;
    LightProgram program = LightProgram::pulse;
    float brightness = 1.0f;

    /** How much earlier than the music the lights are told, for lights that
        are slow to get there. Below 0 is later. */
    double leadMs = 0.0;

    /** Who this is, to everything listening to sACN. */
    juce::String sourceId;

    juce::var toVar() const;
    static LightSettings fromVar (const juce::var& source);
};

} // namespace opendj
