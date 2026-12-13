/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "library/Library.h"

#include <juce_core/juce_core.h>

#include <optional>

namespace opendj
{

/** What to change in a file's tags. Anything not set is left as it is, and
    anything set to nothing is taken out. */
struct TagEdit
{
    std::optional<juce::String> title, artist, album, genre, key, comment;

    /** A JPEG or PNG, or empty to take the cover out. */
    std::optional<juce::MemoryBlock> cover;
};

/** Writes tags into music files.

    These are somebody's records, so it goes about it carefully. A whole new
    file is made beside the old one, read back and checked, and only then put in
    its place: a full disk or a crash leaves the old one as it was. The audio is
    copied to the byte, and so is every tag this does not know. A file with a
    tag it cannot follow to the end is left alone.
*/
class TagWriter
{
public:
    /** Whether tags can be put in this kind of file. MP3 and FLAC. */
    static bool canWrite (const juce::File& file);

    /** Saves edited tags in the library, and in the file too if asked and if it
        is of a kind that can be. Either both are changed or neither is. Reads
        and writes the whole file, so not on the message thread. */
    static juce::Result save (Library& library, const TrackRecord& edited, const TagEdit& edit, bool inFileToo);

    /** Where the new file is made. Not a name the library takes for music. */
    static juce::File workingFileFor (const juce::File& file);

    /** Makes the new file. The caller puts it in place of the old one with
        `working.replaceFileIn (file)`, or deletes it. */
    static juce::Result prepare (const juce::File& file, const TagEdit& edit, const juce::File& working);
};

} // namespace opendj
