/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/PioneerExport.h"

#include "analysis/KeyDetector.h"
#include "library/CoverArt.h"
#include "library/PioneerDatabase.h"
#include "ui/HotCueColours.h"
#include "ui/TrackColours.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <vector>

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#elif defined (__APPLE__)
 #include <sys/mount.h>
#else
 #include <sys/vfs.h>
#endif

namespace opendj::pioneer
{

juce::String ExportProgress::current() const
{
    std::lock_guard<std::mutex> guard (lock);
    return what;
}

void ExportProgress::setCurrent (const juce::String& text)
{
    std::lock_guard<std::mutex> guard (lock);
    what = text;
}

namespace
{
    const char* const databasePath = "PIONEER/rekordbox/export.pdb";
    constexpr int manifestFormat = 1;
    constexpr int componentLength = 48;

    juce::File onStick (const juce::File& stick, const juce::String& devicePath)
    {
        return stick.getChildFile (devicePath.trimCharactersAtStart ("/"));
    }

    /** A 64-bit FNV-1a digest, to tell whether something changed. Nothing here
        needs it to resist anyone. */
    juce::String digestOf (const void* data, size_t size)
    {
        juce::uint64 hash = 0xcbf29ce484222325ull;
        const auto* bytes = static_cast<const juce::uint8*> (data);

        for (size_t i = 0; i < size; ++i)
            hash = (hash ^ bytes[i]) * 0x100000001b3ull;

        return juce::String::toHexString ((juce::int64) hash).paddedLeft ('0', 16) + "-" + juce::String ((juce::int64) size);
    }

    juce::String digestOf (const juce::MemoryBlock& block)
    {
        return digestOf (block.getData(), block.getSize());
    }

    juce::String digestOf (const juce::File& file)
    {
        juce::MemoryBlock contents;
        return file.existsAsFile() && file.loadFileAsData (contents) ? digestOf (contents) : juce::String();
    }

    /** One name in a path, as FAT32 and the players can take it. */
    juce::String cleanComponent (const juce::String& text, const juce::String& otherwise)
    {
        juce::String clean;

        for (auto c : text.trim())
        {
            if (c < 0x20 || juce::String ("/\\:*?\"<>|").containsChar (c))
                clean << '_';
            else
                clean << juce::String::charToString (c);
        }

        clean = clean.substring (0, componentLength).trim();

        // Windows and FAT32 drop a trailing dot or space, which would make two
        // names one.
        while (clean.endsWithChar ('.') || clean.endsWithChar (' '))
            clean = clean.dropLastCharacters (1) + "_";

        return clean.isEmpty() ? otherwise : clean;
    }

    /** A folder, made if it is not there. Another thread making it at the same
        moment is no failure. */
    bool ensureFolder (const juce::File& folder)
    {
        return folder.createDirectory().wasOk() || folder.isDirectory();
    }

    juce::String today()
    {
        return juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
    }

    juce::String playersName (Players players)
    {
        return players == Players::newer ? "newer" : "any";
    }

    //==========================================================================
    /** A track as the export sees it, from the planning to its row. */
    struct Item
    {
        TrackRecord record;
        HotCues hotCues {};
        HotCueNames hotCueNames {};

        juce::String devicePath;        ///< where its audio goes
        juce::String analysisPath;      ///< ".../ANLZ0000", without an extension
        juce::String inputs;            ///< what the files on the stick were made from
        juce::String planned;           ///< what is done to the audio, as text

        bool reuse = false;             ///< the stick already has it, made from the same
        bool done = false;
        bool converted = false;
        juce::String problem;

        // What is on the stick.
        juce::int64 fileSize = 0;
        int sampleRate = 44100;
        int sampleDepth = 16;
        int bitrateKbps = 0;
        int durationSeconds = 0;
        FileType fileType = FileType::mp3;
        juce::int64 estimatedBytes = 0;
    };

    juce::var manifestEntryOf (const Item& item)
    {
        auto* entry = new juce::DynamicObject();
        entry->setProperty ("inputs", item.inputs);
        entry->setProperty ("audio", item.devicePath);
        entry->setProperty ("analysis", item.analysisPath);
        entry->setProperty ("size", item.fileSize);
        entry->setProperty ("sampleRate", item.sampleRate);
        entry->setProperty ("sampleDepth", item.sampleDepth);
        entry->setProperty ("bitrate", item.bitrateKbps);
        entry->setProperty ("duration", item.durationSeconds);
        entry->setProperty ("fileType", (int) item.fileType);
        return juce::var (entry);
    }

