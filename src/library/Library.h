/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "analysis/AnalysisCache.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <mutex>
#include <optional>
#include <vector>

struct sqlite3;

namespace opendj
{

/** One row of the track table. */
struct TrackRecord
{
    juce::int64 id = 0;
    juce::File file;

    juce::String title;
    juce::String artist;
    juce::String album;
    juce::String genre;
    juce::String key;

    double durationSeconds = 0.0;
    double bpm = 0.0;
    double firstBeatSeconds = 0.0;
    float tempoConfidence = 0.0f;
    bool analysed = false;

    juce::int64 fileSize = 0;
    juce::int64 fileModified = 0;   ///< milliseconds since the epoch
    juce::int64 addedAt = 0;        ///< when it came into the library, also in milliseconds

    // What a person said about the track, rather than what the file or the
    // analyser did. Set with setTrackDetails(); upsertTrack() leaves them be.
    int rating = 0;                 ///< 0 to 5 stars, 0 unrated
    juce::uint32 colour = 0;        ///< ARGB, 0 for none
    juce::String comment;

    /** The title and so on were typed in here, and the file does not say the
        same: it is of a kind that cannot be written to. A scan leaves them. */
    bool tagsEdited = false;

    /** Title, or the file name when there is none. */
    juce::String displayTitle() const;
};

/** What to list and in what order. */
struct LibraryQuery
{
    enum class SortBy { title, artist, album, bpm, duration, added };

    juce::String search;           ///< matched against title, artist, album and path
    juce::File folder;             ///< limit to files under this folder, if set
    SortBy sortBy = SortBy::artist;
    bool ascending = true;
    int limit = 10000;
};

/** The track database: an SQLite file with the folders being watched, every
    track found in them, what their tags say, and what the analyser found.

    Every method takes the same lock, so it can be called from the message
    thread, the scanner and the engine's loader threads alike. None of them are
    the audio thread and none of them should be.
*/
/** A named, ordered list of tracks. */
struct PlaylistInfo
{
    juce::int64 id = 0;
    juce::String name;
    int numTracks = 0;
};

class Library final : public AnalysisCache
{
public:
    /** Bump this when the analyser changes enough that old results are wrong.
        Every track then quietly goes back into the queue.

        2: the analyser now detects key as well as tempo, so tracks analysed by
        version 1 have an empty key column that only a re-analysis will fill. */
    static constexpr int analysisVersion = 2;

    Library();
    ~Library() override;

    /** Where the database lives for this user. */
    static juce::File defaultFile();

    juce::Result open (const juce::File& databaseFile);
    void close();
    bool isOpen() const;

    /** Called after anything changes, from whichever thread changed it. */
    std::function<void()> onChanged;

    //==========================================================================
    // Folders
    //==========================================================================

    bool addFolder (const juce::File& folder);
    /** Stops watching a folder and drops its tracks from the library. A track
        that is also inside another watched folder stays. Playlists keep their
        entries, since they are stored by path. */
    bool removeFolder (const juce::File& folder);

    bool isWatched (const juce::File& folder) const;

    /** How many tracks removeFolder() would drop. */
    int countTracksOnlyIn (const juce::File& folder) const;

    std::vector<juce::File> getFolders() const;

    //==========================================================================
    // Tracks
    //==========================================================================

    std::optional<TrackRecord> findTrack (const juce::File& file) const;

    /** Inserts or updates by path. The tags and file stamps are always
        written; the analysis columns only when the record says analysed. A
        file whose size or date changed loses its analysis. */
    juce::int64 upsertTrack (const TrackRecord& record);

    /** Title, artist, album, genre and key as typed in by a person, for a track
        already in the library.

        `replaceFile`, if there is one, puts a file with the same tags in it in
        place of the old. It is called with the library locked, so that nobody
        sees the new file before its new size and date are down here too:
        anything that did would take it for another recording, and throw its
        analysis and its beat grid away. Nothing is changed if it fails. */
    juce::Result setTags (const TrackRecord& edited, const std::function<juce::Result()>& replaceFile = {});

    bool removeTrack (const juce::File& file);

    std::vector<TrackRecord> query (const LibraryQuery& query) const;

    /** Tracks the analyser has not yet seen with the current version. */
    std::vector<juce::File> tracksNeedingAnalysis (int limit) const;

    /** Takes a file out of the analysis queue for good, after it failed to decode. */
    void markUnreadable (const juce::File& file);

    int countTracks() const;
    int countAnalysed() const;

    /** Rating, colour and comment for a track already in the library. */
    bool setTrackDetails (const juce::File& file, int rating, juce::uint32 colour, const juce::String& comment);

    //==========================================================================
    // Hot cues
    //
    // By path, like playlists, so a rescan that drops and re-adds a file does
    // not lose them. They are kept when the file's tags change, since a cue is
    // a place in the audio and editing a title does not move it.
    //==========================================================================

    /** A track's integrated loudness in LUFS, 0 when it has not been measured.
        Separate from the record, like the hot cues, because a person can edit
        everything else about a track and nothing can edit this. */
    double getLoudness (const juce::File& file) const;
    bool setLoudness (const juce::File& file, double lufs);
    void storeLoudness (const juce::File& file, double lufs) override { setLoudness (file, lufs); }

    HotCues getHotCues (const juce::File& file) const;
    bool setHotCues (const juce::File& file, const HotCues& cues);

    HotCueNames getHotCueNames (const juce::File& file) override;
    void setHotCueName (const juce::File& file, int slot, double seconds, const juce::String& name) override;

    //==========================================================================
    // Playlists
    //
    // Kept by path rather than by track id, so a rescan that drops and
    // re-adds a file does not quietly empty the set list someone built.
    //==========================================================================

    /** Returns the new playlist's id, or 0 when the name is empty or taken. */
    juce::int64 createPlaylist (const juce::String& name);
    bool renamePlaylist (juce::int64 id, const juce::String& name);
    bool deletePlaylist (juce::int64 id);
    std::vector<PlaylistInfo> getPlaylists() const;

    /** The playlist's files in order. Files that no longer exist are still
        listed, since the disk may just be unplugged. */
    std::vector<juce::File> getPlaylistFiles (juce::int64 id) const;

    /** Appends to the end. */
    bool addToPlaylist (juce::int64 id, const std::vector<juce::File>& files);
    bool removeFromPlaylist (juce::int64 id, int position);

    /** Moves the entry at `from` so it ends up at `to`. */
    bool movePlaylistTrack (juce::int64 id, int from, int to);

    //==========================================================================
    // AnalysisCache
    //==========================================================================

    std::optional<KnownTrack> lookup (const juce::File& file) override;
    void store (const juce::File& file, const TrackAnalysis& analysis, double durationSeconds) override;
    void storeHotCues (const juce::File& file, const HotCues& cues) override;
    void storeBeatGrid (const juce::File& file, double bpm, double firstBeatSeconds) override;

private:
    class Statement;

    bool execute (const char* sql) const;
    std::vector<juce::File> readPlaylistFiles (juce::int64 id) const;
    bool writePlaylistFiles (juce::int64 id, const std::vector<juce::File>& files);
    juce::Result createSchema();
    bool addColumnIfMissing (const char* table, const char* column, const char* definition);
    HotCues readHotCues (const juce::File& file) const;
    HotCueNames readHotCueNames (const juce::File& file) const;
    static TrackRecord recordFromRow (Statement& statement);
    static bool isFileUnchanged (const TrackRecord& record, const juce::File& file);
    void changed();

    mutable std::mutex mutex;
    sqlite3* database = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Library)
};

} // namespace opendj
