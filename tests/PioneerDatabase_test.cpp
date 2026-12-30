/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "library/PioneerDatabase.h"

using namespace opendj;
using namespace opendj::pioneer;

namespace
{
    std::vector<juce::uint8> bytesOf (std::initializer_list<int> values)
    {
        std::vector<juce::uint8> out;

        for (auto v : values)
            out.push_back ((juce::uint8) v);

        return out;
    }

    juce::uint32 read32 (const juce::MemoryBlock& file, size_t at)
    {
        const auto* b = static_cast<const juce::uint8*> (file.getData()) + at;
        return (juce::uint32) b[0] | ((juce::uint32) b[1] << 8) | ((juce::uint32) b[2] << 16) | ((juce::uint32) b[3] << 24);
    }

    int read16 (const juce::MemoryBlock& file, size_t at)
    {
        const auto* b = static_cast<const juce::uint8*> (file.getData()) + at;
        return (int) b[0] | ((int) b[1] << 8);
    }

    int read8 (const juce::MemoryBlock& file, size_t at)
    {
        return static_cast<const juce::uint8*> (file.getData())[at];
    }

    /** One table's pointer in the file header. */
    struct Pointer { juce::uint32 type, emptyCandidate, first, last; };

    Pointer pointerOf (const juce::MemoryBlock& file, int table)
    {
        const auto at = (size_t) (0x1c + 16 * table);
        return { read32 (file, at), read32 (file, at + 4), read32 (file, at + 8), read32 (file, at + 12) };
    }

    /** The rows of one data page, as a reader of the format would find them:
        through the row index at the end of the page. */
    std::vector<std::vector<juce::uint8>> rowsOf (const juce::MemoryBlock& file, int pageNumber)
    {
        const auto page = (size_t) pageNumber * pageSize;
        const auto packed = (int) read8 (file, page + 0x18) | (read8 (file, page + 0x19) << 8) | (read8 (file, page + 0x1a) << 16);
        const auto numOffsets = packed & 0x1fff;
        const auto used = read16 (file, page + 0x1e);

        std::vector<int> offsets;

        for (int slot = 0; slot < numOffsets; ++slot)
        {
            const auto groupEnd = page + pageSize - (size_t) (0x24 * (slot / 16));
            offsets.push_back (read16 (file, groupEnd - 6 - (size_t) (2 * (slot % 16))));
        }

        std::vector<std::vector<juce::uint8>> rows;

        for (size_t i = 0; i < offsets.size(); ++i)
        {
            const auto end = i + 1 < offsets.size() ? offsets[i + 1] : used;
            const auto* start = static_cast<const juce::uint8*> (file.getData()) + page + 0x28 + (size_t) offsets[i];
            rows.emplace_back (start, start + (end - offsets[i]));
        }

        return rows;
    }

    TrackRow trackNumbered (int id, const juce::String& title)
    {
        TrackRow row;
        row.id = id;
        row.title = title;
        row.filePath = "/Contents/Artist/Album/" + title + ".mp3";
        row.analysisPath = "/PIONEER/USBANLZ/P000/00000000/ANLZ0000.DAT";
        row.dateAdded = "2026-12-30";
        row.analysisDate = "2026-12-30";
        row.tempoHundredths = 12800;
        row.durationSeconds = 300;
        return row;
    }
}

TEST_CASE ("DeviceSQL strings take the form rekordbox writes", "[pioneer][pdb]")
{
    // Empty, and short ASCII: the length counting the flag byte, shifted up
    // with the low bit set. These bytes are straight from rekordbox's files.
    CHECK (deviceString ({}) == bytesOf ({ 0x03 }));
    CHECK (deviceString ("Pink") == bytesOf ({ 0x0b, 'P', 'i', 'n', 'k' }));
    CHECK (deviceString ("2022-02-02").front() == 0x17);

    // 126 characters still fit the short form; 127 need the long one.
    CHECK (deviceString (juce::String::repeatedString ("a", 126)).size() == 127);
    const auto longAscii = deviceString (juce::String::repeatedString ("a", 127));
    REQUIRE (longAscii.size() == 131);
    CHECK (longAscii[0] == 0x40);
    CHECK ((longAscii[1] | (longAscii[2] << 8)) == 131);
    CHECK (longAscii[3] == 0);

    // Anything not ASCII is UTF-16, little-endian, its length counting the
    // four-byte header.
    const auto accented = deviceString (juce::String (juce::CharPointer_UTF8 ("Caf\xc3\xa9")));
    CHECK (accented == bytesOf ({ 0x90, 12, 0, 0, 'C', 0, 'a', 0, 'f', 0, 0xe9, 0 }));
}