    juce::StringArray analysisFilesOf (const juce::String& analysisPath)
    {
        return { analysisPath + ".DAT", analysisPath + ".EXT", analysisPath + ".2EX" };
    }

    /** What the last export to this stick left, if it was OpenDJ's. */
    struct Manifest
    {
        bool present = false;
        juce::var json;
        std::map<juce::String, juce::var> tracks;       ///< by the library's path
        juce::StringArray files;                        ///< every file it wrote

        static Manifest read (const juce::File& stick)
        {
            Manifest manifest;
            const auto file = stick.getChildFile ("PIONEER").getChildFile (StickExport::manifestName);

            if (! file.existsAsFile())
                return manifest;

            manifest.json = juce::JSON::parse (file);

            if (! manifest.json.isObject())
                return manifest;

            manifest.present = true;

            if (auto* tracks = manifest.json["tracks"].getDynamicObject())
                for (const auto& property : tracks->getProperties())
                    manifest.tracks[property.name.toString()] = property.value;

            if (auto* files = manifest.json["files"].getArray())
                for (const auto& f : *files)
                    manifest.files.add (f.toString());

            return manifest;
        }
    };

    //==========================================================================
    juce::String inputsOf (const Item& item)
    {
        // Anything that changes what is written for a track: when none of it
        // has changed, the stick's copy is good.
        juce::String text;
        const auto& r = item.record;
        text << r.file.getFullPathName() << '|' << r.fileSize << '|' << r.fileModified << '|'
             << item.planned << '|' << item.devicePath << '|'
             << (r.analysed ? juce::String (r.bpm, 4) + "@" + juce::String (r.firstBeatSeconds, 5) : "-");

        for (size_t i = 0; i < item.hotCues.size(); ++i)
            text << '|' << juce::String (item.hotCues[i], 4) << ':' << item.hotCueNames[i];

        const auto utf8 = text.toUTF8();
        return digestOf (utf8.getAddress(), utf8.sizeInBytes());
    }

    /** Writes the stick's copy of an unconverted file through streams, which
        unlike a system copy brings no extended attributes, and so no "._" files
        on FAT32. */
    bool copyAudio (const juce::File& source, const juce::File& target, const std::atomic<bool>& stop)
    {
        target.deleteFile();
        juce::FileInputStream in (source);
        juce::FileOutputStream out (target);

        if (! in.openedOk() || ! out.openedOk())
            return false;

        constexpr int chunk = 1 << 20;
        juce::HeapBlock<char> buffer (chunk);

        for (;;)
        {
            if (stop.load (std::memory_order_relaxed))
            {
                out.flush();
                return false;
            }

            const auto read = in.read (buffer.get(), chunk);

            if (read <= 0)
                break;

            if (! out.write (buffer.get(), (size_t) read))
                return false;
        }

        out.flush();
        return out.getStatus().wasOk() && target.getSize() == source.getSize();
    }

    /** Decodes, copies or converts, and writes the analysis files of one track. */
    void exportTrack (Item& item, const juce::File& stick, Players players,
                      juce::AudioFormatManager& formats, const std::atomic<bool>& stop)
    {
        const auto& source = item.record.file;
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));

        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
        {
            item.problem = source.getFileName() + ": cannot be read";
            return;
        }

        const auto facts = factsOf (source, *reader);
        const auto plan = planFor (source, facts, players);
        const auto target = onStick (stick, item.devicePath);

        if (! ensureFolder (target.getParentDirectory()))
        {
            item.problem = source.getFileName() + ": cannot write to the stick";
            return;
        }

        EnvelopeBuilder builder (reader->sampleRate);
        juce::int64 frames = reader->lengthInSamples;
        auto ok = false;

        if (plan.convert)
        {
            ok = convertTo (target, *reader, plan, builder, frames, stop);
            item.converted = ok;
        }
        else
        {
            ok = copyAudio (source, target, stop) && envelopeOf (*reader, builder, stop);
        }

        if (! ok)
        {
            target.deleteFile();

            if (! stop.load())
                item.problem = source.getFileName() + ": " + (plan.convert ? "could not be converted" : "could not be copied");

            return;
        }

        // Where a player starts the file, from where OpenDJ does: the grid,
        // cues and waveform move with it.
        const auto delay = plan.convert ? 0.0 : playerDelaySeconds (source, reader->getFormatName());
        auto envelope = builder.finish();
        envelope.delayBy (juce::roundToInt (delay * Envelope::entriesPerSecond));

