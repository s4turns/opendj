/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "visual/CdgTrack.h"

#include <cmath>

namespace opendj
{

namespace
{
    // Only the low six bits of every byte carry anything: CD+G rides in the
    // subcode channels R to W of an audio CD, six of them.
    constexpr std::uint8_t sixBits = 0x3f;
    constexpr std::uint8_t graphicsCommand = 9;

    enum Instruction : std::uint8_t
    {
        memoryPreset = 1,
        borderPreset = 2,
        tileNormal = 6,
        scrollPreset = 20,
        scrollCopy = 24,
        loadColoursLow = 30,
        loadColoursHigh = 31,
        tileExclusiveOr = 38
    };

    /** The most screens kept for jumping back, so an hour costs no more than
        about 13 MB however it is cut. Every ten seconds for most songs. */
    constexpr int mostKept = 200;
}

CdgTrack::CdgTrack() = default;

bool CdgTrack::load (const juce::MemoryBlock& data)
{
    packets.clear();
    kept.clear();
    screen = {};
    applied = 0;

    const auto size = (juce::int64) data.getSize();

    if (size < packetBytes || size > largestBytes)
        return false;

    const auto whole = (size_t) (size / packetBytes) * packetBytes;
    const auto* bytes = static_cast<const std::uint8_t*> (data.getData());

    // A file that never draws is not a karaoke track, whatever it is called.
    auto draws = false;

    for (size_t p = 0; p < whole && ! draws; p += packetBytes)
        draws = (bytes[p] & sixBits) == graphicsCommand;

    if (! draws)
        return false;

    packets.assign (bytes, bytes + whole);

    // Every screen worth keeping, found by playing it all through once now,
    // when it costs a few milliseconds nobody notices, rather than at the
    // moment somebody jumps back mid-song.
    const auto total = getNumPackets();
    keptEvery = juce::jmax (packetsPerSecond * 10, total / mostKept + 1);

    Screen working;

    for (int p = 0; p < total; ++p)
    {
        if (p % keptEvery == 0)
            kept.push_back (working);

        apply (working, packets.data() + (size_t) p * packetBytes);
    }

    return true;
}

bool CdgTrack::loadFile (const juce::File& file)
{
    if (! file.existsAsFile() || file.getSize() > largestBytes)
        return load ({});

    juce::MemoryBlock data;

    if (! file.loadFileAsData (data))
        return load ({});

    return load (data);
}

juce::File CdgTrack::findBeside (const juce::File& audioFile)
{
    if (audioFile == juce::File())
        return {};

    const auto name = audioFile.getFileNameWithoutExtension();

    for (const auto* extension : { ".cdg", ".CDG", ".Cdg" })
        if (const auto candidate = audioFile.getSiblingFile (name + extension); candidate.existsAsFile())
            return candidate;

    // A case-insensitive file system has answered already; on one that is
    // not, any other spelling of the extension is found by looking.
    for (const auto& sibling : audioFile.getParentDirectory().findChildFiles (juce::File::findFiles, false, name + ".*"))
        if (sibling.getFileExtension().equalsIgnoreCase (".cdg"))
            return sibling;

    return {};
}

bool CdgTrack::seek (double seconds)
{
    if (! isLoaded())
        return false;

    const auto total = getNumPackets();
    const auto wanted = std::isfinite (seconds) && seconds > 0.0
                            ? (int) juce::jlimit (0.0, (double) total, std::floor (seconds * packetsPerSecond))
                            : 0;

    if (wanted == applied)
        return false;

    // Back, or so far forward that a kept screen is nearer: start from the
    // last one kept before where it is wanted.
    const auto keptIndex = juce::jmin ((int) kept.size() - 1, wanted / keptEvery);
    const auto keptAt = keptIndex * keptEvery;

    auto changed = false;

    if (wanted < applied || keptAt > applied)
    {
        screen = kept[(size_t) keptIndex];
        applied = keptAt;
        changed = true;
    }

    for (; applied < wanted; ++applied)
        changed = apply (screen, packets.data() + (size_t) applied * packetBytes) || changed;

    return changed;
}

//==============================================================================

bool CdgTrack::apply (Screen& screen, const std::uint8_t* packet)
{
    if ((packet[0] & sixBits) != graphicsCommand)
        return false;

    std::uint8_t data[16];

    for (int i = 0; i < 16; ++i)
        data[i] = packet[4 + i] & sixBits;

    const auto repeat = (data[1] & 0x0f) != 0;

    switch (packet[1] & sixBits)
    {
        // A preset with a repeat count is the same one sent again, in case
        // the first was lost to a scratch on the disc; a file has no
        // scratches, so only the first is acted on.
        case memoryPreset:    if (repeat) return false; fill (screen, data[0] & 0x0f, false); return true;
        case borderPreset:    if (repeat) return false; fill (screen, data[0] & 0x0f, true); return true;
        case tileNormal:      return tile (screen, data, false);
        case tileExclusiveOr: return tile (screen, data, true);
        case scrollPreset:    return scroll (screen, data, false);
        case scrollCopy:      return scroll (screen, data, true);
        case loadColoursLow:  loadColours (screen, data, 0); return true;
        case loadColoursHigh: loadColours (screen, data, 8); return true;
        default:              return false;    // transparency, and anything unknown
    }
}

void CdgTrack::fill (Screen& screen, int colour, bool borderOnly)
{
    for (int y = 0; y < height; ++y)
    {
        const auto borderRow = y < borderHeight || y >= height - borderHeight;

        for (int x = 0; x < width; ++x)
            if (! borderOnly || borderRow || x < borderWidth || x >= width - borderWidth)
                screen.pixels[(size_t) (y * width + x)] = (std::uint8_t) colour;
    }
}

bool CdgTrack::tile (Screen& screen, const std::uint8_t* data, bool exclusiveOr)
{
    const auto colours = std::array<std::uint8_t, 2> { (std::uint8_t) (data[0] & 0x0f), (std::uint8_t) (data[1] & 0x0f) };

    // Placed on a grid of 6 by 12 tiles, moved by however far the screen
    // has been finely scrolled, as the scroll moved what was already drawn.
    const auto top = (data[2] & 0x1f) * 12 + screen.vScroll;
    const auto left = (data[3] & 0x3f) * 6 + screen.hScroll;

    if (top > height - 12 || left > width - 6)
        return false;

    for (int row = 0; row < 12; ++row)
    {
        const auto bits = data[4 + row];
        auto* line = screen.pixels.data() + (size_t) ((top + row) * width + left);

        for (int column = 0; column < 6; ++column)
        {
            const auto colour = colours[(bits >> (5 - column)) & 1];
            line[column] = exclusiveOr ? (std::uint8_t) ((line[column] ^ colour) & 0x0f) : colour;
        }
    }
    return true;
}

bool CdgTrack::scroll (Screen& screen, const std::uint8_t* data, bool wrap)
{
    const auto colour = (std::uint8_t) (data[0] & 0x0f);
    const auto horizontal = (data[1] >> 4) & 3;
    const auto vertical = (data[2] >> 4) & 3;
    const auto hOffset = juce::jmin (data[1] & 7, borderWidth - 1);
    const auto vOffset = juce::jmin (data[2] & 0x0f, borderHeight - 1);

    // How far everything moves: a whole tile for a scroll command, and the
    // change in the fine offset as well, so the offset is in the picture
    // itself rather than something to remember when showing it.
    auto right = hOffset - screen.hScroll;
    auto down = screen.vScroll - vOffset;
    screen.hScroll = hOffset;
    screen.vScroll = vOffset;

    if (horizontal == 1) right += 6;
    if (horizontal == 2) right -= 6;
    if (vertical == 1)   down += 12;
    if (vertical == 2)   down -= 12;

    if (right == 0 && down == 0)
        return false;

    // Done as FFmpeg does it, which is what most karaoke players show: the
    // picture moved, then the rows it uncovered, then the columns, each
    // filled with the colour or with what went off the other side. The
    // strips are not themselves moved the other way, which only matters in
    // a corner, and only when both ways are scrolled at once.
    const auto before = screen.pixels;
    const auto in = [&before] (int x, int y) { return before[(size_t) (y * width + x)]; };
    auto out = [&screen] (int x, int y) -> std::uint8_t& { return screen.pixels[(size_t) (y * width + x)]; };

    for (int y = juce::jmax (0, down); y < juce::jmin (height + down, height); ++y)
        for (int x = juce::jmax (0, right); x < juce::jmin (width + right, width); ++x)
            out (x, y) = in (x - right, y - down);

    for (int row = 0; row < std::abs (down); ++row)
    {
        const auto y = down > 0 ? row : height + down + row;
        const auto fromY = down > 0 ? height - down + row : row;

        for (int x = 0; x < width; ++x)
            out (x, y) = wrap ? in (x, fromY) : colour;
    }

    for (int column = 0; column < std::abs (right); ++column)
    {
        const auto x = right > 0 ? column : width + right + column;
        const auto fromX = right > 0 ? width - right + column : column;

        for (int y = 0; y < height; ++y)
            out (x, y) = wrap ? in (fromX, y) : colour;
    }
    return true;
}

void CdgTrack::loadColours (Screen& screen, const std::uint8_t* data, int first)
{
    // Four bits a channel, spread over two six-bit bytes: rrrrgg, ggbbbb.
    for (int i = 0; i < 8; ++i)
    {
        const auto high = data[2 * i], low = data[2 * i + 1];
        const auto red = (high >> 2) & 0x0f;
        const auto green = ((high & 3) << 2) | ((low >> 4) & 3);
        const auto blue = low & 0x0f;
        screen.palette[(size_t) (first + i)] = (std::uint32_t) ((red * 17) << 16 | (green * 17) << 8 | (blue * 17));
    }
}

} // namespace opendj
