/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/TagWriter.h"

#include "library/TagContainers.h"
#include "library/TagReader.h"

#include <cstring>

#if ! JUCE_WINDOWS
 #include <sys/stat.h>
#endif

namespace opendj
{

namespace
{
    // Room for the next edit by software that can make use of it.
    constexpr int padding = 2048;

    constexpr juce::int64 id3v1Length = 128;

    void setField (char* field, int length, const juce::String& text)
    {
        std::memset (field, 0, (size_t) length);

        for (int i = 0; i < juce::jmin (length, text.length()); ++i)
            field[i] = text[i] <= 0xff ? (char) (unsigned char) text[i] : '?';
    }

    /** The old kind of tag at the end of an MP3, for the players that only know
        that one. Edited if it is there, and not added if it is not. */
    void editId3v1 (char* tag, const TagEdit& edit)
    {
        if (edit.title.has_value())   setField (tag + 3, 30, *edit.title);
        if (edit.artist.has_value())  setField (tag + 33, 30, *edit.artist);
        if (edit.album.has_value())   setField (tag + 63, 30, *edit.album);

        // The last two bytes of the comment may be a track number instead.
        if (edit.comment.has_value()) setField (tag + 97, tag[125] == 0 && tag[126] != 0 ? 28 : 30, *edit.comment);
    }

    juce::Result mp3Header (juce::FileInputStream& in, const TagEdit& edit, juce::MemoryBlock& header, juce::int64& audioStart)
    {
        const auto existing = Id3Tag::read (in);
        auto tag = existing.value_or (Id3Tag());

        // Most players look no further than the new kind of tag when there is
        // one, so a file that only had the old kind would seem to lose what
        // that says.
        if (! existing.has_value() && in.getTotalLength() >= id3v1Length)
        {
            juce::MemoryBlock old;
            TrackTags tags;
            in.setPosition (in.getTotalLength() - id3v1Length);
            in.readIntoMemoryBlock (old, (ssize_t) id3v1Length);

            if (TagReader::parseId3v1 (old.getData(), (int) old.getSize(), tags))
            {
                tag.setText ("TIT2", tags.title);
                tag.setText ("TPE1", tags.artist);
                tag.setText ("TALB", tags.album);

                const auto year = juce::String (static_cast<const char*> (old.getData()) + 93, 4);

                if (year.containsOnly ("0123456789"))
                    tag.setText ("TYER", year);
            }
        }

        if (! tag.complete)
            return juce::Result::fail (tag.major == 2 ? "Its tag is of an old kind (ID3v2.2) that OpenDJ does not write."
                                                      : "Its tag is damaged, or of a kind OpenDJ does not know.");

        if (tag.length > in.getTotalLength())
            return juce::Result::fail ("Its tag is damaged.");

        const auto text = [&tag] (const char* id, const std::optional<juce::String>& value)
        {
            if (value.has_value())
                tag.setText (id, value->trim());
        };

        text ("TIT2", edit.title);
        text ("TPE1", edit.artist);
        text ("TALB", edit.album);
        text ("TCON", edit.genre);
        text ("TKEY", edit.key);

        if (edit.comment.has_value())
            tag.setComment (edit.comment->trim());

        if (edit.cover.has_value())
            tag.setPicture ({ TagPicture::mimeTypeOf (*edit.cover), *edit.cover });

        header = tag.toBytes (padding);
        audioStart = tag.length;
        return juce::Result::ok();
    }

    juce::Result flacHeader (juce::FileInputStream& in, const TagEdit& edit, juce::MemoryBlock& header, juce::int64& audioStart)
    {
        auto metadata = FlacMetadata::read (in);

        if (! metadata.has_value())
            return juce::Result::fail ("It is not a FLAC file OpenDJ can follow.");

        auto hasComments = false;

        for (const auto& block : metadata->blocks)
        {
            if (block.type == FlacMetadata::vorbisComment)
            {
                hasComments = true;

                if (! VorbisComments::parse (block.data).has_value())
                    return juce::Result::fail ("Its tags are damaged.");
            }
        }

        auto comments = metadata->getComments();

        if (! hasComments)
            comments.vendor = "OpenDJ";

        const auto text = [&comments] (const char* name, const std::optional<juce::String>& value)
        {
            if (value.has_value())
                comments.set (name, value->trim());
        };

        text ("TITLE", edit.title);
        text ("ARTIST", edit.artist);
        text ("ALBUM", edit.album);
        text ("GENRE", edit.genre);
        text ("COMMENT", edit.comment);

        // Two names are in use for each of these, and both are read.
        if (edit.comment.has_value())
            comments.set ("DESCRIPTION", {});

        if (edit.key.has_value())
        {
            comments.set ("KEY", {});
            comments.set ("INITIALKEY", edit.key->trim());
        }

        metadata->setComments (comments);

        if (edit.cover.has_value())
            metadata->setPicture ({ TagPicture::mimeTypeOf (*edit.cover), *edit.cover });

        // A block's size has three bytes to be written in.
        for (const auto& block : metadata->blocks)
            if (block.data.getSize() > 0xffffff)
                return juce::Result::fail ("The cover is too big for a FLAC file.");

        header = metadata->toBytes (padding);
        audioStart = metadata->length;
        return juce::Result::ok();
    }
}

//==============================================================================

bool TagWriter::canWrite (const juce::File& file)
{
    return file.hasFileExtension ("mp3;flac");
}

juce::File TagWriter::workingFileFor (const juce::File& file)
{
    return file.getSiblingFile ("." + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()) + ".opendj-tags");
}