        const auto length = (double) reader->lengthInSamples / reader->sampleRate + delay;
        std::vector<Beat> beats;

        if (item.record.analysed && item.record.bpm > 0.0)
            beats = constantGrid (item.record.bpm, item.record.firstBeatSeconds + delay, length);

        std::vector<Cue> cues;

        for (int slot = 0; slot < (int) item.hotCues.size(); ++slot)
        {
            if (item.hotCues[(size_t) slot] < 0.0)
                continue;

            const auto colour = hotCueColour (slot);
            Cue cue;
            cue.hotCue = slot + 1;
            cue.seconds = item.hotCues[(size_t) slot] + delay;
            cue.name = item.hotCueNames[(size_t) slot];
            cues.push_back (withNearestColour (cue, colour.getRed(), colour.getGreen(), colour.getBlue()));
        }

        const auto files = makeAnalysisFiles (item.devicePath, envelope, beats, cues);
        const auto analysis = onStick (stick, item.analysisPath);

        if (! ensureFolder (analysis.getParentDirectory())
            || ! analysis.withFileExtension ("DAT").replaceWithData (files.dat.getData(), files.dat.getSize())
            || ! analysis.withFileExtension ("EXT").replaceWithData (files.ext.getData(), files.ext.getSize())
            || ! analysis.withFileExtension ("2EX").replaceWithData (files.twoEx.getData(), files.twoEx.getSize()))
        {
            item.problem = source.getFileName() + ": the analysis files could not be written";
            return;
        }

        item.fileSize = target.getSize();
        item.fileType = plan.fileType;
        item.sampleRate = juce::roundToInt (plan.convert ? plan.sampleRate : reader->sampleRate);

        const auto lossy = plan.fileType == FileType::mp3 || facts.kind == AudioFacts::Kind::aac;
        item.sampleDepth = plan.convert ? plan.bitsPerSample : lossy ? 16 : juce::jmax (16, (int) reader->bitsPerSample);

        const auto seconds = (double) frames / juce::jmax (1, item.sampleRate);
        item.durationSeconds = juce::roundToInt (seconds);

        const auto pcm = plan.fileType == FileType::wav || plan.fileType == FileType::aiff;
        const auto channels = juce::jlimit (1, 2, (int) reader->numChannels);
        item.bitrateKbps = pcm ? item.sampleRate * item.sampleDepth * channels / 1000
                               : seconds > 0.0 ? juce::roundToInt ((double) item.fileSize * 8.0 / seconds / 1000.0) : 0;
        item.done = true;
    }

    /** Pictures for the stick: 80 and 240 pixels square, as rekordbox writes them. */
    bool writeArtwork (const juce::MemoryBlock& picture, const juce::File& thumbnail, const juce::File& fullSize)
    {
        auto image = CoverArt::decode (picture, 1024);

        if (! image.isValid())
            return false;

        const auto side = juce::jmin (image.getWidth(), image.getHeight());
        image = image.getClippedImage ({ (image.getWidth() - side) / 2, (image.getHeight() - side) / 2, side, side });

        const auto write = [&] (const juce::File& file, int pixels)
        {
            juce::MemoryOutputStream jpeg;
            juce::JPEGImageFormat format;
            format.setQuality (0.9f);

            return format.writeImageToStream (image.rescaled (pixels, pixels, juce::Graphics::highResamplingQuality), jpeg)
                && file.getParentDirectory().createDirectory()
                && file.replaceWithData (jpeg.getData(), jpeg.getDataSize());
        };

        return write (thumbnail, 80) && write (fullSize, 240);
    }

    /** On a Mac, every file a program makes gets an attribute saying where it
        came from (com.apple.provenance), and FAT32, which has no attributes,
        gets a "._" file beside it to hold it. Players do not need them, and
        some list them as tracks, so the ones beside what OpenDJ wrote are
        taken away again. Anybody else's are left. */
    void removeAppleDoubles (const juce::File& stick, const juce::StringArray& written)
    {
       #if defined (__APPLE__)
        std::set<juce::String> done;

        for (const auto& path : written)
        {
            for (auto f = onStick (stick, path); f != stick && f.isAChildOf (stick); f = f.getParentDirectory())
            {
                if (! done.insert (f.getFullPathName()).second)
                    break;

                const auto companion = f.getSiblingFile ("._" + f.getFileName());

                if (companion.existsAsFile())
                    companion.deleteFile();
            }
        }
       #else
        juce::ignoreUnused (stick, written);
       #endif
    }

    /** Takes away directories left empty, up to but not including the top. */
    void removeEmptyParents (juce::File folder, const juce::File& top)
    {
        while (folder != top && folder.isAChildOf (top) && folder.isDirectory())
        {
            // What the Mac's Finder leaves does not keep a folder; anything
            // else does.
            const auto finderLeftIt = [] (const juce::File& f)
            {
                return f.existsAsFile() && (f.getFileName() == ".DS_Store" || f.getFileName().startsWith ("._"));
            };

            const auto children = folder.findChildFiles (juce::File::findFilesAndDirectories, false, "*", juce::File::FollowSymlinks::no);

            for (const auto& child : children)
                if (! finderLeftIt (child))
                    return;

            for (const auto& child : children)
                child.deleteFile();

            if (! folder.deleteFile())
                return;

            folder = folder.getParentDirectory();
        }
    }
}

