/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "light/LightSettings.h"

#include <cmath>

namespace opendj
{

namespace
{
    const char* const connectionNames[] = { "art_net", "sacn", "usb_pro" };
    const char* const programNames[] = { "wash", "pulse", "chase", "sound" };

    template <size_t size>
    int indexOf (const char* const (&names)[size], const juce::var& name, int otherwise)
    {
        for (size_t i = 0; i < size; ++i)
            if (name.toString() == names[i])
                return (int) i;

        return otherwise;
    }

    double number (const juce::var& value, double otherwise, double least, double most)
    {
        if (! (value.isInt() || value.isInt64() || value.isDouble()) || ! std::isfinite ((double) value))
            return otherwise;

        return juce::jlimit (least, most, (double) value);
    }
}

juce::var LightSettings::toVar() const
{
    auto* root = new juce::DynamicObject();
    const juce::var result (root);

    root->setProperty ("os2l", os2l);
    root->setProperty ("os2l_address", os2lAddress);

    juce::Array<juce::var> names;

    for (const auto& button : buttons)
        names.add (button);

    root->setProperty ("buttons", names);

    root->setProperty ("dmx", dmx);
    root->setProperty ("connection", connectionNames[(int) connection]);
    root->setProperty ("address", address);
    root->setProperty ("universe", universe);
    root->setProperty ("serial_port", serialPort);
    root->setProperty ("program", programNames[(int) program]);
    root->setProperty ("brightness", brightness);
    root->setProperty ("lead_ms", leadMs);
    root->setProperty ("source_id", sourceId);

    juce::Array<juce::var> lights;

    for (const auto& fixture : fixtures)
    {
        auto* light = new juce::DynamicObject();
        light->setProperty ("name", fixture.name);
        light->setProperty ("address", fixture.address);
        light->setProperty ("channels", fixture.channels);
        lights.add (juce::var (light));
    }

    root->setProperty ("lights", lights);
    return result;
}

LightSettings LightSettings::fromVar (const juce::var& source)
{
    LightSettings settings;

    settings.os2l = (bool) source["os2l"];
    settings.os2lAddress = source["os2l_address"].toString();

    if (const auto* names = source["buttons"].getArray())
        for (int i = 0; i < juce::jmin (numButtons, names->size()); ++i)
            settings.buttons[(size_t) i] = names->getReference (i).toString();

    settings.dmx = (bool) source["dmx"];
    settings.connection = (DmxConnection) indexOf (connectionNames, source["connection"], (int) settings.connection);
    settings.address = source["address"].toString();
    settings.universe = (int) number (source["universe"], settings.universe, 0, 63999);
    settings.serialPort = source["serial_port"].toString();
    settings.program = (LightProgram) indexOf (programNames, source["program"], (int) settings.program);
    settings.brightness = (float) number (source["brightness"], settings.brightness, 0.0, 1.0);
    settings.leadMs = number (source["lead_ms"], settings.leadMs, -500.0, 500.0);
    settings.sourceId = source["source_id"].toString();

    if (const auto* lights = source["lights"].getArray())
        for (const auto& light : *lights)
            if (light.isObject() && settings.fixtures.size() < 512)
                settings.fixtures.push_back ({ light["name"].toString(),
                                               (int) number (light["address"], 1, 1, 512),
                                               light["channels"].toString().substring (0, 64) });

    return settings;
}

} // namespace opendj
