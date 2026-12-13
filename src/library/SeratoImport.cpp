/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/SeratoImport.h"

#include "library/TagContainers.h"

#include <cmath>
#include <cstring>
#include <functional>

namespace opendj
{

namespace
{
    using Byte = unsigned char;

    const char* const folderName = "_Serato_";

    juce::uint32 bigEndian (const Byte* b) noexcept
    {
        return ((juce::uint32) b[0] << 24) | ((juce::uint32) b[1] << 16) | ((juce::uint32) b[2] << 8) | b[3];
    }

    float bigEndianFloat (const Byte* b) noexcept
    {
        const auto bits = bigEndian (b);
        float value = 0.0f;
        std::memcpy (&value, &bits, sizeof (value));
        return value;
    }

    /** Goes through fields one after another: four letters, a size, and that
        many bytes. Stops at one that does not fit. */
    void forEachField (const Byte* data, size_t size,
                       const std::function<void (const juce::String& name, const Byte* data, size_t size)>& visit)
    {
        for (size_t position = 0; size - position >= 8;)
        {
            const auto length = (size_t) bigEndian (data + position + 4);

            if (length > size - position - 8)
                return;

            visit (juce::String (juce::CharPointer_ASCII ((const char*) data + position), 4), data + position + 8, length);
            position += 8 + length;
        }
    }

    juce::String utf16 (const Byte* data, size_t size)
    {
        juce::MemoryOutputStream native;

        for (size_t i = 0; i + 1 < size; i += 2)
        {
            const auto unit = (juce::uint16) ((data[i] << 8) | data[i + 1]);

            if (unit == 0)
                break;

            native.write (&unit, sizeof (unit));
        }

        const juce::uint16 end = 0;
        native.write (&end, sizeof (end));

        return juce::String (juce::CharPointer_UTF16 (static_cast<const juce::CharPointer_UTF16::CharType*> (native.getData())));
    }

    /** "04:31.52", and an hour in front for a set. */
    double secondsFrom (const juce::String& text)
    {
        auto seconds = 0.0;

        for (const auto& part : juce::StringArray::fromTokens (text, ":", {}))
            seconds = seconds * 60.0 + part.getDoubleValue();

        return seconds;
    }

    /** Serato writes down the colour in its picker and shows another one in its
        list. This is the one it shows. */
    juce::uint32 colourAsShown (juce::uint32 stored)
    {
        stored &= 0xffffffu;

        if (stored == 0xffffffu)
            return 0;

        if (stored == 0x999999u)
            return 0xff090909u;

        if (stored == 0)
            return 0xff333333u;

        return 0xff000000u | (stored < 0x666666u ? stored + 0x99999au : stored - 0x666666u);
    }

    /** Base 64 as Serato writes it: in lines, without the padding at the end,
        and at times without the last character either. */
    juce::MemoryBlock fromBase64 (const Byte* data, size_t size)
    {
        juce::MemoryOutputStream out;
        juce::uint32 bits = 0;
        auto count = 0;

        for (size_t i = 0; i < size && data[i] != 0 && data[i] != '='; ++i)
        {
            const auto c = data[i];
            const auto value = c >= 'A' && c <= 'Z' ? c - 'A'
                             : c >= 'a' && c <= 'z' ? c - 'a' + 26
                             : c >= '0' && c <= '9' ? c - '0' + 52
                             : c == '+' ? 62 : c == '/' ? 63 : -1;

            if (value < 0)
                continue;

            bits = (bits << 6) | (juce::uint32) value;
            count += 6;

            if (count >= 8)
            {
                count -= 8;
                out.writeByte ((char) (Byte) (bits >> count));
            }
        }

        return out.getMemoryBlock();
    }

