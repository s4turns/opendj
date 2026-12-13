/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/TagContainers.h"

#include <algorithm>
#include <cstring>

namespace opendj
{

namespace
{
    using Byte = unsigned char;

    // A tag bigger than this is either broken or not one.
    constexpr int mostTagBytes = 64 * 1024 * 1024;

    constexpr int frontCover = 3;

    const Byte* bytesOf (const juce::MemoryBlock& block) { return static_cast<const Byte*> (block.getData()); }

    int syncsafe (const Byte* b) noexcept
    {
        return ((b[0] & 0x7f) << 21) | ((b[1] & 0x7f) << 14) | ((b[2] & 0x7f) << 7) | (b[3] & 0x7f);
    }

    juce::uint32 bigEndian (const Byte* b) noexcept
    {
        return ((juce::uint32) b[0] << 24) | ((juce::uint32) b[1] << 16) | ((juce::uint32) b[2] << 8) | b[3];
    }

    juce::uint32 littleEndian (const Byte* b) noexcept
    {
        return ((juce::uint32) b[3] << 24) | ((juce::uint32) b[2] << 16) | ((juce::uint32) b[1] << 8) | b[0];
    }

    void writeSyncsafe (juce::OutputStream& out, int value)
    {
        for (const auto shift : { 21, 14, 7, 0 })
            out.writeByte ((char) ((value >> shift) & 0x7f));
    }

    juce::MemoryBlock withoutUnsync (const Byte* data, size_t size)
    {
        juce::MemoryOutputStream out;

        for (size_t i = 0; i < size; ++i)
        {
            out.writeByte ((char) data[i]);

            if (data[i] == 0xff && i + 1 < size && data[i + 1] == 0)
                ++i;
        }

        return out.getMemoryBlock();
    }

    bool isLatin1 (const juce::String& text)
    {
        for (auto c : text)
            if (c > 0xff)
                return false;

        return true;
    }

    /** The byte that names an encoding, for text in a tag of this version. */
    char encodingFor (const juce::String& text, int major)
    {
        return major >= 4 ? (char) 3 : isLatin1 (text) ? (char) 0 : (char) 1;
    }

    void writeText (juce::OutputStream& out, const juce::String& text, char encoding)
    {
        if (encoding == 3)
        {
            out.write (text.toRawUTF8(), text.getNumBytesAsUTF8());
        }
        else if (encoding == 0)
        {
            for (auto c : text)
                out.writeByte ((char) (Byte) c);
        }
        else
        {
            out.writeByte ((char) 0xff);
            out.writeByte ((char) 0xfe);

            const auto utf16 = text.toUTF16();

            for (auto* unit = utf16.getAddress(); *unit != 0; ++unit)
                out.writeShort ((short) *unit);
        }
    }

    /** Past the text that starts here and the null or nulls ending it. */
    size_t skipText (const Byte* data, size_t size, size_t position, Byte encoding)
    {
        const size_t width = encoding == 1 || encoding == 2 ? 2 : 1;

        for (; position + width <= size; position += width)
            if (data[position] == 0 && (width == 1 || data[position + 1] == 0))
                return position + width;

        return size;
    }

    juce::String latin1 (const Byte* data, size_t size)
    {
        juce::String text;

        for (size_t i = 0; i < size && data[i] != 0; ++i)
            text << juce::String::charToString ((juce::juce_wchar) data[i]);

        return text;
    }

    /** What kind of picture an APIC frame holds, or -1. */
    int readPicture (const juce::MemoryBlock& body, TagPicture& picture)
    {
        const auto* data = bytesOf (body);
        const auto size = body.getSize();

        if (size < 4)
            return -1;

        const auto afterType = skipText (data, size, 1, 0);

        if (afterType + 1 >= size)
            return -1;

        const auto kind = (int) data[afterType];
        const auto start = skipText (data, size, afterType + 1, data[0]);

        if (start >= size)
            return -1;

        picture.mimeType = latin1 (data + 1, size - 1);
        picture.data.replaceAll (data + start, size - start);
        return kind;
    }

