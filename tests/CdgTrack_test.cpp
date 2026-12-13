/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "visual/CdgTrack.h"

#include <random>

using opendj::CdgTrack;

namespace
{
    /** Builds a CD+G file a packet at a time. */
    struct Cdg
    {
        Cdg& packet (int instruction, std::initializer_list<int> data, int command = 9)
        {
            std::uint8_t bytes[CdgTrack::packetBytes] {};
            bytes[0] = (std::uint8_t) command;
            bytes[1] = (std::uint8_t) instruction;

            auto i = 4;

            for (auto value : data)
                bytes[i++] = (std::uint8_t) value;

            // The top two bits of every byte are someone else's, and set here
            // to show they are ignored.
            for (auto& byte : bytes)
                byte |= 0xc0;

            block.append (bytes, sizeof (bytes));
            return *this;
        }

        Cdg& nothing (int count = 1)
        {
            for (int i = 0; i < count; ++i)
                packet (0, {}, 0);

            return *this;
        }

        Cdg& preset (int colour) { return packet (1, { colour }); }
        Cdg& border (int colour) { return packet (2, { colour }); }

        /** Colours 0 to 7, or 8 to 15, each 0xRGB with four bits a channel. */
        Cdg& colours (bool high, std::initializer_list<int> rgb)
        {
            std::uint8_t bytes[CdgTrack::packetBytes] {};
            bytes[0] = 9;
            bytes[1] = high ? 31 : 30;
            auto i = 0;

            for (auto colour : rgb)
            {
                const auto r = (colour >> 8) & 15, g = (colour >> 4) & 15, b = colour & 15;
                bytes[4 + 2 * i] = (std::uint8_t) ((r << 2) | (g >> 2));
                bytes[5 + 2 * i] = (std::uint8_t) (((g & 3) << 4) | b);
                ++i;
            }

            block.append (bytes, sizeof (bytes));
            return *this;
        }

        Cdg& tile (int off, int on, int row, int column, std::array<int, 12> lines, bool exclusiveOr = false)
        {
            std::uint8_t bytes[CdgTrack::packetBytes] {};
            bytes[0] = 9;
            bytes[1] = exclusiveOr ? 38 : 6;
            bytes[4] = (std::uint8_t) off;
            bytes[5] = (std::uint8_t) on;
            bytes[6] = (std::uint8_t) row;
            bytes[7] = (std::uint8_t) column;

            for (int i = 0; i < 12; ++i)
                bytes[8 + i] = (std::uint8_t) lines[(size_t) i];

            block.append (bytes, sizeof (bytes));
            return *this;
        }

        CdgTrack load() const
        {
            CdgTrack track;
            REQUIRE (track.load (block));
            return track;
        }

        juce::MemoryBlock block;
    };

    std::array<int, 12> solid() { std::array<int, 12> lines; lines.fill (0x3f); return lines; }

    int at (const CdgTrack& track, int x, int y) { return track.getPixels()[y * CdgTrack::width + x]; }

    bool samePicture (const CdgTrack& a, const CdgTrack& b)
    {
        for (int i = 0; i < 16; ++i)
            if (a.getColour (i) != b.getColour (i))
                return false;

        return std::equal (a.getPixels(), a.getPixels() + CdgTrack::width * CdgTrack::height, b.getPixels());
    }
}

TEST_CASE ("only a file that draws is taken for karaoke", "[cdg]")
{
    CdgTrack track;

    CHECK_FALSE (track.load ({}));
    CHECK_FALSE (track.load (Cdg().nothing (300).block));
    CHECK_FALSE (track.isLoaded());

    // A partial last packet is left off rather than read past the end.
    auto block = Cdg().nothing (10).preset (3).block;
    block.append ("abc", 3);
    REQUIRE (track.load (block));
    CHECK (track.getNumPackets() == 11);
    CHECK_THAT (track.getLengthSeconds(), Catch::Matchers::WithinAbs (11.0 / 300.0, 1.0e-12));
}