TEST_CASE ("An empty export has the layout of a fresh rekordbox one", "[pioneer][pdb]")
{
    DeviceDatabase database ("2026-12-30");
    const auto file = database.build();

    // 41 pages: the header, then an index page and a first page for each of
    // the twenty tables.
    REQUIRE (file.getSize() == 41 * pageSize);
    CHECK (read32 (file, 0x04) == pageSize);
    CHECK (read32 (file, 0x08) == numTables);
    CHECK (read32 (file, 0x10) == 5);

    for (int t = 0; t < numTables; ++t)
    {
        const auto pointer = pointerOf (file, t);
        CHECK (pointer.type == (juce::uint32) t);
        CHECK (pointer.first == (juce::uint32) (2 * t + 1));

        // Every index page says what it is.
        const auto index = (size_t) pointer.first * pageSize;
        CHECK (read32 (file, index + 0x04) == pointer.first);
        CHECK (read8 (file, index + 0x1b) == 0x64);
        CHECK (read16 (file, index + 0x24) == 0x03ec);
        CHECK (read32 (file, index + 0x3c) == 0x1ffffff8u);
    }

    // The tables that rekordbox fills when it makes a database, and nothing
    // else: colours, columns, the two menu tables and the info row. Their
    // candidates for growth lie past the end of the file, the info table's
    // first, as rekordbox numbers them.
    for (auto t : { Table::colours, Table::columns, Table::menu, Table::menuOrder, Table::databaseInfo })
    {
        const auto pointer = pointerOf (file, (int) t);
        CHECK (pointer.last == (juce::uint32) (2 * (int) t + 2));
        CHECK (pointer.emptyCandidate >= 41u);
    }

    CHECK (pointerOf (file, (int) Table::databaseInfo).emptyCandidate == 41u);
    CHECK (pointerOf (file, (int) Table::colours).emptyCandidate == 42u);
    CHECK (pointerOf (file, (int) Table::tracks).last == 1u);
    CHECK (pointerOf (file, (int) Table::tracks).emptyCandidate == 2u);
    CHECK (read32 (file, 0x0c) == 46u);
    CHECK (read32 (file, 0x14) == 9u);      // the header's sequence, as rekordbox's

    CHECK (rowsOf (file, 14).size() == 8);
    CHECK (rowsOf (file, 34).size() == 27);
    CHECK (rowsOf (file, 36).size() == 22);
    CHECK (rowsOf (file, 38).size() == 17);

    // The colours page as rekordbox writes it: eight rows in 124 bytes,
    // 3912 free, and the transaction fields saying all eight were written.
    CHECK (read16 (file, 14 * pageSize + 0x1c) == 3912);
    CHECK (read16 (file, 14 * pageSize + 0x1e) == 124);
    CHECK (read16 (file, 14 * pageSize + 0x20) == 8);
    CHECK (rowsOf (file, 14)[0] == bytesOf ({ 0, 0, 0, 0, 1, 1, 0, 0, 0x0b, 'P', 'i', 'n', 'k', 0, 0, 0 }));

    // The info row: no tracks, and the day.
    const auto info = rowsOf (file, 40);
    REQUIRE (info.size() == 1);
    CHECK (info[0].size() == 40);
    CHECK (juce::String::fromUTF8 ((const char*) info[0].data() + 13, 10) == "2026-12-30");
}