    /** A FLAC file's copy of what an MP3 has as an object, with the object's
        heading still on it. */
    juce::MemoryBlock objectFromComment (const VorbisComments& comments, const char* comment, const juce::String& name)
    {
        const auto text = comments.get ({ comment });
        const auto block = fromBase64 (reinterpret_cast<const Byte*> (text.toRawUTF8()), text.getNumBytesAsUTF8());

        // "application/octet-stream", no file name, and the object's own.
        const auto heading = (size_t) 24 + 1 + 1 + name.getNumBytesAsUTF8() + 1;

        if (block.getSize() <= heading || std::memcmp (block.getData(), "application/octet-stream", 24) != 0
            || std::memcmp (static_cast<const char*> (block.getData()) + 26, name.toRawUTF8(), name.getNumBytesAsUTF8()) != 0)
            return {};

        return juce::MemoryBlock (static_cast<const char*> (block.getData()) + heading, block.getSize() - heading);
    }

    /** Where the paths in a library start: it has them without the disk. */
    juce::File diskOf (const juce::File& seratoFolder)
    {
        const auto path = seratoFolder.getFullPathName();

       #if JUCE_WINDOWS
        return juce::File (path.substring (0, 3));
       #else
        if (path.startsWith ("/Volumes/"))
            return juce::File ("/Volumes/" + path.substring (9).upToFirstOccurrenceOf ("/", false, false));

        return juce::File ("/");
       #endif
    }

