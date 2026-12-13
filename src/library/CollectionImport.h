/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "library/Library.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace opendj
{

/** One track as another program describes it. */
struct ImportedTrack
{
    juce::File file;

    juce::String title;
    juce::String artist;
    juce::String album;
    juce::String genre;
    juce::String key;           ///< in whichever notation it was written
    juce::String comment;

    double durationSeconds = 0.0;
    int rating = 0;             ///< 0 to 5 stars
    juce::uint32 colour = 0;    ///< ARGB, 0 for none

    /** Only a grid with one tempo throughout. OpenDJ's grid has a single
        tempo, and forcing a variable one onto it would put most beats in the
        wrong place, so such a track is left to the analyser instead. */
    bool hasGrid = false;
    double bpm = 0.0;
    double firstBeatSeconds = 0.0;   ///< a downbeat, as the analyser's is

    HotCues hotCues = noHotCues();
    HotCueNames hotCueNames = noHotCueNames();
};

struct ImportedPlaylist
{
    juce::String name;               ///< folders and all: "Techno / Peak time"
    std::vector<juce::File> files;   ///< in order, whether or not they exist here
};

struct ImportedCollection
{
    juce::String source;             ///< what it came out of, as a person would name it
    std::vector<ImportedTrack> tracks;
    std::vector<ImportedPlaylist> playlists;
    juce::String error;              ///< set when it was not what it was taken for
};

/** What an import did, for telling the user. */
struct ImportSummary
{
    juce::String source;
    int tracksImported = 0;
    int tracksMissing = 0;           ///< listed, but not at that path on this machine
    int gridsImported = 0;
    int hotCuesImported = 0;
    int playlistsImported = 0;
    juce::StringArray playlistsSkipped;   ///< names already taken in OpenDJ

    juce::String describe() const;
};

/** Brings a collection into the library. A field the other program has filled
    in wins over the one here, and one it has not does not wipe it. A playlist
    whose name is taken is left out. */
ImportSummary importCollection (Library& library, const ImportedCollection& collection);

} // namespace opendj