TEST_CASE ("a preset fills the screen and a border preset only its edge", "[cdg]")
{
    auto track = Cdg().preset (5).border (9).load();
    REQUIRE (track.seek (1.0));

    CHECK (at (track, 150, 100) == 5);
    CHECK (at (track, CdgTrack::borderWidth, CdgTrack::borderHeight) == 5);
    CHECK (at (track, 0, 0) == 9);
    CHECK (at (track, CdgTrack::width - 1, 100) == 9);
    CHECK (at (track, 150, CdgTrack::height - 1) == 9);
    CHECK (at (track, CdgTrack::borderWidth - 1, 100) == 9);
}

TEST_CASE ("a preset sent again in case the first was lost is not acted on twice", "[cdg]")
{
    // The repeat count says this is the same preset again. Acting on it
    // would wipe out what was drawn in between.
    auto track = Cdg().preset (5).tile (0, 6, 5, 5, solid()).packet (1, { 2, 1 }).packet (2, { 3, 1 }).load();
    track.seek (1.0);
    CHECK (at (track, 30, 60) == 6);
    CHECK (at (track, 0, 0) == 5);
}

TEST_CASE ("colours are read four bits a channel", "[cdg]")
{
    auto track = Cdg().colours (false, { 0xf00, 0x0f0, 0x00f, 0x123 }).colours (true, { 0xfff }).load();
    track.seek (1.0);

    CHECK (track.getColour (0) == 0xff0000u);
    CHECK (track.getColour (1) == 0x00ff00u);
    CHECK (track.getColour (2) == 0x0000ffu);
    CHECK (track.getColour (3) == 0x112233u);
    CHECK (track.getColour (8) == 0xffffffu);
    CHECK (track.getColour (4) == 0u);
}

TEST_CASE ("a tile is drawn on its grid, leftmost bit first, and XOR undoes itself", "[cdg]")
{
    std::array<int, 12> lines {};
    lines[0] = 0x20;    // leftmost pixel of the top line
    lines[11] = 0x01;   // rightmost of the bottom one

    auto track = Cdg().preset (0).tile (2, 7, 1, 3, lines).load();
    track.seek (1.0);

    CHECK (at (track, 18, 12) == 7);
    CHECK (at (track, 19, 12) == 2);
    CHECK (at (track, 23, 23) == 7);
    CHECK (at (track, 24, 23) == 0);    // just outside the tile

    auto twice = Cdg().preset (4).tile (1, 3, 2, 2, lines, true).tile (1, 3, 2, 2, lines, true).load();
    twice.seek (1.0);
    CHECK (at (twice, 12, 24) == 4);
    CHECK (at (twice, 13, 24) == 4);

    auto once = Cdg().preset (4).tile (1, 3, 2, 2, lines, true).load();
    once.seek (1.0);
    CHECK (at (once, 12, 24) == (4 ^ 3));
    CHECK (at (once, 13, 24) == (4 ^ 1));
}

TEST_CASE ("a tile off the screen is ignored", "[cdg]")
{
    auto track = Cdg().preset (1).tile (0, 6, 31, 63, solid()).tile (0, 6, 17, 49, solid()).load();
    track.seek (1.0);

    // Row 17 and column 49 are the last whole tiles; 31 and 63 are past it.
    CHECK (at (track, 49 * 6, 17 * 12) == 6);
    CHECK (at (track, CdgTrack::width - 1, CdgTrack::height - 1) == 6);

    for (int y = 0; y < 17 * 12; ++y)
        for (int x = 0; x < CdgTrack::width; ++x)
            if (at (track, x, y) != 1)
                FAIL ("something drawn at " << x << ", " << y);
}

TEST_CASE ("a scroll moves the picture, filling or wrapping what it uncovers", "[cdg]")
{
    // A mark at the left of the top row of tiles, then the screen moved a
    // tile to the left.
    auto filled = Cdg().preset (0).tile (0, 5, 0, 0, solid()).packet (20, { 9, 0x20, 0 }).load();
    filled.seek (1.0);
    CHECK (at (filled, 0, 0) == 0);                     // where the tile's neighbour was
    CHECK (at (filled, CdgTrack::width - 1, 0) == 9);   // uncovered, so the given colour

    auto wrapped = Cdg().preset (0).tile (0, 5, 0, 0, solid()).packet (24, { 9, 0x20, 0 }).load();
    wrapped.seek (1.0);
    CHECK (at (wrapped, CdgTrack::width - 1, 0) == 5);  // round to the other side
    CHECK (at (wrapped, CdgTrack::width - 6, 11) == 5);
    CHECK (at (wrapped, CdgTrack::width - 7, 0) == 0);

    // Down a tile.
    auto down = Cdg().preset (0).tile (0, 5, 0, 0, solid()).packet (24, { 0, 0, 0x10 }).load();
    down.seek (1.0);
    CHECK (at (down, 0, 12) == 5);
    CHECK (at (down, 0, 11) == 0);

    // A fine offset moves the picture and where later tiles land.
    auto fine = Cdg().preset (0).packet (20, { 0, 3, 0 }).tile (0, 5, 0, 0, solid()).load();
    fine.seek (1.0);
    CHECK (at (fine, 3, 0) == 5);
    CHECK (at (fine, 2, 0) == 0);
}

