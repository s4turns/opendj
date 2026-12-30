/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <map>
#include <vector>

namespace opendj::pioneer
{

/** The tables of export.pdb, numbered as the players number them. A file has
    all twenty in this order whether they hold anything or not: the ones with
    no name here are tables nobody has worked out, and players are reported to
    crash when they are missing. */
enum class Table : int
{
    tracks = 0,
    genres = 1,
    artists = 2,
    albums = 3,
    labels = 4,
    keys = 5,
    colours = 6,
    playlistTree = 7,
    playlistEntries = 8,
    historyPlaylists = 11,
    historyEntries = 12,
    artwork = 13,
    columns = 16,
    menu = 17,
    menuOrder = 18,
    databaseInfo = 19
};

inline constexpr int numTables = 20;
inline constexpr int pageSize = 4096;

/** How a file's audio is described in a track row. */
enum class FileType : int
{
    mp3 = 1,
    m4a = 4,
    flac = 5,
    wav = 0x0b,
    aiff = 0x0c
};

/** A string as DeviceSQL stores it: one byte of length for short ASCII, a
    four-byte header for anything longer, and UTF-16 for anything that is not
    ASCII. There is no terminator. */
std::vector<juce::uint8> deviceString (const juce::String& text);

/** Everything a player is shown about one track. The ids point at rows the
    same database was given (0 for none); times and sizes describe the file as
    it is on the stick, which after a conversion is not the file in the
    library. */
struct TrackRow
{
    int id = 0;
    int artistId = 0, albumId = 0, genreId = 0, keyId = 0, labelId = 0, artworkId = 0;
    int colourId = 0;               ///< 1 to 8, rekordbox's pink to purple; 0 for none
    int rating = 0;                 ///< 0 to 5
    int sampleRate = 44100;
    int sampleDepth = 16;
    int bitrateKbps = 0;
    juce::int64 fileSize = 0;
    int tempoHundredths = 0;        ///< BPM times 100
    int durationSeconds = 0;
    FileType fileType = FileType::mp3;
    int trackNumber = 0;
    int year = 0;

    juce::String title;
    juce::String comment;
    juce::String filePath;          ///< "/Contents/Artist/Album/Title.mp3"
    juce::String analysisPath;      ///< "/PIONEER/USBANLZ/P051/0001D603/ANLZ0000.DAT"
    juce::String dateAdded;         ///< "YYYY-MM-DD"
    juce::String analysisDate;      ///< "YYYY-MM-DD"
};

/** Builds a PIONEER/rekordbox/export.pdb from scratch.

    The layout is the one a fresh rekordbox export has, worked out from the
    files rekordbox writes and from what others found players to accept:
    four-kilobyte pages, the first of each table an index page, rows packed
    from the front of a page and their offsets indexed from the back. Fixed
    tables (colours, the browse columns and the two menu tables) carry exactly
    the rows rekordbox puts in a new export.

    The database is built in memory and written in one go. Nothing here is
    ever updated in place, so there are never deleted rows to account for.
*/
class DeviceDatabase
{
public:
    /** The date goes into the database's info row, as the day it was made. */
    explicit DeviceDatabase (juce::String creationDate);

    /** Each of these finds the row with that name, or adds one. They return its
        id, or 0 for an empty name, which is how a track says it has none. */
    int genre (const juce::String& name);
    int artist (const juce::String& name);
    int album (const juce::String& name, int artistId);
    int label (const juce::String& name);
    int key (const juce::String& name);

    /** An artwork row for a picture on the stick, "/PIONEER/Artwork/00001/a1.jpg".
        The id is the next one; artworkPathFor() gives the path it should have. */
    int nextArtworkId() const noexcept { return (int) artwork.size() + 1; }
    int addArtwork (const juce::String& devicePath);

    void addTrack (const TrackRow& track);

    /** Adds a folder or a playlist at the end of its parent's children, 0 being
        the top. Returns its id. */
    int addPlaylist (int parentId, const juce::String& name, bool isFolder);

    /** Appends a track to a playlist. */
    void addToPlaylist (int playlistId, int trackId);

    int getNumTracks() const noexcept { return (int) tracks.size(); }

    /** The whole file. */
    juce::MemoryBlock build() const;

    /** Where rekordbox keeps artwork with this id: twenty to a folder. */
    static juce::String artworkPathFor (int artworkId, bool large = false);

private:
    struct Row
    {
        std::vector<juce::uint8> bytes;
        int footprint = 0;          ///< heap bytes the row takes, padding included
        bool hasIndexShift = false; ///< bytes 2 and 3 say which slot of its page it is in
    };

    int findOrAdd (std::map<juce::String, int>& ids, std::vector<Row>& rows, const juce::String& name,
                   const std::function<Row (int)>& makeRow);

    juce::String creationDate;

    std::vector<Row> tracks, genres, artists, albums, labels, keys, artwork, playlistTree, playlistEntries;
    std::map<juce::String, int> genreIds, artistIds, labelIds, keyIds;
    std::map<std::pair<juce::String, int>, int> albumIds;
    std::map<int, int> nextSortOrder;   ///< parent id to the next child's place
    std::map<int, int> nextEntry;       ///< playlist id to the next entry's number
    int numPlaylists = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeviceDatabase)
};

} // namespace opendj::pioneer