//==============================================================================
juce::String StickExport::devicePathFor (const juce::String& artist, const juce::String& album,
                                         const juce::String& fileName)
{
    const juce::File name (juce::File::getCurrentWorkingDirectory().getChildFile (fileName));
    const auto stem = cleanComponent (name.getFileNameWithoutExtension(), "Track");
    const auto extension = name.getFileExtension().toLowerCase();

    return "/Contents/" + cleanComponent (artist, "UnknownArtist") + "/" + cleanComponent (album, "UnknownAlbum")
         + "/" + stem + extension;
}

juce::StringArray StickExport::playlistPath (const juce::String& name)
{
    juce::StringArray parts;
    parts.addTokens (name, "/", {});
    parts.trim();
    parts.removeEmptyStrings();

    if (parts.isEmpty())
        parts.add (name.trim().isEmpty() ? juce::String ("Playlist") : name.trim());

    return parts;
}

int StickExport::colourIdFor (juce::uint32 argb)
{
    if ((argb >> 24) == 0)
        return 0;

    // rekordbox's own eight, by its numbers.
    static const std::map<juce::String, int> byName
    {
        { "Pink", 1 }, { "Red", 2 }, { "Orange", 3 }, { "Yellow", 4 },
        { "Green", 5 }, { "Aqua", 6 }, { "Blue", 7 }, { "Purple", 8 }
    };

    for (const auto& colour : trackColours)
        if (colour.argb == argb)
            return byName.at (colour.name);

    // Imported colours go to the nearest hue of rekordbox's.
    static constexpr std::array<juce::uint32, 8> rekordbox
    {
        0xffff007f, 0xffff0000, 0xffffa500, 0xffffff00, 0xff00ff00, 0xff25fde9, 0xff0000ff, 0xff660099
    };

    const juce::Colour colour (argb);

    if (colour.getSaturation() < 0.15f)
        return 0;

    auto best = 0;
    auto bestDistance = 2.0f;

    for (int i = 0; i < (int) rekordbox.size(); ++i)
    {
        const auto difference = std::abs (juce::Colour (rekordbox[(size_t) i]).getHue() - colour.getHue());
        const auto distance = juce::jmin (difference, 1.0f - difference);

        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = i + 1;
        }
    }

    return best;
}

juce::String StickExport::refusalFor (const juce::File& stick)
{
    if (! stick.isDirectory())
        return "The stick cannot be found.";

    if (! stick.hasWriteAccess())
        return "The stick cannot be written to. It may be locked or read-only.";

    const auto pioneer = stick.getChildFile ("PIONEER");
    const auto rekordbox = pioneer.getChildFile ("rekordbox");
    const auto manifest = Manifest::read (stick);

    const auto rekordboxWasHere = rekordbox.getChildFile ("export.pdb").existsAsFile()
                               || rekordbox.getChildFile ("exportExt.pdb").existsAsFile()
                               || rekordbox.getChildFile ("exportLibrary.db").existsAsFile()
                               || pioneer.getChildFile ("Master").getChildFile ("master.db").existsAsFile();

    const juce::String advice = " OpenDJ will not overwrite it. Use another stick, or delete the PIONEER"
                                " folder on this one if that library is no longer needed.";

    if (! manifest.present)
        return rekordboxWasHere ? "This stick has a rekordbox library on it." + advice : juce::String();

    // Ours, unless rekordbox has written over it since.
    if (manifest.json["database"]["digest"].toString() != digestOf (stick.getChildFile (databasePath))
        || rekordbox.getChildFile ("exportExt.pdb").existsAsFile()
        || rekordbox.getChildFile ("exportLibrary.db").existsAsFile())
        return "rekordbox has exported to this stick since OpenDJ did." + advice;

    return {};
}