juce::Result TagWriter::save (Library& library, const TrackRecord& edited, const TagEdit& edit, bool inFileToo)
{
    if (! inFileToo || ! canWrite (edited.file))
        return library.setTags (edited);

    const auto target = edited.file.isSymbolicLink() ? edited.file.getLinkedTarget() : edited.file;
    const auto working = workingFileFor (target);

    auto result = prepare (target, edit, working);

    if (result.wasOk())
        result = library.setTags (edited, [&]
        {
            return working.replaceFileIn (target) ? juce::Result::ok()
                                                  : juce::Result::fail ("It could not be replaced. Something else may be using it.");
        });

    working.deleteFile();
    return result;
}

juce::Result TagWriter::prepare (const juce::File& file, const TagEdit& edit, const juce::File& working)
{
    if (! canWrite (file))
        return juce::Result::fail ("OpenDJ cannot write tags in this kind of file.");

    if (edit.cover.has_value() && ! edit.cover->isEmpty() && TagPicture::mimeTypeOf (*edit.cover).isEmpty())
        return juce::Result::fail ("The cover has to be a JPEG or PNG picture.");

    if (! file.hasWriteAccess())
        return juce::Result::fail ("The file may not be changed.");

    juce::FileInputStream in (file);

    if (! in.openedOk())
        return juce::Result::fail ("It could not be opened: " + in.getStatus().getErrorMessage());

    const auto isMp3 = file.hasFileExtension ("mp3");
    juce::MemoryBlock header;
    juce::int64 audioStart = 0;

    if (const auto result = isMp3 ? mp3Header (in, edit, header, audioStart)
                                  : flacHeader (in, edit, header, audioStart);
        result.failed())
        return result;

    // A copy to begin with, which takes whatever else the system keeps about a
    // file along: its permissions, and on a Mac its labels.
    if (! file.copyFileTo (working))
        return juce::Result::fail ("There is no room for it, or the folder cannot be written to.");

   #if ! JUCE_WINDOWS
    struct stat original;

    if (::stat (file.getFullPathName().toRawUTF8(), &original) == 0)
        ::chmod (working.getFullPathName().toRawUTF8(), original.st_mode & 07777);
   #endif

    const auto audioLength = in.getTotalLength() - audioStart;

    {
        juce::FileOutputStream out (working);

        if (! out.openedOk() || ! out.setPosition (0) || out.truncate().failed()
            || ! out.write (header.getData(), header.getSize()))
            return juce::Result::fail ("It could not be written.");

        in.setPosition (audioStart);

        juce::MemoryBlock tail;
        auto toCopy = audioLength;

        if (isMp3 && audioLength >= id3v1Length)
        {
            in.setPosition (in.getTotalLength() - id3v1Length);
            in.readIntoMemoryBlock (tail, (ssize_t) id3v1Length);

            if (tail.getSize() == (size_t) id3v1Length && std::memcmp (tail.getData(), "TAG", 3) == 0)
            {
                editId3v1 (static_cast<char*> (tail.getData()), edit);
                toCopy -= id3v1Length;
            }
            else
            {
                tail.reset();
            }

            in.setPosition (audioStart);
        }

        if (out.writeFromInputStream (in, toCopy) != toCopy
            || (! tail.isEmpty() && ! out.write (tail.getData(), tail.getSize())))
            return juce::Result::fail ("It could not be written. The disk may be full.");

        out.flush();

        if (out.getStatus().failed())
            return juce::Result::fail ("It could not be written: " + out.getStatus().getErrorMessage());
    }

    // Read back, before anything is replaced with it.
    juce::FileInputStream check (working);
    juce::int64 writtenStart = -1;

    if (check.openedOk())
    {
        if (isMp3)
        {
            if (const auto tag = Id3Tag::read (check); tag.has_value() && tag->complete)
                writtenStart = tag->length;
        }
        else if (const auto metadata = FlacMetadata::read (check))
        {
            writtenStart = metadata->length;
        }
    }

    if (writtenStart != (juce::int64) header.getSize() || check.getTotalLength() != writtenStart + audioLength)
        return juce::Result::fail ("It did not come out right, and has been left as it was.");

    return juce::Result::ok();
}

} // namespace opendj