TEST_CASE ("Tracks, names and playlists land in their tables", "[pioneer][pdb]")
{
    DeviceDatabase database ("2026-12-30");

    const auto artist = database.artist ("Loopmasters");
    CHECK (artist == 1);
    CHECK (database.artist ("Loopmasters") == 1);     // found, not added twice
    CHECK (database.artist ("  ") == 0);              // no name is no row
    CHECK (database.artist ("Another") == 2);
    const auto album = database.album ("Demo", artist);
    CHECK (album == 1);
    CHECK (database.album ("Demo", 2) == 2);          // the same title by someone else
    CHECK (database.key ("Am") == 1);

    auto track = trackNumbered (1, "Demo Track 1");
    track.artistId = artist;
    track.albumId = album;
    database.addTrack (track);

    const auto folder = database.addPlaylist (0, "Techno", true);
    const auto list = database.addPlaylist (folder, "Peak time", false);
    database.addToPlaylist (list, 1);

    const auto file = database.build();

    const auto trackRows = rowsOf (file, 2);
    REQUIRE (trackRows.size() == 1);
    const auto& row = trackRows[0];

    // The fixed part is 0x5e bytes, the string offsets follow, and the
    // strings start at 0x88; the row is sized past the 221 bytes below which
    // a CDJ-350 is said to crash.
    CHECK (row[0] == 0x24);
    CHECK (row.size() >= 221);
    CHECK ((row[0x5e] | (row[0x5f] << 8)) == 0x88);
    CHECK ((row[0x38] | (row[0x39] << 8)) == 12800);
    CHECK ((row[0x48] | (row[0x49] << 8)) == 1);

    // The title is in slot 17.
    const auto titleAt = row[0x5e + 2 * 17] | (row[0x5e + 2 * 17 + 1] << 8);
    CHECK (row[(size_t) titleAt] == ((12 + 1) << 1 | 1));
    CHECK (juce::String::fromUTF8 ((const char*) row.data() + titleAt + 1, 12) == "Demo Track 1");

    // Artists know their slot on the page, 0x20 apart.
    const auto artistRows = rowsOf (file, 6);
    REQUIRE (artistRows.size() == 2);
    CHECK (artistRows[0][2] == 0x00);
    CHECK (artistRows[1][2] == 0x20);

    // The playlist tree: a folder at the top and the playlist in it.
    const auto tree = rowsOf (file, 16);
    REQUIRE (tree.size() == 2);
    CHECK (tree[0][16] == 1);           // is a folder
    CHECK (tree[1][0] == folder);       // parent
    CHECK (rowsOf (file, 18).size() == 1);

    // The info row counts the track.
    CHECK (rowsOf (file, 40)[0][4] == 1);
}

TEST_CASE ("A big library spreads over pages that hold together", "[pioneer][pdb]")
{
    DeviceDatabase database ("2026-12-30");

    for (int i = 1; i <= 500; ++i)
    {
        auto track = trackNumbered (i, "Track number " + juce::String (i));
        track.artistId = database.artist ("Artist " + juce::String (i % 50));
        database.addTrack (track);
    }

    const auto file = database.build();
    const auto pointer = pointerOf (file, (int) Table::tracks);

    // Walk the table's chain from its index page, as a player does, and
    // count rows on the way.
    int rows = 0, pagesSeen = 0;
    auto page = read32 (file, (size_t) pointer.first * pageSize + 0x0c);

    while (page != pointer.emptyCandidate)
    {
        REQUIRE (page < file.getSize() / pageSize);
        const auto at = (size_t) page * pageSize;
        CHECK (read32 (file, at + 0x08) == 0u);
        CHECK (read8 (file, at + 0x1b) == 0x24);

        const auto pageRows = rowsOf (file, (int) page);
        const auto used = read16 (file, at + 0x1e);
        const auto free = read16 (file, at + 0x1c);
        const auto n = (int) pageRows.size();

        // What the page says it holds adds up to the page.
        CHECK (0x28 + used + free + n * 2 + ((n + 15) / 16) * 4 == pageSize);

        for (int slot = 0; slot < n; ++slot)
            CHECK ((pageRows[(size_t) slot][2] | (pageRows[(size_t) slot][3] << 8)) == 0x20 * slot);

        rows += n;
        ++pagesSeen;

        if (page == pointer.last)
            CHECK (read32 (file, at + 0x0c) == pointer.emptyCandidate);

        page = read32 (file, at + 0x0c);
    }

    CHECK (rows == 500);
    CHECK (pagesSeen > 1);

    // The header's next unused page is past every page and every candidate.
    CHECK (read32 (file, 0x0c) * (juce::uint32) pageSize >= file.getSize());
}

TEST_CASE ("Artwork lives twenty to a folder", "[pioneer][pdb]")
{
    CHECK (DeviceDatabase::artworkPathFor (1) == "/PIONEER/Artwork/00001/a1.jpg");
    CHECK (DeviceDatabase::artworkPathFor (19, true) == "/PIONEER/Artwork/00001/a19_m.jpg");
    CHECK (DeviceDatabase::artworkPathFor (20) == "/PIONEER/Artwork/00002/a20.jpg");
}

/** Writes an empty export.pdb where OPENDJ_PIONEER_OUT says, with the date
    rekordbox's own empty test export has, for comparing the two byte for byte
    by hand. */
TEST_CASE ("Write an empty export for comparison", "[.pioneer-write]")
{
    const auto out = juce::SystemStats::getEnvironmentVariable ("OPENDJ_PIONEER_OUT", {});

    if (out.isEmpty())
        SKIP ("OPENDJ_PIONEER_OUT is not set");

    DeviceDatabase database ("2022-02-02");
    const auto file = database.build();
    REQUIRE (juce::File (out).replaceWithData (file.getData(), file.getSize()));
}