juce::String StickExport::formatNoteFor (const juce::File& stick)
{
    juce::String type;

   #if defined (_WIN32)
    wchar_t fileSystem[MAX_PATH + 1] {};
    auto root = stick.getFullPathName();

    if (! root.endsWithChar ('\\'))
        root << '\\';

    if (GetVolumeInformationW (root.toWideCharPointer(), nullptr, 0, nullptr, nullptr, nullptr, fileSystem, MAX_PATH))
        type = juce::String (fileSystem).toLowerCase();
   #elif defined (__APPLE__)
    struct statfs info {};

    if (statfs (stick.getFullPathName().toRawUTF8(), &info) == 0)
        type = juce::String (info.f_fstypename).toLowerCase();
   #else
    struct statfs info {};

    if (statfs (stick.getFullPathName().toRawUTF8(), &info) == 0)
        type = (juce::uint32) info.f_type == 0x4d44u ? "msdos"
             : (juce::uint32) info.f_type == 0x2011bab0u ? "exfat"
             : juce::String::toHexString ((juce::int64) info.f_type);
   #endif

    if (type.isEmpty() || type == "msdos" || type == "fat32" || type == "vfat")
        return {};

    if (type == "exfat")
        return "The stick is exFAT, which only the CDJ-3000, XDJ-XZ and XDJ-RX3 of the players"
               " that read this library can read. Format it as FAT32 for the rest.";

    const auto name = type == "hfs" ? juce::String ("Mac OS Extended")
                    : type == "ntfs" ? juce::String ("NTFS")
                    : type.toUpperCase();

    return "The stick is formatted as " + name + ", which Pioneer DJ players cannot read. Format it as FAT32 (MS-DOS) first.";
}

