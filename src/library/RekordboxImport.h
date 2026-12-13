/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "library/CollectionImport.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace opendj
{

/** Reads the library rekordbox exports with File > Export Collection in xml
    format, and brings it into OpenDJ's.

    The XML is the one route into rekordbox that is documented and stable; the
    database it keeps for itself is encrypted. It carries tags, ratings,
    colours, comments, beat grids, hot cues and playlists, which is almost
    everything a DJ has put into a collection.

    Hot cues A to H land on pads 1 to 8. Memory cues have no counterpart here
    and are left out; a hot loop comes in as a cue at its start.
*/
class RekordboxImport
{
public:
    static ImportedCollection parse (const juce::String& xml);
    static ImportedCollection read (const juce::File& xmlFile);

    /** A file from a Location attribute: a file://localhost/ URL with its
        path percent-encoded, as UTF-8. */
    static juce::File fileFromLocation (const juce::String& location);
};

} // namespace opendj