    juce::File fileFrom (const juce::String& path, const juce::File& seratoFolder)
    {
        if (path.isEmpty())
            return {};

        const auto relative = path.trimCharactersAtStart ("/\\");
        const auto onDisk = diskOf (seratoFolder).getChildFile (relative);

        // A disk mounted somewhere else, as on Linux: beside the folder.
        if (! onDisk.existsAsFile())
            if (const auto beside = seratoFolder.getSiblingFile (relative); beside.existsAsFile())
                return beside;

        return onDisk;
    }
}

//==============================================================================

void SeratoImport::readMarkers2 (const juce::MemoryBlock& block, ImportedTrack& track)
{
    const auto* outer = static_cast<const Byte*> (block.getData());

    if (block.getSize() < 4 || outer[0] != 1 || outer[1] != 1)
        return;

    const auto decoded = fromBase64 (outer + 2, block.getSize() - 2);
    const auto* data = static_cast<const Byte*> (decoded.getData());
    const auto size = decoded.getSize();

    if (size < 2 || data[0] != 1 || data[1] != 1)
        return;

    for (size_t position = 2; position < size && data[position] != 0;)
    {
        const auto nameStart = position;

        while (position < size && data[position] != 0)
            ++position;

        const auto name = juce::String::fromUTF8 ((const char*) data + nameStart, (int) (position - nameStart));

        if (++position + 4 > size)
            return;

        const auto length = (size_t) bigEndian (data + position);
        position += 4;

        if (length > size - position)
            return;

        const auto* entry = data + position;
        position += length;

        if (name == "CUE" && length >= 13 && entry[1] < numHotCues)
        {
            const auto slot = (size_t) entry[1];
            auto end = (size_t) 12;

            while (end < length && entry[end] != 0)
                ++end;

            track.hotCues[slot] = bigEndian (entry + 2) / 1000.0;
            track.hotCueNames[slot] = juce::String::fromUTF8 ((const char*) entry + 12, (int) (end - 12));
        }
        else if (name == "COLOR" && length >= 4)
        {
            track.colour = colourAsShown (bigEndian (entry));
        }
    }
}

void SeratoImport::readBeatGrid (const juce::MemoryBlock& block, ImportedTrack& track)
{
    const auto* data = static_cast<const Byte*> (block.getData());
    const auto size = block.getSize();

    if (size < 6 || data[0] != 1 || data[1] != 0)
        return;

    const auto count = (size_t) bigEndian (data + 2);

    if (count == 0 || count > (size - 6) / 8)
        return;

    // The last marker has the tempo from there on. Each one before has the
    // number of beats to the next.
    const auto first = (double) bigEndianFloat (data + 6);
    const auto bpm = (double) bigEndianFloat (data + 6 + (count - 1) * 8 + 4);

    if (! std::isfinite (first) || ! std::isfinite (bpm) || first < 0.0 || bpm < 20.0 || bpm > 500.0)
        return;

    for (size_t i = 0; i + 1 < count; ++i)
    {
        const auto* marker = data + 6 + i * 8;
        const auto seconds = (double) bigEndianFloat (marker + 8) - (double) bigEndianFloat (marker);
        const auto here = seconds > 0.0 ? bigEndian (marker + 4) * 60.0 / seconds : 0.0;

        // One tempo all through, or it is left to the analyser.
        if (std::abs (here - bpm) > 0.02)
            return;
    }

    const auto bar = 4.0 * 60.0 / bpm;
    track.hasGrid = true;
    track.bpm = bpm;
    track.firstBeatSeconds = std::fmod (first, bar);
}

void SeratoImport::readMarkers (const juce::File& file, ImportedTrack& track)
{
    juce::FileInputStream in (file);

    if (! in.openedOk())
        return;

    if (file.hasFileExtension ("mp3"))
    {
        if (const auto tag = Id3Tag::read (in))
        {
            readMarkers2 (tag->getObject ("Serato Markers2"), track);
            readBeatGrid (tag->getObject ("Serato BeatGrid"), track);
        }
    }
    else if (file.hasFileExtension ("flac"))
    {
        if (const auto metadata = FlacMetadata::read (in))
        {
            const auto comments = metadata->getComments();
            readMarkers2 (objectFromComment (comments, "SERATO_MARKERS_V2", "Serato Markers2"), track);
            readBeatGrid (objectFromComment (comments, "SERATO_BEATGRID", "Serato BeatGrid"), track);
        }
    }
}

ImportedCollection SeratoImport::read (const juce::File& chosen)
{
    ImportedCollection collection;
    collection.source = "Serato";

    const auto folder = chosen.getFileName() == folderName ? chosen : chosen.getChildFile (folderName);
    juce::MemoryBlock database;

    if (! folder.getChildFile ("database V2").loadFileAsData (database))
    {
        collection.error = "There is no Serato library there. It is in a folder called _Serato_, "
                           "in your Music folder or on the disk your music is on.";
        return collection;
    }

    forEachField (static_cast<const Byte*> (database.getData()), database.getSize(),
                  [&] (const juce::String& name, const Byte* data, size_t size)
    {
        if (name != "otrk")
            return;

        ImportedTrack track;

        forEachField (data, size, [&] (const juce::String& field, const Byte* value, size_t length)
        {
            if (field == "pfil")      track.file = fileFrom (utf16 (value, length), folder);
            else if (field == "tsng") track.title = utf16 (value, length);
            else if (field == "tart") track.artist = utf16 (value, length);
            else if (field == "talb") track.album = utf16 (value, length);
            else if (field == "tgen") track.genre = utf16 (value, length);
            else if (field == "tkey") track.key = utf16 (value, length);
            else if (field == "tcom") track.comment = utf16 (value, length);
            else if (field == "tlen") track.durationSeconds = secondsFrom (utf16 (value, length));
            else if (field == "ulbl" && length == 4) track.colour = colourAsShown (bigEndian (value));
        });

        if (track.file == juce::File())
            return;

        readMarkers (track.file, track);
        collection.tracks.push_back (std::move (track));
    });

    if (collection.tracks.empty())
    {
        collection.error = "There are no tracks in that Serato library.";
        return collection;
    }

    auto crates = folder.getChildFile ("Subcrates").findChildFiles (juce::File::findFiles, false, "*.crate");
    crates.sort();

    for (const auto& crate : crates)
    {
        juce::MemoryBlock contents;

        if (! crate.loadFileAsData (contents))
            continue;

        // A crate inside another is "Outer%%Inner.crate".
        ImportedPlaylist playlist;
        playlist.name = crate.getFileNameWithoutExtension().replace ("%%", " / ");

        forEachField (static_cast<const Byte*> (contents.getData()), contents.getSize(),
                      [&] (const juce::String& name, const Byte* data, size_t size)
        {
            if (name != "otrk")
                return;

            forEachField (data, size, [&] (const juce::String& field, const Byte* value, size_t length)
            {
                if (field == "ptrk")
                    if (const auto file = fileFrom (utf16 (value, length), folder); file != juce::File())
                        playlist.files.push_back (file);
            });
        });

        // A crate with others in it and nothing of its own.
        if (! playlist.files.empty())
            collection.playlists.push_back (std::move (playlist));
    }

    return collection;
}

} // namespace opendj
