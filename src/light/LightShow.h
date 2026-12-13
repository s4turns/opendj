/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/BeatPosition.h"
#include "light/LightSettings.h"

#include <array>
#include <cstdint>
#include <vector>

namespace opendj
{

/** The 512 channels of one DMX universe. */
using DmxFrame = std::array<std::uint8_t, 512>;

struct LightColour
{
    float r = 0.0f, g = 0.0f, b = 0.0f;     ///< as bright as it is shown, 0 to 1
};

/** What the lights go by. */
struct LightMusic
{
    BeatPosition position;

    /** The bass, the middle and the top, 0 to 1. */
    std::array<float, 3> levels {};
};

/** Turns music into light. Keeps nothing but the time, and does nothing but
    sums, so that all of it can be tested. */
class LightShow
{
public:
    /** Works out one frame, `seconds` after the last. */
    void render (const LightSettings& settings, const LightMusic& music, bool blackout,
                 double seconds, DmxFrame& frame, std::vector<LightColour>& shown);

    /** What one light of so many should be showing. */
    static LightColour colourOf (LightProgram program, const LightMusic& music, double clock,
                                 int light, int numLights);

    /** Writes one light's channels. Any past the last channel are left out. */
    static void writeFixture (const LightFixture& fixture, const LightColour& colour, DmxFrame& frame);

    /** Flashing faster than three times a second is what sets off fits in
        people with photosensitive epilepsy. So past this tempo the lights pulse
        on every other beat, and whatever the music does, a loop or a scratch or
        anything else, no light brightens or turns to another colour more often
        than this many seconds apart. */
    static constexpr double fastestPulseBpm = 170.0;
    static constexpr double leastSecondsBetweenFlashes = 0.34;

private:
    /** One light as it has been shown, which is what says whether it is about
        to flash. */
    struct Held
    {
        LightColour hue;                    // the colour alone, at its brightest
        bool rising = false;
        float low = 0.0f, high = 0.0f;      // since it last began to rise, or fall
        double lastRise = -1000.0, lastTurn = -1000.0;
    };

    LightColour limit (Held& held, const LightColour& wanted) const;

    std::vector<Held> lights;
    double time = 0.0;      // in seconds
    double clock = 0.0;     // in beats, for when there are none
};

} // namespace opendj
