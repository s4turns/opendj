/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <optional>
#include <vector>

namespace opendj
{

/** A picture carried inside a music file. */
struct TagPicture
{
    juce::String mimeType;
    juce::MemoryBlock data;

    /** The type an image's first bytes give it away as, or nothing. */
    static juce::String mimeTypeOf (const juce::MemoryBlock& image);
};

/** An ID3v2 tag taken to pieces, to be put back together with some of them
    changed. What is in a frame this does not understand is kept to the byte:
    other software keeps cues and beat grids in there. */
struct Id3Tag
{
    struct Frame
    {
        juce::String id;            ///< four characters
        int flags = 0;
        juce::MemoryBlock body;     ///< as it is in the file
    };

    int major = 3;                  ///< 3 or 4; 2 is recognised, and not read
    std::vector<Frame> frames;
    juce::int64 length = 0;         ///< of the whole tag in the file, so where the audio starts

    /** False when not all of it could be made sense of. One of these must never
        be written back: what was not understood would be lost. */
    bool complete = true;

    /** Reads the tag a stream begins with. Nothing when it begins with none. */
    static std::optional<Id3Tag> read (juce::InputStream& stream);

    /** A frame's contents, with whatever was done to them undone. Empty for one
        that is compressed or encrypted. */
    juce::MemoryBlock contentsOf (const Frame& frame) const;

    /** Replaces a text frame, or removes it when the text is empty. */
    void setText (const juce::String& id, const juce::String& text);
    void setComment (const juce::String& text);

    /** The front cover, or failing that the first picture there is. */
    std::optional<TagPicture> getPicture() const;

    /** Replaces every front cover. An empty picture only removes them. */
    void setPicture (const TagPicture& picture);

    /** What another application keeps in a general object of this name. */
    juce::MemoryBlock getObject (const juce::String& description) const;

    juce::MemoryBlock toBytes (int padding) const;
};

/** The comments of a FLAC or Ogg file: lines of NAME=value. */
struct VorbisComments
{
    juce::String vendor;
    juce::StringArray lines;

    static std::optional<VorbisComments> parse (const juce::MemoryBlock& block);
    juce::MemoryBlock toBytes() const;

    /** The first value by any of these names. */
    juce::String get (std::initializer_list<const char*> names) const;

    /** Replaces every value by this name, or removes them when it is empty. */
    void set (const juce::String& name, const juce::String& value);
};

/** The blocks a FLAC file begins with. */
struct FlacMetadata
{
    enum BlockType { streamInfo = 0, padding = 1, vorbisComment = 4, picture = 6 };

    struct Block
    {
        int type = 0;
        juce::MemoryBlock data;
    };

    std::vector<Block> blocks;
    juce::int64 length = 0;         ///< where the audio starts

    static std::optional<FlacMetadata> read (juce::InputStream& stream);

    VorbisComments getComments() const;
    void setComments (const VorbisComments& comments);

    std::optional<TagPicture> getPicture() const;
    void setPicture (const TagPicture& picture);

    juce::MemoryBlock toBytes (int paddingBytes) const;
};

} // namespace opendj
