/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "library/CollectionImport.h"

namespace opendj
{

/** Reads a Serato library: the _Serato_ folder it keeps in the Music folder,
    and one on every other disk with music on it.

    Tags, colours and comments are in its database and playlists are its
    crates. Hot cues, their names and beat grids are not in that folder at all:
    Serato keeps them inside the music files, where they are read out of MP3 and
    FLAC. A saved loop has no counterpart here and is left out.

    None of this is documented by Serato. The layout is as the Mixxx project has
    worked it out.
*/
class SeratoImport
{
public:
    /** From the _Serato_ folder, or the one it is in. */
    static ImportedCollection read (const juce::File& folder);

    /** Cues, their names, the grid and the colour a file carries, put in a
        track. Anything the file does not have is left as it was. */
    static void readMarkers (const juce::File& file, ImportedTrack& track);

    /** The two blocks those are in. Public to be tested. */
    static void readMarkers2 (const juce::MemoryBlock& block, ImportedTrack& track);
    static void readBeatGrid (const juce::MemoryBlock& block, ImportedTrack& track);
};

} // namespace opendj