//==============================================================================
ExportResult StickExport::run (Library& library, const ExportOptions& options, ExportProgress& progress)
{
    ExportResult result;
    const auto& stick = options.stick;

    if (auto refusal = refusalFor (stick); refusal.isNotEmpty())
    {
        result.error = refusal;
        return result;
    }

    if (auto note = formatNoteFor (stick); note.isNotEmpty())
        result.warnings.add (note);

    progress.setCurrent ("Looking through the library");

    // The tracks and the playlists, in the order the stick will list them.
    std::vector<PlaylistInfo> playlists;
    std::vector<juce::File> order;
    std::set<juce::String> seen;

    const auto addFile = [&] (const juce::File& file)
    {
        if (seen.insert (file.getFullPathName()).second)
            order.push_back (file);
    };

    if (options.wholeLibrary)
    {
        LibraryQuery query;
        query.limit = std::numeric_limits<int>::max();

        for (const auto& record : library.query (query))
            addFile (record.file);

        playlists = library.getPlaylists();
    }
    else
    {
        for (const auto& playlist : library.getPlaylists())
            if (std::find (options.playlists.begin(), options.playlists.end(), playlist.id) != options.playlists.end())
                playlists.push_back (playlist);
    }

    std::map<juce::int64, std::vector<juce::File>> playlistFiles;

    for (const auto& playlist : playlists)
    {
        playlistFiles[playlist.id] = library.getPlaylistFiles (playlist.id);

        for (const auto& file : playlistFiles[playlist.id])
            addFile (file);
    }

    std::vector<Item> items;

    for (const auto& file : order)
    {
        if (! file.existsAsFile())
        {
            result.problems.add (file.getFileName() + ": the file is missing");
            continue;
        }

        Item item;

        if (auto record = library.findTrack (file))
        {
            item.record = *record;
        }
        else
        {
            item.record.file = file;
            item.record.title = file.getFileNameWithoutExtension();
            item.record.fileSize = file.getSize();
            item.record.fileModified = file.getLastModificationTime().toMilliseconds();
        }

        item.hotCues = library.getHotCues (file);
        item.hotCueNames = library.getHotCueNames (file);
        items.push_back (std::move (item));
    }

    if (items.empty())
    {
        result.error = result.problems.isEmpty() ? "There are no tracks to export." : "None of the tracks could be found.";
        return result;
    }

    // Where everything goes. A track keeps the place it had last time when
    // that is still free; a name another file already has gets a number.
    const auto manifest = Manifest::read (stick);
    std::set<juce::String> takenPaths;          // lower case: FAT32 ignores case
    std::set<juce::String> ownFiles;

    for (const auto& f : manifest.files)
        ownFiles.insert (f.toLowerCase());

    const auto take = [&] (const juce::String& path)
    {
        const auto key = path.toLowerCase();

        if (takenPaths.count (key) > 0)
            return false;

        // Somebody else's file, put there by hand.
        if (ownFiles.count (key) == 0 && onStick (stick, path).exists())
            return false;

        takenPaths.insert (key);
        return true;
    };

    std::vector<bool> placed (items.size(), false);

    for (size_t i = 0; i < items.size(); ++i)
    {
        auto& item = items[i];
        const auto previous = manifest.tracks.find (item.record.file.getFullPathName());

        if (previous == manifest.tracks.end())
            continue;

        const auto path = previous->second["audio"].toString();

        if (path.isNotEmpty() && take (path))
        {
            item.devicePath = path;
            placed[i] = true;
        }
    }

    juce::AudioFormatManager planningFormats;
    planningFormats.registerBasicFormats();

    for (size_t i = 0; i < items.size(); ++i)
    {
        auto& item = items[i];

        // The extension the stick's file will have, which a conversion changes.
        std::unique_ptr<juce::AudioFormatReader> reader (planningFormats.createReaderFor (item.record.file));

        if (reader == nullptr)
        {
            item.problem = item.record.file.getFileName() + ": cannot be read";
            continue;
        }

        const auto facts = factsOf (item.record.file, *reader);
        const auto plan = planFor (item.record.file, facts, options.players);
        const auto channels = juce::jlimit (1, 2, (int) reader->numChannels);
        item.planned = plan.convert ? "wav " + juce::String (plan.sampleRate) + " " + juce::String (plan.bitsPerSample) : "copy";

        item.estimatedBytes = plan.convert
            ? (juce::int64) ((double) reader->lengthInSamples * plan.sampleRate / reader->sampleRate) * channels * plan.bitsPerSample / 8 + 4096
            : item.record.file.getSize();

        const auto wanted = juce::File (item.record.file).withFileExtension (plan.extension).getFileName();

        if (placed[i] && item.devicePath.endsWithIgnoreCase (plan.extension))
            continue;

        if (placed[i])
            takenPaths.erase (item.devicePath.toLowerCase());

        const auto base = devicePathFor (item.record.artist, item.record.album, wanted);
        auto path = base;

        for (int n = 2; ! take (path); ++n)
            path = base.upToLastOccurrenceOf (".", false, false) + " (" + juce::String (n) + ")" + plan.extension;

        item.devicePath = path;
    }

    // The analysis folders, from the paths, as players work them out; two
    // tracks in the same folder are told apart by the file's number.
    std::map<juce::String, int> folderUse;

    for (auto& item : items)
    {
        if (item.devicePath.isEmpty())
            continue;

        const auto folder = "/PIONEER/USBANLZ/" + analysisFolderFor (item.devicePath);
        const auto number = folderUse[folder]++;
        item.analysisPath = folder + "/ANLZ" + juce::String (number).paddedLeft ('0', 4);
        item.inputs = inputsOf (item);

        const auto previous = manifest.tracks.find (item.record.file.getFullPathName());

        if (previous == manifest.tracks.end())
            continue;

        const auto& entry = previous->second;
        const auto audio = onStick (stick, item.devicePath);
        auto present = entry["inputs"].toString() == item.inputs
                    && entry["audio"].toString() == item.devicePath
                    && entry["analysis"].toString() == item.analysisPath
                    && audio.existsAsFile() && audio.getSize() == (juce::int64) entry["size"];

        for (const auto& f : analysisFilesOf (item.analysisPath))
            present = present && onStick (stick, f).existsAsFile();

        if (present)
        {
            item.reuse = item.done = true;
            item.fileSize = (juce::int64) entry["size"];
            item.sampleRate = (int) entry["sampleRate"];
            item.sampleDepth = (int) entry["sampleDepth"];
            item.bitrateKbps = (int) entry["bitrate"];
            item.durationSeconds = (int) entry["duration"];
            item.fileType = (FileType) (int) entry["fileType"];
        }
    }

    // Room for it: what will be written, against what is free and what the
    // last export's files that are going will give back.
    {
        juce::int64 needed = 0;
        std::set<juce::String> kept;

        for (const auto& item : items)
        {
            if (! item.reuse && item.problem.isEmpty())
                needed += item.estimatedBytes + 3 * 64 * 1024;
            else if (item.reuse)
                kept.insert (item.devicePath.toLowerCase());
        }

        juce::int64 freed = 0;

        for (const auto& f : manifest.files)
            if (kept.count (f.toLowerCase()) == 0)
                freed += onStick (stick, f).getSize();

        const auto available = stick.getBytesFreeOnVolume() + freed;

        if (needed > available - 4 * 1024 * 1024)
        {
            result.error = "The stick is too small: this needs " + juce::File::descriptionOfSizeInBytes (needed)
                         + " and there is " + juce::File::descriptionOfSizeInBytes (juce::jmax ((juce::int64) 0, available)) + ".";
            return result;
        }
    }

    // The audio and analysis, on as many threads as make sense for a stick.
    // Their folders are made first, here, so the threads never race to make
    // the same one.
    for (const auto& item : items)
    {
        if (item.reuse || item.problem.isNotEmpty())
            continue;

        if (! ensureFolder (onStick (stick, item.devicePath).getParentDirectory())
            || ! ensureFolder (onStick (stick, item.analysisPath).getParentDirectory()))
        {
            result.error = "The stick cannot be written to.";
            return result;
        }
    }

    {
        int toDo = 0;

        for (const auto& item : items)
            toDo += item.reuse || item.problem.isNotEmpty() ? 0 : 1;

        progress.total = toDo;
        progress.done = 0;

        const auto threads = juce::jlimit (1, 4, juce::SystemStats::getNumCpus() - 1);
        juce::ThreadPool pool (juce::ThreadPoolOptions{}.withThreadName ("Stick export")
                                                         .withNumberOfThreads (threads)
                                                         .withDesiredThreadPriority (juce::Thread::Priority::low));

        for (auto& item : items)
        {
            if (item.reuse || item.problem.isNotEmpty())
                continue;

            pool.addJob ([&item, &stick, &options, &progress]
            {
                if (progress.stop.load())
                    return;

                progress.setCurrent (item.record.title.isNotEmpty() ? item.record.title : item.record.file.getFileName());

                juce::AudioFormatManager formats;
                formats.registerBasicFormats();
                exportTrack (item, stick, options.players, formats, progress.stop);
                ++progress.done;
            });
        }

        while (pool.getNumJobs() > 0)
            juce::Thread::sleep (50);
    }

    const auto stopped = progress.stop.load();

    // Folders made for tracks that did not get there.
    for (const auto& item : items)
    {
        if (item.done || item.devicePath.isEmpty() || item.analysisPath.isEmpty())
            continue;

        removeEmptyParents (onStick (stick, item.devicePath).getParentDirectory(), stick);
        removeEmptyParents (onStick (stick, item.analysisPath).getParentDirectory(), stick);
    }
    progress.setCurrent ("Writing the library");

    // The database, and the pictures it points to.
    DeviceDatabase database (today());
    std::map<juce::String, int> trackIds;               // by the library's path
    std::map<juce::String, int> artworkIds;             // by the picture's digest
    juce::StringArray written;

    for (auto& item : items)
    {
        if (item.problem.isNotEmpty())
        {
            result.problems.add (item.problem);
            continue;
        }

        if (! item.done)
            continue;

        const auto& r = item.record;

        TrackRow row;
        row.id = database.getNumTracks() + 1;
        row.artistId = database.artist (r.artist);
        row.albumId = database.album (r.album, row.artistId);
        row.genreId = database.genre (r.genre);
        row.keyId = database.key (MusicalKey::fromString (r.key).toString());
        row.colourId = colourIdFor (r.colour);
        row.rating = juce::jlimit (0, 5, r.rating);
        row.sampleRate = item.sampleRate;
        row.sampleDepth = item.sampleDepth;
        row.bitrateKbps = item.bitrateKbps;
        row.fileSize = item.fileSize;
        row.tempoHundredths = r.analysed ? juce::roundToInt (r.bpm * 100.0) : 0;
        row.durationSeconds = item.durationSeconds;
        row.fileType = item.fileType;
        row.title = r.title.isNotEmpty() ? r.title : r.file.getFileNameWithoutExtension();
        row.comment = r.comment;
        row.filePath = item.devicePath;
        row.analysisPath = item.analysisPath + ".DAT";
        row.dateAdded = r.addedAt > 0 ? juce::Time (r.addedAt).formatted ("%Y-%m-%d") : today();
        row.analysisDate = today();

        const auto picture = CoverArt::find (r.file);

        if (picture.getSize() > 0)
        {
            const auto key = digestOf (picture);

            if (auto found = artworkIds.find (key); found != artworkIds.end())
            {
                row.artworkId = found->second;
            }
            else
            {
                const auto id = database.nextArtworkId();
                const auto thumbnail = DeviceDatabase::artworkPathFor (id, false);
                const auto fullSize = DeviceDatabase::artworkPathFor (id, true);

                if (writeArtwork (picture, onStick (stick, thumbnail), onStick (stick, fullSize)))
                {
                    row.artworkId = database.addArtwork (thumbnail);
                    artworkIds[key] = row.artworkId;
                    written.add (thumbnail);
                    written.add (fullSize);
                }
            }
        }

        database.addTrack (row);
        trackIds[r.file.getFullPathName()] = row.id;

        written.add (item.devicePath);
        written.addArray (analysisFilesOf (item.analysisPath));

        ++result.tracks;
        result.converted += item.converted ? 1 : 0;
        result.reused += item.reuse ? 1 : 0;
    }

    // The playlists, with "Folder / Playlist" names as folders.
    {
        std::map<juce::String, int> folders;

        for (const auto& playlist : playlists)
        {
            const auto path = playlistPath (playlist.name);
            auto parent = 0;
            juce::String folderKey;

            for (int i = 0; i < path.size() - 1; ++i)
            {
                folderKey << path[i] << '\n';

                if (auto found = folders.find (folderKey); found != folders.end())
                    parent = found->second;
                else
                    parent = folders[folderKey] = database.addPlaylist (parent, path[i], true);
            }

            const auto id = database.addPlaylist (parent, path[path.size() - 1], false);
            ++result.playlists;

            for (const auto& file : playlistFiles[playlist.id])
                if (auto found = trackIds.find (file.getFullPathName()); found != trackIds.end())
                    database.addToPlaylist (id, found->second);
        }
    }

    const auto databaseFile = stick.getChildFile (databasePath);
    const auto pdb = database.build();

    if (! databaseFile.getParentDirectory().createDirectory()
        || ! databaseFile.replaceWithData (pdb.getData(), pdb.getSize()))
    {
        result.error = "The library could not be written to the stick.";
        return result;
    }

    written.add ("/" + juce::String (databasePath));

    // What OpenDJ owns now; whatever it owned before and does not is removed.
    {
        auto* json = new juce::DynamicObject();
        json->setProperty ("format", manifestFormat);
        json->setProperty ("writtenBy", "OpenDJ");
        json->setProperty ("date", juce::Time::getCurrentTime().toISO8601 (true));
        json->setProperty ("players", playersName (options.players));

        auto* databaseEntry = new juce::DynamicObject();
        databaseEntry->setProperty ("digest", digestOf (pdb));
        json->setProperty ("database", juce::var (databaseEntry));

        auto* tracks = new juce::DynamicObject();

        for (const auto& item : items)
            if (item.done && item.problem.isEmpty())
                tracks->setProperty (item.record.file.getFullPathName(), manifestEntryOf (item));

        json->setProperty ("tracks", juce::var (tracks));

        juce::Array<juce::var> files;

        for (const auto& f : written)
            files.add (f);

        json->setProperty ("files", files);

        const auto manifestFile = stick.getChildFile ("PIONEER").getChildFile (manifestName);

        if (! manifestFile.replaceWithText (juce::JSON::toString (juce::var (json))))
        {
            result.error = "The list of OpenDJ's files could not be written to the stick.";
            return result;
        }
    }

    std::set<juce::String> keep;

    for (const auto& f : written)
        keep.insert (f.toLowerCase());

    for (const auto& f : manifest.files)
    {
        if (keep.count (f.toLowerCase()) > 0)
            continue;

        const auto file = onStick (stick, f);

        if (file.isAChildOf (stick) && file.existsAsFile())
        {
            file.deleteFile();
            file.getSiblingFile ("._" + file.getFileName()).deleteFile();
            removeEmptyParents (file.getParentDirectory(), stick);
        }
    }

    written.add ("/PIONEER/" + juce::String (manifestName));
    removeAppleDoubles (stick, written);

    if (stopped)
    {
        result.error = "Stopped. The stick has the " + juce::String (result.tracks) + " tracks done so far.";
        return result;
    }

    result.ok = true;
    return result;
}

} // namespace opendj::pioneer
