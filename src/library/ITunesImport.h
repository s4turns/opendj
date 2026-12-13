/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "library/CollectionImport.h"

namespace opendj
{

/** Reads the library that iTunes keeps, and Music writes with File > Library >
    Export Library, as "iTunes Music Library.xml" or any other name.

    It has tags, ratings, comments and playlists. It has no cues or beat grids,
    and its tempos are typed in by hand or not at all, so the analyser still
    does its work on every track. Smart playlists come in as what was in them
    at the time. Podcasts, films and songs that are only in the cloud do not.
*/
class ITunesImport
{
public:
    static ImportedCollection parse (const juce::String& xml);
    static ImportedCollection read (const juce::File& xmlFile);
};

} // namespace opendj
