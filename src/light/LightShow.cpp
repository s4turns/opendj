/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "light/LightShow.h"

#include <algorithm>
#include <cmath>

namespace opendj
{

namespace
{
    LightColour ofHue (double hue, float brightness)
    {
        const auto channel = [hue, brightness] (double offset)
        {
            const auto h = (hue + offset) - std::floor (hue + offset);
            return brightness * (float) juce::jlimit (0.0, 1.0, std::abs (h * 6.0 - 3.0) - 1.0);
        };

        return { channel (0.0), channel (2.0 / 3.0), channel (1.0 / 3.0) };
    }

    /** Six colours far enough apart to look like a change, and not in the
        order of the rainbow, which would look like a drift. */
    double hueOfBar (double bar)
    {
        constexpr double hues[] = { 0.0, 0.6, 0.1, 0.85, 0.35, 0.5 };
        constexpr auto count = (int) std::size (hues);
        const auto index = ((juce::int64) std::floor (bar) % count + count) % count;
        return hues[index];
    }

    double fractionOf (double value) { return value - std::floor (value); }
}

LightColour LightShow::colourOf (LightProgram program, const LightMusic& music, double clock, int light, int numLights)
{
    const auto playing = music.position.deck >= 0;
    const auto beat = playing ? music.position.beat : clock;
    const auto across = numLights > 1 ? (double) light / numLights : 0.0;

    if (program == LightProgram::sound)
    {
        const auto& levels = music.levels;

        // Too few to give each part of the sound lights of its own.
        if (numLights < 3)
            return { levels[0], levels[2], levels[1] };

        const auto part = light % 3;
        return ofHue (hueOfBar (std::floor (beat / 32.0)) + part / 3.0, levels[(size_t) part]);
    }

    // With nothing to go by, enough light to see by.
    if (! playing)
        return ofHue (beat / 64.0 + across * 0.25, 0.3f);

    const auto bar = beat / 4.0;

    switch (program)
    {
        case LightProgram::pulse:
        {
            const auto pulses = music.position.bpm > fastestPulseBpm ? beat / 2.0 : beat;
            const auto left = (float) (1.0 - fractionOf (pulses));
            return ofHue (hueOfBar (bar), 0.12f + 0.88f * left * left);
        }

        case LightProgram::chase:
        {
            // The same limit, for as few lights as would make it a flash.
            const auto step = music.position.bpm > fastestPulseBpm ? beat / 2.0 : beat;
            const auto whole = (juce::int64) std::floor (step);

            if (numLights < 2)
                return ofHue (hueOfBar ((double) whole), 1.0f);

            const auto lit = (whole % numLights + numLights) % numLights;
            return ofHue (hueOfBar (bar), lit == light ? 1.0f : 0.08f);
        }

        case LightProgram::wash:
        case LightProgram::sound:
        default:
            return ofHue (beat / 64.0 + across * 0.25, 1.0f);
    }
}

void LightShow::writeFixture (const LightFixture& fixture, const LightColour& colour, DmxFrame& frame)
{
    const auto channels = fixture.channels.toUpperCase();
    const auto dimmed = channels.containsChar ('D');
    const auto brightest = std::max ({ colour.r, colour.g, colour.b });

    // With a dimmer, that does the dimming, and the colours are the colour.
    const auto scale = dimmed && brightest > 0.0f ? 1.0f / brightest : 1.0f;
    auto r = colour.r * scale, g = colour.g * scale, b = colour.b * scale;

    // What all three have of each other is white, if there is a white to do it.
    auto white = 0.0f;

    if (channels.containsChar ('W'))
    {
        white = std::min ({ r, g, b });

        // White alone has no colour to be, so it is simply as bright.
        if (! channels.containsAnyOf ("RGB"))
            white = std::max ({ r, g, b });
        else
        {
            r -= white;
            g -= white;
            b -= white;
        }
    }

    for (int i = 0; i < channels.length(); ++i)
    {
        const auto address = fixture.address - 1 + i;

        if (! juce::isPositiveAndBelow (address, (int) frame.size()))
            continue;

        auto value = 0.0f;

        switch (channels[i])
        {
            case 'D': value = brightest; break;
            case 'R': value = r; break;
            case 'G': value = g; break;
            case 'B': value = b; break;
            case 'W': value = white; break;
            case 'A': value = std::min (r, g * 2.0f); break;
            case 'F': value = 1.0f; break;
            default: break;
        }

        frame[(size_t) address] = (std::uint8_t) juce::roundToInt (255.0f * juce::jlimit (0.0f, 1.0f, value));
    }
}

LightColour LightShow::limit (Held& held, const LightColour& wanted) const
{
    // As little as a tenth of the way to full is taken for a flash, and for
    // another colour. A drift is nowhere near that in one frame.
    constexpr float flash = 0.1f;
    constexpr float turn = 0.1f;

    const auto full = std::max ({ wanted.r, wanted.g, wanted.b });
    auto bright = full;

    if (! held.rising)
    {
        held.low = std::min (held.low, bright);

        if (bright > held.low + flash)
        {
            if (time - held.lastRise >= leastSecondsBetweenFlashes)
            {
                held.rising = true;
                held.high = bright;
                held.lastRise = time;
            }
            else
                bright = held.low + flash;
        }
    }
    else
    {
        held.high = std::max (held.high, bright);

        if (bright < held.high - flash)
        {
            held.rising = false;
            held.low = bright;
        }
    }

    if (full > 0.0f)
    {
        const LightColour hue { wanted.r / full, wanted.g / full, wanted.b / full };
        const auto apart = std::max ({ std::abs (hue.r - held.hue.r), std::abs (hue.g - held.hue.g),
                                       std::abs (hue.b - held.hue.b) });

        if (apart <= turn)
            held.hue = hue;
        else if (time - held.lastTurn >= leastSecondsBetweenFlashes)
        {
            held.hue = hue;
            held.lastTurn = time;
        }
    }

    return { held.hue.r * bright, held.hue.g * bright, held.hue.b * bright };
}

void LightShow::render (const LightSettings& settings, const LightMusic& music, bool blackout,
                        double seconds, DmxFrame& frame, std::vector<LightColour>& shown)
{
    const auto passed = juce::jlimit (0.0, 1.0, seconds);
    time += passed;
    clock += passed * 2.0;

    const auto level = blackout ? 0.0f : juce::jlimit (0.0f, 1.0f, settings.brightness);
    const auto numLights = (int) settings.fixtures.size();

    frame.fill (0);
    shown.clear();
    lights.resize (settings.fixtures.size());

    for (int i = 0; i < numLights; ++i)
    {
        auto colour = limit (lights[(size_t) i], colourOf (settings.program, music, clock, i, numLights));
        colour.r *= level;
        colour.g *= level;
        colour.b *= level;

        writeFixture (settings.fixtures[(size_t) i], colour, frame);
        shown.push_back (colour);
    }
}

} // namespace opendj