TEST_CASE ("packets that are not graphics change nothing", "[cdg]")
{
    auto track = Cdg().preset (2).packet (1, { 7 }, 8).packet (5, { 7 }).load();
    track.seek (1.0);
    CHECK (at (track, 150, 100) == 2);
}

TEST_CASE ("the picture depends only on where the song is", "[cdg]")
{
    // Forty seconds of random drawing, so jumps cross the screens kept along
    // the way, in both directions.
    Cdg cdg;
    std::mt19937 random (12345);
    cdg.colours (false, { 0x000, 0xfff, 0xf00, 0x0f0, 0x00f, 0xff0, 0x0ff, 0xf0f });

    for (int p = 0; p < 40 * CdgTrack::packetsPerSecond; ++p)
    {
        const auto kind = random() % 20;

        if (kind < 12)
        {
            std::array<int, 12> lines;

            for (auto& line : lines)
                line = (int) (random() % 64);

            cdg.tile ((int) (random() % 16), (int) (random() % 16), (int) (random() % 18), (int) (random() % 50), lines, kind % 2 == 0);
        }
        else if (kind == 12)
        {
            cdg.packet (random() % 2 == 0 ? 20 : 24, { (int) (random() % 16), (int) (random() % 64), (int) (random() % 64) });
        }
        else if (kind == 13 && random() % 50 == 0)
        {
            cdg.preset ((int) (random() % 16));
        }
        else
        {
            cdg.nothing();
        }
    }

    auto jumping = cdg.load();

    for (const auto seconds : { 5.0, 33.3, 2.0, 39.99, 10.0, 9.99, 20.01, 0.5, 31.0, 30.0, 25.0, 50.0 })
    {
        INFO (seconds);
        jumping.seek (seconds);

        auto straight = cdg.load();
        straight.seek (seconds);

        CHECK (jumping.getPosition() == straight.getPosition());
        CHECK (samePicture (jumping, straight));
    }

    // Before the start, nothing has been drawn.
    jumping.seek (-2.0);
    CHECK (jumping.getPosition() == 0);
    CHECK (jumping.getColour (1) == 0u);
    CHECK_FALSE (jumping.seek (0.0));
}

TEST_CASE ("moving through empty packets is not a change to redraw", "[cdg]")
{
    // Most packets in a real file draw nothing, and the window redraws only
    // when one did.
    auto track = Cdg().preset (1).nothing (299).tile (0, 6, 5, 5, solid()).nothing (300).load();

    CHECK (track.seek (0.5));           // the preset
    CHECK_FALSE (track.seek (0.9));     // nothing but empty packets
    CHECK (track.seek (1.1));           // the tile
    CHECK_FALSE (track.seek (1.9));
    CHECK (track.seek (0.2));           // back to a kept screen
}

TEST_CASE ("the lyrics are found beside the song, in any case", "[cdg]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("opendj-cdg-test");
    folder.deleteRecursively();
    REQUIRE (folder.createDirectory());

    const auto song = folder.getChildFile ("Some Song.mp3");
    const auto other = folder.getChildFile ("Other.flac");
    song.replaceWithText ("x");
    other.replaceWithText ("x");
    folder.getChildFile ("Some Song.CDG").replaceWithText ("x");

    CHECK (CdgTrack::findBeside (song).getFileName().equalsIgnoreCase ("Some Song.cdg"));
    CHECK (CdgTrack::findBeside (other) == juce::File());
    CHECK (CdgTrack::findBeside ({}) == juce::File());

    folder.deleteRecursively();
}

