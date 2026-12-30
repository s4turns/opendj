/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "library/Library.h"
#include "library/PioneerAudio.h"

#include <atomic>
#include <mutex>

namespace opendj::pioneer
{

/** What to put on a stick. */
struct ExportOptions
{
    juce::File stick;                       ///< the root of the volume
    Players players = Players::any;

    /** Everything, with every playlist; otherwise only these playlists and
        their tracks. */
    bool wholeLibrary = true;
    std::vector<juce::int64> playlists;
};

/** How far an export has got. Written by the export's threads and read by
    whoever shows it; the stop flag goes the other way. */
struct ExportProgress
{
    std::atomic<int> done { 0 };
    std::atomic<int> total { 0 };
    std::atomic<bool> stop { false };

    juce::String current() const;
    void setCurrent (const juce::String& what);

private:
    mutable std::mutex lock;
    juce::String what;
};

struct ExportResult
{
    bool ok = false;
    juce::String error;             ///< why nothing or not everything was written
    int tracks = 0;
    int converted = 0;
    int reused = 0;                 ///< unchanged since the last export to this stick
    int playlists = 0;
    juce::StringArray problems;     ///< tracks left out, and why
    juce::StringArray warnings;     ///< things worth knowing, like the stick's format
};

/** Writes a library to a USB stick the way rekordbox does, so Pioneer DJ
    players (CDJs and XDJs) can browse and play it with no computer: the audio
    under Contents, PIONEER/rekordbox/export.pdb with every track and playlist,
    and an analysis file of each track's beat grid, hot cues and waveforms
    under PIONEER/USBANLZ.

    OpenDJ owns only what it wrote. A manifest, PIONEER/opendj-export.json,
    lists it, so exporting again replaces OpenDJ's own files, keeps audio and
    analysis that have not changed, and deletes nothing else. A stick that
    rekordbox exported to is refused rather than overwritten.
*/
class StickExport
{
public:
    /** Why this stick cannot be written to, or empty if it can. */
    static juce::String refusalFor (const juce::File& stick);

    /** What a player would think of the stick's format: empty for FAT32, a
        note for exFAT, a warning for anything else. */
    static juce::String formatNoteFor (const juce::File& stick);

    /** Runs a whole export on the calling thread, which should not be the
        message thread; the analysis runs on threads of its own. */
    static ExportResult run (Library& library, const ExportOptions& options, ExportProgress& progress);

    // Exposed for the tests.

    /** "/Contents/Artist/Album/Title.mp3", with what FAT32 or a player cannot
        take in a name replaced. Not yet made unique. */
    static juce::String devicePathFor (const juce::String& artist, const juce::String& album,
                                       const juce::String& fileName);

    /** "Techno / Peak time" is the playlist "Peak time" in the folder "Techno". */
    static juce::StringArray playlistPath (const juce::String& name);

    /** rekordbox's colour, 1 for pink to 8 for purple, or 0, for a track colour. */
    static int colourIdFor (juce::uint32 argb);

    static constexpr const char* manifestName = "opendj-export.json";
};

} // namespace opendj::pioneer