    /** Whether a COMM frame is the comment, rather than one of the named ones
        other software keeps things in. */
    bool isPlainComment (const juce::MemoryBlock& body)
    {
        const auto* data = bytesOf (body);
        const auto size = body.getSize();

        if (size < 5)
            return true;

        if (data[0] == 0 || data[0] == 3)
            return data[4] == 0;

        auto i = (size_t) 4;

        if (size >= 6 && ((data[4] == 0xff && data[5] == 0xfe) || (data[4] == 0xfe && data[5] == 0xff)))
            i = 6;

        return i + 1 < size && data[i] == 0 && data[i + 1] == 0;
    }
}

//==============================================================================

juce::String TagPicture::mimeTypeOf (const juce::MemoryBlock& image)
{
    const auto* data = bytesOf (image);

    if (image.getSize() >= 3 && data[0] == 0xff && data[1] == 0xd8 && data[2] == 0xff)
        return "image/jpeg";

    if (image.getSize() >= 8 && std::memcmp (data, "\x89PNG", 4) == 0)
        return "image/png";

    return {};
}

//==============================================================================
// ID3
//==============================================================================

std::optional<Id3Tag> Id3Tag::read (juce::InputStream& stream)
{
    Byte header[10];

    if (stream.read (header, 10) != 10 || std::memcmp (header, "ID3", 3) != 0)
        return std::nullopt;

    const auto flags = header[5];
    const auto size = syncsafe (header + 6);

    Id3Tag tag;
    tag.major = header[3];
    tag.length = 10 + size + ((flags & 0x10) != 0 ? 10 : 0);

    if (tag.major < 3 || tag.major > 4 || size > mostTagBytes)
    {
        tag.complete = false;
        return tag;
    }

    juce::MemoryBlock body;

    if (stream.readIntoMemoryBlock (body, size) != (size_t) size)
    {
        tag.complete = false;
        return tag;
    }

    // 2.3 does this to the whole tag, 2.4 to each frame that says so.
    if ((flags & 0x80) != 0 && tag.major == 3)
        body = withoutUnsync (bytesOf (body), body.getSize());

    const auto* data = bytesOf (body);
    const auto end = body.getSize();
    size_t position = 0;

    if ((flags & 0x40) != 0)
    {
        // An extended header: a checksum and the like, which will not be true
        // of what is written back. It is left out.
        if (end < 4)
        {
            tag.complete = false;
            return tag;
        }

        position = tag.major == 4 ? (size_t) syncsafe (data) : (size_t) bigEndian (data) + 4;
    }

    while (position + 10 <= end && data[position] != 0)
    {
        for (int i = 0; i < 4; ++i)
            if (! ((data[position + (size_t) i] >= 'A' && data[position + (size_t) i] <= 'Z')
                   || (data[position + (size_t) i] >= '0' && data[position + (size_t) i] <= '9')))
                tag.complete = false;

        const auto frameSize = tag.major == 4 ? (size_t) syncsafe (data + position + 4)
                                              : (size_t) bigEndian (data + position + 4);

        // Some software writes 2.4 with the sizes of 2.3, which shows as a bit
        // no size of 2.4's has.
        if (tag.major == 4)
            for (size_t i = 4; i < 8; ++i)
                if ((data[position + i] & 0x80) != 0)
                    tag.complete = false;

        if (! tag.complete || frameSize > end - position - 10)
        {
            tag.complete = false;
            return tag;
        }

        Frame frame;
        frame.id = juce::String (juce::CharPointer_ASCII ((const char*) data + position), 4);
        frame.flags = (data[position + 8] << 8) | data[position + 9];
        frame.body.replaceAll (data + position + 10, frameSize);
        tag.frames.push_back (std::move (frame));

        position += 10 + frameSize;
    }

    // Padding is nothing but noughts. Anything else here has been lost track of.
    for (; position < end; ++position)
        if (data[position] != 0)
            tag.complete = false;

    return tag;
}

juce::MemoryBlock Id3Tag::contentsOf (const Frame& frame) const
{
    const auto* data = bytesOf (frame.body);
    auto size = frame.body.getSize();
    size_t skip = 0;

    if (major == 3)
    {
        if ((frame.flags & 0xc0) != 0)
            return {};

        skip = (frame.flags & 0x20) != 0 ? 1 : 0;
    }
    else
    {
        if ((frame.flags & 0x0c) != 0)
            return {};

        skip = ((frame.flags & 0x40) != 0 ? 1u : 0u) + ((frame.flags & 0x01) != 0 ? 4u : 0u);
    }

    if (skip > size)
        return {};

    if (major == 4 && (frame.flags & 0x02) != 0)
        return withoutUnsync (data + skip, size - skip);

    return juce::MemoryBlock (data + skip, size - skip);
}

void Id3Tag::setText (const juce::String& id, const juce::String& text)
{
    juce::MemoryOutputStream body;
    const auto encoding = encodingFor (text, major);
    body.writeByte (encoding);
    writeText (body, text, encoding);

    auto placed = text.isEmpty();

    for (auto frame = frames.begin(); frame != frames.end();)
    {
        if (frame->id != id)
        {
            ++frame;
        }
        else if (placed)
        {
            frame = frames.erase (frame);
        }
        else
        {
            *frame = { id, 0, body.getMemoryBlock() };
            placed = true;
            ++frame;
        }
    }

    if (! placed)
        frames.push_back ({ id, 0, body.getMemoryBlock() });
}

void Id3Tag::setComment (const juce::String& text)
{
    frames.erase (std::remove_if (frames.begin(), frames.end(), [this] (const Frame& frame)
                                  { return frame.id == "COMM" && isPlainComment (contentsOf (frame)); }),
                  frames.end());

    if (text.isEmpty())
        return;

    juce::MemoryOutputStream body;
    const auto encoding = encodingFor (text, major);
    body.writeByte (encoding);
    body.write ("eng", 3);
    writeText (body, {}, encoding);
    body.writeByte (0);

    if (encoding == 1)
        body.writeByte (0);

    writeText (body, text, encoding);
    frames.push_back ({ "COMM", 0, body.getMemoryBlock() });
}

std::optional<TagPicture> Id3Tag::getPicture() const
{
    std::optional<TagPicture> found;

    for (const auto& frame : frames)
    {
        if (frame.id != "APIC")
            continue;

        TagPicture picture;
        const auto kind = readPicture (contentsOf (frame), picture);

        if (kind == frontCover)
            return picture;

        if (kind >= 0 && ! found.has_value())
            found = std::move (picture);
    }

    return found;
}

void Id3Tag::setPicture (const TagPicture& picture)
{
    // Most software marks a cover as one, and some as nothing in particular.
    frames.erase (std::remove_if (frames.begin(), frames.end(), [this] (const Frame& frame)
                  {
                      TagPicture old;
                      const auto kind = frame.id == "APIC" ? readPicture (contentsOf (frame), old) : -1;
                      return kind == frontCover || kind == 0;
                  }),
                  frames.end());

    if (picture.data.isEmpty())
        return;

    juce::MemoryOutputStream body;
    body.writeByte (0);
    body.write (picture.mimeType.toRawUTF8(), picture.mimeType.getNumBytesAsUTF8() + 1);
    body.writeByte ((char) frontCover);
    body.writeByte (0);
    body.write (picture.data.getData(), picture.data.getSize());
    frames.push_back ({ "APIC", 0, body.getMemoryBlock() });
}

juce::MemoryBlock Id3Tag::getObject (const juce::String& description) const
{
    for (const auto& frame : frames)
    {
        if (frame.id != "GEOB")
            continue;

        const auto body = contentsOf (frame);
        const auto* data = bytesOf (body);
        const auto size = body.getSize();

        if (size < 4)
            continue;

        const auto fileName = skipText (data, size, 1, 0);
        const auto name = skipText (data, size, fileName, data[0]);
        const auto contents = skipText (data, size, name, data[0]);

        // The names looked for are plain ASCII, in which the two encodings of
        // one byte agree.
        if (contents <= size && (data[0] == 0 || data[0] == 3) && latin1 (data + name, contents - name) == description)
            return juce::MemoryBlock (data + contents, size - contents);
    }

    return {};
}

juce::MemoryBlock Id3Tag::toBytes (int padding) const
{
    juce::MemoryOutputStream body;

    for (const auto& frame : frames)
    {
        const auto size = (int) frame.body.getSize();

        body.write (frame.id.toRawUTF8(), 4);

        if (major == 4)
            writeSyncsafe (body, size);
        else
            body.writeIntBigEndian (size);

        body.writeShortBigEndian ((short) frame.flags);
        body.write (frame.body.getData(), frame.body.getSize());
    }

    body.writeRepeatedByte (0, (size_t) padding);

    juce::MemoryOutputStream out;
    out.write ("ID3", 3);
    out.writeByte ((char) major);
    out.writeByte (0);
    out.writeByte (0);
    writeSyncsafe (out, (int) body.getDataSize());
    out.write (body.getData(), body.getDataSize());
    return out.getMemoryBlock();
}

//==============================================================================
// FLAC
//==============================================================================

std::optional<VorbisComments> VorbisComments::parse (const juce::MemoryBlock& block)
{
    const auto* data = bytesOf (block);
    const auto size = block.getSize();
    size_t position = 0;

    const auto next = [&] (juce::String& text)
    {
        if (size - position < 4)
            return false;

        const auto length = (size_t) littleEndian (data + position);
        position += 4;

        if (length > size - position)
            return false;

        text = juce::String::fromUTF8 ((const char*) data + position, (int) length);
        position += length;
        return true;
    };

    VorbisComments comments;

    if (! next (comments.vendor) || size - position < 4)
        return std::nullopt;

    const auto count = littleEndian (data + position);
    position += 4;

    for (juce::uint32 i = 0; i < count; ++i)
    {
        juce::String line;

        if (! next (line))
            return std::nullopt;

        comments.lines.add (line);
    }

    return comments;
}

juce::MemoryBlock VorbisComments::toBytes() const
{
    juce::MemoryOutputStream out;

    const auto write = [&out] (const juce::String& text)
    {
        out.writeInt ((int) text.getNumBytesAsUTF8());
        out.write (text.toRawUTF8(), text.getNumBytesAsUTF8());
    };

    write (vendor);
    out.writeInt (lines.size());

    for (const auto& line : lines)
        write (line);

    return out.getMemoryBlock();
}

juce::String VorbisComments::get (std::initializer_list<const char*> names) const
{
    for (const auto* name : names)
        for (const auto& line : lines)
            if (line.startsWithIgnoreCase (juce::String (name) + "="))
                return line.fromFirstOccurrenceOf ("=", false, false).trim();

    return {};
}

void VorbisComments::set (const juce::String& name, const juce::String& value)
{
    for (int i = lines.size(); --i >= 0;)
        if (lines[i].startsWithIgnoreCase (name + "="))
            lines.remove (i);

    if (value.isNotEmpty())
        lines.add (name + "=" + value);
}

std::optional<FlacMetadata> FlacMetadata::read (juce::InputStream& stream)
{
    char magic[4];

    if (stream.read (magic, 4) != 4 || std::memcmp (magic, "fLaC", 4) != 0)
        return std::nullopt;

    FlacMetadata metadata;
    metadata.length = 4;

    for (auto last = false; ! last;)
    {
        Byte header[4];

        if (stream.read (header, 4) != 4)
            return std::nullopt;

        last = (header[0] & 0x80) != 0;

        Block block;
        block.type = header[0] & 0x7f;
        const auto size = (header[1] << 16) | (header[2] << 8) | header[3];

        if (block.type == 127 || stream.readIntoMemoryBlock (block.data, size) != (size_t) size)
            return std::nullopt;

        metadata.length += 4 + size;
        metadata.blocks.push_back (std::move (block));
    }

    if (metadata.blocks.empty() || metadata.blocks.front().type != streamInfo)
        return std::nullopt;

    return metadata;
}

VorbisComments FlacMetadata::getComments() const
{
    for (const auto& block : blocks)
        if (block.type == vorbisComment)
            return VorbisComments::parse (block.data).value_or (VorbisComments());

    return {};
}

void FlacMetadata::setComments (const VorbisComments& comments)
{
    for (auto& block : blocks)
    {
        if (block.type == vorbisComment)
        {
            block.data = comments.toBytes();
            return;
        }
    }

    blocks.insert (blocks.begin() + 1, Block { vorbisComment, comments.toBytes() });
}

namespace
{
    std::optional<int> readFlacPicture (const juce::MemoryBlock& block, TagPicture& result)
    {
        const auto* data = bytesOf (block);
        const auto size = block.getSize();

        if (size < 32)
            return std::nullopt;

        const auto kind = (int) bigEndian (data);
        const auto typeLength = (size_t) bigEndian (data + 4);

        if (typeLength > size - 32)
            return std::nullopt;

        const auto descriptionLength = (size_t) bigEndian (data + 8 + typeLength);

        if (descriptionLength > size - 32 - typeLength)
            return std::nullopt;

        const auto position = 12 + typeLength + descriptionLength + 16;
        const auto length = (size_t) bigEndian (data + position);

        if (length > size - position - 4)
            return std::nullopt;

        result.mimeType = latin1 (data + 8, typeLength);
        result.data.replaceAll (data + position + 4, length);
        return kind;
    }
}

std::optional<TagPicture> FlacMetadata::getPicture() const
{
    std::optional<TagPicture> found;

    for (const auto& block : blocks)
    {
        TagPicture one;

        if (block.type != picture)
            continue;

        const auto kind = readFlacPicture (block.data, one);

        if (kind == frontCover)
            return one;

        if (kind.has_value() && ! found.has_value())
            found = std::move (one);
    }

    return found;
}

void FlacMetadata::setPicture (const TagPicture& newPicture)
{
    blocks.erase (std::remove_if (blocks.begin(), blocks.end(), [] (const Block& block)
                  {
                      TagPicture old;
                      const auto kind = block.type == picture ? readFlacPicture (block.data, old) : std::nullopt;
                      return kind == frontCover || kind == 0;
                  }),
                  blocks.end());

    if (newPicture.data.isEmpty())
        return;

    juce::MemoryOutputStream out;
    out.writeIntBigEndian (frontCover);
    out.writeIntBigEndian ((int) newPicture.mimeType.getNumBytesAsUTF8());
    out.write (newPicture.mimeType.toRawUTF8(), newPicture.mimeType.getNumBytesAsUTF8());
    out.writeIntBigEndian (0);

    // Width, height, depth and colours, nought being for not known.
    for (int i = 0; i < 4; ++i)
        out.writeIntBigEndian (0);

    out.writeIntBigEndian ((int) newPicture.data.getSize());
    out.write (newPicture.data.getData(), newPicture.data.getSize());
    blocks.push_back ({ picture, out.getMemoryBlock() });
}

juce::MemoryBlock FlacMetadata::toBytes (int paddingBytes) const
{
    juce::MemoryOutputStream out;
    out.write ("fLaC", 4);

    const auto write = [&out] (int type, const juce::MemoryBlock& data, bool last)
    {
        const auto size = (int) data.getSize();
        out.writeByte ((char) (type | (last ? 0x80 : 0)));
        out.writeByte ((char) (size >> 16));
        out.writeByte ((char) (size >> 8));
        out.writeByte ((char) size);
        out.write (data.getData(), data.getSize());
    };

    for (const auto& block : blocks)
        if (block.type != padding)
            write (block.type, block.data, false);

    write (padding, juce::MemoryBlock ((size_t) paddingBytes, true), true);
    return out.getMemoryBlock();
}

} // namespace opendj
