/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/CollectionImport.h"

namespace opendj
{

namespace
{
    juce::String plural (int count, const juce::String& noun)
    {
        return juce::String (count) + " " + noun + (count == 1 ? "" : "s");
    }

    /** The file by the name the library has for it. A Mac spells an accented
        letter two ways and takes either for the same file, but the library
        goes by the spelling, and would have the track twice. */
    juce::File asKnownHere (const Library& library, const juce::File& file)
    {
       #if JUCE_MAC
        const auto path = file.getFullPathName();

        if (const auto other = path.convertToPrecomposedUnicode();
            other != path && ! library.findTrack (file).has_value() && library.findTrack (juce::File (other)).has_value())
            return juce::File (other);
       #else
        juce::ignoreUnused (library);
       #endif

        return file;
    }
}

//==============================================================================

ImportSummary importCollection (Library& library, const ImportedCollection& collection)
{
    ImportSummary summary;
    summary.source = collection.source;

    for (auto track : collection.tracks)
    {
        track.file = asKnownHere (library, track.file);

        if (! track.file.existsAsFile())
        {
            ++summary.tracksMissing;
            continue;
        }

        // What the other program knows wins over what is here, field by field, but an
        // empty field there does not wipe one that is filled in here.
        auto record = library.findTrack (track.file).value_or (TrackRecord());
        const auto prefer = [] (juce::String& field, const juce::String& value)
        {
            if (value.isNotEmpty())
                field = value;
        };

        record.file = track.file;
        prefer (record.title, track.title);
        prefer (record.artist, track.artist);
        prefer (record.album, track.album);
        prefer (record.genre, track.genre);
        prefer (record.key, track.key);
        record.fileSize = track.file.getSize();
        record.fileModified = track.file.getLastModificationTime().toMilliseconds();

        if (track.durationSeconds > 0.0)
            record.durationSeconds = track.durationSeconds;

        // A grid someone checked by ear there is trusted over a
        // detected one. Without one, the analysis here stays if the file is
        // unchanged and is redone if it is not.
        record.analysed = track.hasGrid;

        if (track.hasGrid)
        {
            record.bpm = track.bpm;
            record.firstBeatSeconds = track.firstBeatSeconds;
            record.tempoConfidence = 1.0f;
            ++summary.gridsImported;
        }

        if (library.upsertTrack (record) == 0)
            continue;

        library.setTrackDetails (track.file,
                                 track.rating > 0 ? track.rating : record.rating,
                                 track.colour != 0 ? track.colour : record.colour,
                                 track.comment.isNotEmpty() ? track.comment : record.comment);

        // Imported cues take their pads; pads left empty keep theirs.
        auto cues = library.getHotCues (track.file);
        auto changed = false;

        for (int slot = 0; slot < numHotCues; ++slot)
        {
            if (track.hotCues[(size_t) slot] >= 0.0)
            {
                cues[(size_t) slot] = track.hotCues[(size_t) slot];
                changed = true;
                ++summary.hotCuesImported;
            }
        }

        if (changed)
        {
            library.setHotCues (track.file, cues);

            // Names go in after the positions, since they are kept on the same
            // row. Plenty of cues are unnamed, so only set the ones that carry
            // a name.
            for (int slot = 0; slot < numHotCues; ++slot)
                if (track.hotCues[(size_t) slot] >= 0.0 && track.hotCueNames[(size_t) slot].isNotEmpty())
                    library.setHotCueName (track.file, slot, track.hotCues[(size_t) slot],
                                           track.hotCueNames[(size_t) slot]);
        }

        ++summary.tracksImported;
    }

    juce::StringArray taken;

    for (const auto& existing : library.getPlaylists())
        taken.add (existing.name);

    for (const auto& playlist : collection.playlists)
    {
        if (taken.contains (playlist.name, true))
        {
            summary.playlistsSkipped.add (playlist.name);
            continue;
        }

        const auto id = library.createPlaylist (playlist.name);

        if (id == 0)
        {
            summary.playlistsSkipped.add (playlist.name);
            continue;
        }

        std::vector<juce::File> files;

        for (const auto& file : playlist.files)
            files.push_back (asKnownHere (library, file));

        library.addToPlaylist (id, files);
        taken.add (playlist.name);
        ++summary.playlistsImported;
    }

    return summary;
}

juce::String ImportSummary::describe() const
{
    juce::String text;
    text << "Imported " << plural (tracksImported, "track") << ", with "
         << plural (gridsImported, "beat grid") << " and " << plural (hotCuesImported, "hot cue")
         << ", and " << plural (playlistsImported, "playlist") << ".";

    if (tracksMissing > 0)
        text << "\n\n" << plural (tracksMissing, "track") << (tracksMissing == 1 ? " is" : " are")
             << " not on this computer at the path " << source << " has, so "
             << (tracksMissing == 1 ? "it was" : "they were") << " left out.";

    if (! playlistsSkipped.isEmpty())
        text << "\n\nLeft alone, because OpenDJ already has a playlist by that name: "
             << playlistsSkipped.joinIntoString (", ") << ".";

    return text;
}

} // namespace opendj
