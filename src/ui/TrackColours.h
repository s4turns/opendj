/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <array>

namespace opendj
{

struct TrackColour
{
    const char* name;
    juce::uint32 argb;
};

/** The colours a track can be given here. An imported one can be any other. */
inline constexpr std::array<TrackColour, 8> trackColours
{{
    { "Red",    0xffe0433e },
    { "Orange", 0xfff08a24 },
    { "Yellow", 0xffe8c832 },
    { "Green",  0xff4cb85c },
    { "Aqua",   0xff35c2f0 },
    { "Blue",   0xff3f6fe0 },
    { "Purple", 0xff8f55d8 },
    { "Pink",   0xfff06ab0 }
}};

} // namespace opendj
