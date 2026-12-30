/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/PioneerDatabase.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace opendj::pioneer
{

namespace
{
    // The layout of export.pdb follows Deep Symmetry's analysis of the format
    // (djl-analysis.deepsymmetry.org), the Kaitai description in crate-digger,
    // and byte comparisons with exports rekordbox wrote, as published in the
    // test data of rekordcrate and the notes of cdj-media. Where those differ,
    // what rekordbox's own files hold wins.

    constexpr int pageHeaderSize = 0x28;
    constexpr int rowGroupSize = 16;
    constexpr int rowGroupBytes = 0x24;   // sixteen offsets and two flag words

    constexpr juce::uint8 dataPageFlags = 0x24;
    constexpr juce::uint8 indexPageFlags = 0x64;

    // The fixed tables, as rekordbox writes them in a fresh export: the eight
    // track colours, the browse columns, and two tables of eight-byte rows
    // that look like menu settings. Their rows are not library data, and are
    // copied rather than understood.
    // 8 rows, as rekordbox writes them in a fresh export
    const std::vector<std::vector<juce::uint8>> colourRows
    {
        { 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x0b, 0x50, 0x69, 0x6e, 0x6b, 0x00, 0x00, 0x00 },
        { 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x00, 0x00, 0x09, 0x52, 0x65, 0x64 },
        { 0x00, 0x00, 0x00, 0x00, 0x03, 0x03, 0x00, 0x00, 0x0f, 0x4f, 0x72, 0x61, 0x6e, 0x67, 0x65, 0x00 },
        { 0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x00, 0x00, 0x0f, 0x59, 0x65, 0x6c, 0x6c, 0x6f, 0x77, 0x00 },
        { 0x00, 0x00, 0x00, 0x00, 0x05, 0x05, 0x00, 0x00, 0x0d, 0x47, 0x72, 0x65, 0x65, 0x6e, 0x00, 0x00 },
        { 0x00, 0x00, 0x00, 0x00, 0x06, 0x06, 0x00, 0x00, 0x0b, 0x41, 0x71, 0x75, 0x61, 0x00, 0x00, 0x00 },
        { 0x00, 0x00, 0x00, 0x00, 0x07, 0x07, 0x00, 0x00, 0x0b, 0x42, 0x6c, 0x75, 0x65, 0x00, 0x00, 0x00 },
        { 0x00, 0x00, 0x00, 0x00, 0x08, 0x08, 0x00, 0x00, 0x0f, 0x50, 0x75, 0x72, 0x70, 0x6c, 0x65, 0x00 },
    };

    // 27 rows, as rekordbox writes them in a fresh export
    const std::vector<std::vector<juce::uint8>> columnRows
    {
        { 0x01, 0x00, 0x80, 0x00, 0x90, 0x12, 0x00, 0x00, 0xfa, 0xff, 0x47, 0x00, 0x45, 0x00, 0x4e, 0x00, 0x52, 0x00, 0x45, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x02, 0x00, 0x81, 0x00, 0x90, 0x14, 0x00, 0x00, 0xfa, 0xff, 0x41, 0x00, 0x52, 0x00, 0x54, 0x00, 0x49, 0x00, 0x53, 0x00, 0x54, 0x00, 0xfb, 0xff },
        { 0x03, 0x00, 0x82, 0x00, 0x90, 0x12, 0x00, 0x00, 0xfa, 0xff, 0x41, 0x00, 0x4c, 0x00, 0x42, 0x00, 0x55, 0x00, 0x4d, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x04, 0x00, 0x83, 0x00, 0x90, 0x12, 0x00, 0x00, 0xfa, 0xff, 0x54, 0x00, 0x52, 0x00, 0x41, 0x00, 0x43, 0x00, 0x4b, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x05, 0x00, 0x85, 0x00, 0x90, 0x0e, 0x00, 0x00, 0xfa, 0xff, 0x42, 0x00, 0x50, 0x00, 0x4d, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x06, 0x00, 0x86, 0x00, 0x90, 0x14, 0x00, 0x00, 0xfa, 0xff, 0x52, 0x00, 0x41, 0x00, 0x54, 0x00, 0x49, 0x00, 0x4e, 0x00, 0x47, 0x00, 0xfb, 0xff },
        { 0x07, 0x00, 0x87, 0x00, 0x90, 0x10, 0x00, 0x00, 0xfa, 0xff, 0x59, 0x00, 0x45, 0x00, 0x41, 0x00, 0x52, 0x00, 0xfb, 0xff },
        { 0x08, 0x00, 0x88, 0x00, 0x90, 0x16, 0x00, 0x00, 0xfa, 0xff, 0x52, 0x00, 0x45, 0x00, 0x4d, 0x00, 0x49, 0x00, 0x58, 0x00, 0x45, 0x00, 0x52, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x09, 0x00, 0x89, 0x00, 0x90, 0x12, 0x00, 0x00, 0xfa, 0xff, 0x4c, 0x00, 0x41, 0x00, 0x42, 0x00, 0x45, 0x00, 0x4c, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x0a, 0x00, 0x8a, 0x00, 0x90, 0x26, 0x00, 0x00, 0xfa, 0xff, 0x4f, 0x00, 0x52, 0x00, 0x49, 0x00, 0x47, 0x00, 0x49, 0x00, 0x4e, 0x00, 0x41, 0x00, 0x4c, 0x00, 0x20, 0x00, 0x41, 0x00, 0x52, 0x00, 0x54, 0x00, 0x49, 0x00, 0x53, 0x00, 0x54, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x0b, 0x00, 0x8b, 0x00, 0x90, 0x0e, 0x00, 0x00, 0xfa, 0xff, 0x4b, 0x00, 0x45, 0x00, 0x59, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x0c, 0x00, 0x8d, 0x00, 0x90, 0x0e, 0x00, 0x00, 0xfa, 0xff, 0x43, 0x00, 0x55, 0x00, 0x45, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x0d, 0x00, 0x8e, 0x00, 0x90, 0x12, 0x00, 0x00, 0xfa, 0xff, 0x43, 0x00, 0x4f, 0x00, 0x4c, 0x00, 0x4f, 0x00, 0x52, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x0e, 0x00, 0x92, 0x00, 0x90, 0x10, 0x00, 0x00, 0xfa, 0xff, 0x54, 0x00, 0x49, 0x00, 0x4d, 0x00, 0x45, 0x00, 0xfb, 0xff },
        { 0x0f, 0x00, 0x93, 0x00, 0x90, 0x16, 0x00, 0x00, 0xfa, 0xff, 0x42, 0x00, 0x49, 0x00, 0x54, 0x00, 0x52, 0x00, 0x41, 0x00, 0x54, 0x00, 0x45, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x10, 0x00, 0x94, 0x00, 0x90, 0x1a, 0x00, 0x00, 0xfa, 0xff, 0x46, 0x00, 0x49, 0x00, 0x4c, 0x00, 0x45, 0x00, 0x20, 0x00, 0x4e, 0x00, 0x41, 0x00, 0x4d, 0x00, 0x45, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x11, 0x00, 0x84, 0x00, 0x90, 0x18, 0x00, 0x00, 0xfa, 0xff, 0x50, 0x00, 0x4c, 0x00, 0x41, 0x00, 0x59, 0x00, 0x4c, 0x00, 0x49, 0x00, 0x53, 0x00, 0x54, 0x00, 0xfb, 0xff },
        { 0x12, 0x00, 0x98, 0x00, 0x90, 0x20, 0x00, 0x00, 0xfa, 0xff, 0x48, 0x00, 0x4f, 0x00, 0x54, 0x00, 0x20, 0x00, 0x43, 0x00, 0x55, 0x00, 0x45, 0x00, 0x20, 0x00, 0x42, 0x00, 0x41, 0x00, 0x4e, 0x00, 0x4b, 0x00, 0xfb, 0xff },
        { 0x13, 0x00, 0x95, 0x00, 0x90, 0x16, 0x00, 0x00, 0xfa, 0xff, 0x48, 0x00, 0x49, 0x00, 0x53, 0x00, 0x54, 0x00, 0x4f, 0x00, 0x52, 0x00, 0x59, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x14, 0x00, 0x91, 0x00, 0x90, 0x14, 0x00, 0x00, 0xfa, 0xff, 0x53, 0x00, 0x45, 0x00, 0x41, 0x00, 0x52, 0x00, 0x43, 0x00, 0x48, 0x00, 0xfb, 0xff },
        { 0x15, 0x00, 0x96, 0x00, 0x90, 0x18, 0x00, 0x00, 0xfa, 0xff, 0x43, 0x00, 0x4f, 0x00, 0x4d, 0x00, 0x4d, 0x00, 0x45, 0x00, 0x4e, 0x00, 0x54, 0x00, 0x53, 0x00, 0xfb, 0xff },
        { 0x16, 0x00, 0x8c, 0x00, 0x90, 0x1c, 0x00, 0x00, 0xfa, 0xff, 0x44, 0x00, 0x41, 0x00, 0x54, 0x00, 0x45, 0x00, 0x20, 0x00, 0x41, 0x00, 0x44, 0x00, 0x44, 0x00, 0x45, 0x00, 0x44, 0x00, 0xfb, 0xff },
        { 0x17, 0x00, 0x97, 0x00, 0x90, 0x22, 0x00, 0x00, 0xfa, 0xff, 0x44, 0x00, 0x4a, 0x00, 0x20, 0x00, 0x50, 0x00, 0x4c, 0x00, 0x41, 0x00, 0x59, 0x00, 0x20, 0x00, 0x43, 0x00, 0x4f, 0x00, 0x55, 0x00, 0x4e, 0x00, 0x54, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x18, 0x00, 0x90, 0x00, 0x90, 0x14, 0x00, 0x00, 0xfa, 0xff, 0x46, 0x00, 0x4f, 0x00, 0x4c, 0x00, 0x44, 0x00, 0x45, 0x00, 0x52, 0x00, 0xfb, 0xff },
        { 0x19, 0x00, 0xa1, 0x00, 0x90, 0x16, 0x00, 0x00, 0xfa, 0xff, 0x44, 0x00, 0x45, 0x00, 0x46, 0x00, 0x41, 0x00, 0x55, 0x00, 0x4c, 0x00, 0x54, 0x00, 0xfb, 0xff, 0x00, 0x00 },
        { 0x1a, 0x00, 0xa2, 0x00, 0x90, 0x18, 0x00, 0x00, 0xfa, 0xff, 0x41, 0x00, 0x4c, 0x00, 0x50, 0x00, 0x48, 0x00, 0x41, 0x00, 0x42, 0x00, 0x45, 0x00, 0x54, 0x00, 0xfb, 0xff },
        { 0x1b, 0x00, 0xaa, 0x00, 0x90, 0x18, 0x00, 0x00, 0xfa, 0xff, 0x4d, 0x00, 0x41, 0x00, 0x54, 0x00, 0x43, 0x00, 0x48, 0x00, 0x49, 0x00, 0x4e, 0x00, 0x47, 0x00, 0xfb, 0xff },
    };

    // 22 rows, as rekordbox writes them in a fresh export
    const std::vector<std::vector<juce::uint8>> menuRows
    {
        { 0x01, 0x00, 0x01, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x05, 0x00, 0x06, 0x00, 0x05, 0x01, 0x00, 0x00 },
        { 0x06, 0x00, 0x07, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x07, 0x00, 0x08, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x08, 0x00, 0x09, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x09, 0x00, 0x0a, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x0a, 0x00, 0x0b, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x0d, 0x00, 0x0f, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x0e, 0x00, 0x13, 0x00, 0x04, 0x01, 0x00, 0x00 },
        { 0x0f, 0x00, 0x14, 0x00, 0x06, 0x01, 0x00, 0x00 },
        { 0x10, 0x00, 0x15, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x12, 0x00, 0x17, 0x00, 0x63, 0x01, 0x00, 0x00 },
        { 0x02, 0x00, 0x02, 0x00, 0x02, 0x00, 0x01, 0x00 },
        { 0x03, 0x00, 0x03, 0x00, 0x03, 0x00, 0x02, 0x00 },
        { 0x04, 0x00, 0x04, 0x00, 0x01, 0x00, 0x03, 0x00 },
        { 0x0b, 0x00, 0x0c, 0x00, 0x63, 0x00, 0x04, 0x00 },
        { 0x11, 0x00, 0x05, 0x00, 0x63, 0x00, 0x05, 0x00 },
        { 0x13, 0x00, 0x16, 0x00, 0x63, 0x00, 0x06, 0x00 },
        { 0x14, 0x00, 0x12, 0x00, 0x63, 0x00, 0x07, 0x00 },
        { 0x1b, 0x00, 0x1a, 0x00, 0x63, 0x02, 0x08, 0x00 },
        { 0x18, 0x00, 0x11, 0x00, 0x63, 0x00, 0x09, 0x00 },
        { 0x16, 0x00, 0x1b, 0x00, 0x63, 0x00, 0x0a, 0x00 },
    };

    // 17 rows, as rekordbox writes them in a fresh export
    const std::vector<std::vector<juce::uint8>> table18Rows
    {
        { 0x01, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x15, 0x00, 0x07, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x0e, 0x00, 0x08, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x08, 0x00, 0x09, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x09, 0x00, 0x0a, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x0a, 0x00, 0x0b, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x0f, 0x00, 0x0d, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x0d, 0x00, 0x0f, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x17, 0x00, 0x10, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x16, 0x00, 0x11, 0x00, 0x01, 0x00, 0x00, 0x00 },
        { 0x19, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00 },
        { 0x1a, 0x00, 0x01, 0x00, 0x00, 0x02, 0x00, 0x00 },
        { 0x02, 0x00, 0x02, 0x00, 0x00, 0x03, 0x00, 0x00 },
        { 0x03, 0x00, 0x03, 0x00, 0x00, 0x04, 0x00, 0x00 },
        { 0x05, 0x00, 0x04, 0x00, 0x00, 0x05, 0x00, 0x00 },
        { 0x06, 0x00, 0x05, 0x00, 0x00, 0x06, 0x00, 0x00 },
        { 0x0b, 0x00, 0x0c, 0x00, 0x00, 0x07, 0x00, 0x00 },
    };

    /** Little-endian writes into a byte vector, growing it as needed. */
    struct Bytes
    {
        std::vector<juce::uint8>& out;

        void u8 (int value)             { out.push_back ((juce::uint8) value); }
        void u16 (int value)            { u8 (value & 0xff); u8 ((value >> 8) & 0xff); }
        void u32 (juce::int64 value)    { u16 ((int) (value & 0xffff)); u16 ((int) ((value >> 16) & 0xffff)); }
        void append (const std::vector<juce::uint8>& more) { out.insert (out.end(), more.begin(), more.end()); }
    };

    void put16 (std::vector<juce::uint8>& out, size_t at, int value)
    {
        out[at] = (juce::uint8) (value & 0xff);
        out[at + 1] = (juce::uint8) ((value >> 8) & 0xff);
    }

    void put16 (juce::uint8* out, int value)
    {
        out[0] = (juce::uint8) (value & 0xff);
        out[1] = (juce::uint8) ((value >> 8) & 0xff);
    }

    void put32 (juce::uint8* out, juce::uint32 value)
    {
        for (int i = 0; i < 4; ++i)
            out[i] = (juce::uint8) ((value >> (8 * i)) & 0xff);
    }

    int roundUp4 (int n) noexcept { return (n + 3) & ~3; }

    /** The bytes a page's row index takes at its end, for this many rows: two
        per offset and four per group of sixteen for its flags. */
    int rowIndexBytes (int numRows) noexcept
    {
        return numRows * 2 + ((numRows + rowGroupSize - 1) / rowGroupSize) * 4;
    }

    /** Names are cut short rather than refused: a title long enough to fill a
        page is not something a player could show anyway. */
    juce::String limited (const juce::String& text, int maximum)
    {
        return text.length() > maximum ? text.substring (0, maximum) : text;
    }

    bool isAscii (const juce::String& text)
    {
        for (auto c : text)
            if ((juce::uint32) c >= 0x80)
                return false;

        return true;
    }
}

std::vector<juce::uint8> deviceString (const juce::String& text)
{
    std::vector<juce::uint8> out;
    Bytes bytes { out };

    if (isAscii (text))
    {
        const auto utf8 = text.toRawUTF8();
        const auto length = (int) std::strlen (utf8);

        if (length <= 126)
        {
            // Short form: the length, counting this byte, shifted up by one
            // with the low bit set.
            bytes.u8 (((length + 1) << 1) | 1);
        }
        else
        {
            bytes.u8 (0x40);
            bytes.u16 (length + 4);
            bytes.u8 (0);
        }

        out.insert (out.end(), utf8, utf8 + length);
        return out;
    }

    // UTF-16, little-endian like everything else in the file. Characters
    // outside the basic plane go as surrogate pairs, which is what UTF-16 is.
    const auto* utf16 = text.toUTF16().getAddress();
    const auto units = (int) juce::CharPointer_UTF16 (utf16).sizeInBytes() / 2 - 1;

    bytes.u8 (0x90);
    bytes.u16 (units * 2 + 4);
    bytes.u8 (0);

    for (int i = 0; i < units; ++i)
        bytes.u16 ((int) (juce::uint16) utf16[i]);

    return out;
}

DeviceDatabase::DeviceDatabase (juce::String date)
    : creationDate (std::move (date))
{
}

int DeviceDatabase::findOrAdd (std::map<juce::String, int>& ids, std::vector<Row>& rows,
                               const juce::String& name, const std::function<Row (int)>& makeRow)
{
    const auto trimmed = limited (name.trim(), 255);

    if (trimmed.isEmpty())
        return 0;

    if (const auto found = ids.find (trimmed); found != ids.end())
        return found->second;

    const auto id = (int) rows.size() + 1;
    rows.push_back (makeRow (id));
    ids[trimmed] = id;
    return id;
}

namespace
{
    /** A row of an id and one string, as genres, labels and artwork are. */
    std::vector<juce::uint8> idAndString (int id, const juce::String& text)
    {
        std::vector<juce::uint8> out;
        Bytes bytes { out };
        bytes.u32 (id);
        bytes.append (deviceString (text));
        return out;
    }
}

int DeviceDatabase::genre (const juce::String& name)
{
    return findOrAdd (genreIds, genres, name, [&] (int id)
    {
        auto bytes = idAndString (id, limited (name.trim(), 255));
        return Row { bytes, roundUp4 ((int) bytes.size()), false };
    });
}

int DeviceDatabase::label (const juce::String& name)
{
    return findOrAdd (labelIds, labels, name, [&] (int id)
    {
        auto bytes = idAndString (id, limited (name.trim(), 255));
        return Row { bytes, roundUp4 ((int) bytes.size()), false };
    });
}

int DeviceDatabase::key (const juce::String& name)
{
    return findOrAdd (keyIds, keys, name, [&] (int id)
    {
        // The id twice: rekordbox's second copy is the same in all but one
        // row anyone has looked at.
        std::vector<juce::uint8> out;
        Bytes bytes { out };
        bytes.u32 (id);
        bytes.u32 (id);
        bytes.append (deviceString (limited (name.trim(), 32)));
        return Row { out, roundUp4 ((int) out.size()), false };
    });
}

int DeviceDatabase::artist (const juce::String& name)
{
    return findOrAdd (artistIds, artists, name, [&] (int id)
    {
        // The near form, with a one-byte offset to the name at 0x0a, which is
        // the form rekordbox uses for every artist row seen. Its space on the
        // page is sized as if it were the far form, as rekordbox sizes it.
        const auto nameBytes = deviceString (limited (name.trim(), 255));
        std::vector<juce::uint8> out;
        Bytes bytes { out };
        bytes.u16 (0x60);
        bytes.u16 (0);              // index shift, set when the page is laid out
        bytes.u32 (id);
        bytes.u8 (3);
        bytes.u8 (0x0a);
        bytes.append (nameBytes);
        return Row { out, roundUp4 (0x0c + (int) nameBytes.size()) + 4, true };
    });
}

int DeviceDatabase::album (const juce::String& name, int artistId)
{
    const auto trimmed = limited (name.trim(), 255);

    if (trimmed.isEmpty())
        return 0;

    const auto keyPair = std::make_pair (trimmed, artistId);

    if (const auto found = albumIds.find (keyPair); found != albumIds.end())
        return found->second;

    const auto id = (int) albums.size() + 1;
    const auto nameBytes = deviceString (trimmed);
    std::vector<juce::uint8> out;
    Bytes bytes { out };
    bytes.u16 (0x80);
    bytes.u16 (0);                  // index shift
    bytes.u32 (0);
    bytes.u32 (artistId);
    bytes.u32 (id);
    bytes.u32 (0);
    bytes.u8 (3);
    bytes.u8 (0x16);
    bytes.append (nameBytes);
    albums.push_back (Row { out, roundUp4 (0x18 + (int) nameBytes.size()) + 4, true });
    albumIds[keyPair] = id;
    return id;
}

int DeviceDatabase::addArtwork (const juce::String& devicePath)
{
    const auto id = nextArtworkId();
    auto bytes = idAndString (id, devicePath);
    artwork.push_back (Row { bytes, roundUp4 ((int) bytes.size()), false });
    return id;
}

juce::String DeviceDatabase::artworkPathFor (int artworkId, bool large)
{
    // The folder is id / 20 + 1, so the first holds ids 1 to 19 and every
    // later one twenty; that is what rekordbox's own exports show.
    return "/PIONEER/Artwork/" + juce::String (artworkId / 20 + 1).paddedLeft ('0', 5)
         + "/a" + juce::String (artworkId) + (large ? "_m.jpg" : ".jpg");
}

void DeviceDatabase::addTrack (const TrackRow& track)
{
    // The 21 strings, in their slots. Slots 2 and 3 hold small numbers whose
    // meaning nobody has found; these are the values rekordbox writes most
    // often. Slot 7 is whether the player loads the track's hot cues itself.
    const auto fileName = track.filePath.fromLastOccurrenceOf ("/", false, false);

    const std::array<juce::String, 21> strings
    {
        juce::String(),                 // 0 ISRC
        juce::String(),                 // 1 lyricist
        "2",                            // 2
        "1",                            // 3
        juce::String(),                 // 4
        juce::String(),                 // 5 message
        juce::String(),                 // 6
        "ON",                           // 7 load hot cues
        juce::String(),                 // 8
        juce::String(),                 // 9
        track.dateAdded,                // 10
        juce::String(),                 // 11 release date
        juce::String(),                 // 12 mix name
        juce::String(),                 // 13
        track.analysisPath,             // 14
        track.analysisDate,             // 15
        limited (track.comment, 255),   // 16
        limited (track.title, 255),     // 17
        juce::String(),                 // 18
        fileName,                       // 19
        track.filePath                  // 20
    };

    std::vector<juce::uint8> out;
    Bytes bytes { out };
    bytes.u16 (0x24);
    bytes.u16 (0);                      // index shift
    bytes.u32 (0x000c0700);             // the bitmask nearly every rekordbox row has
    bytes.u32 (track.sampleRate);
    bytes.u32 (0);                      // composer
    bytes.u32 (track.fileSize);
    bytes.u32 (track.id);               // a per-track value; the id is accepted by players
    bytes.u16 (0x3520);
    bytes.u16 (0x1f58);
    bytes.u32 (track.artworkId);
    bytes.u32 (track.keyId);
    bytes.u32 (0);                      // original artist
    bytes.u32 (track.labelId);
    bytes.u32 (0);                      // remixer
    bytes.u32 (track.bitrateKbps);
    bytes.u32 (track.trackNumber);
    bytes.u32 (track.tempoHundredths);
    bytes.u32 (track.genreId);
    bytes.u32 (track.albumId);
    bytes.u32 (track.artistId);
    bytes.u32 (track.id);
    bytes.u16 (0);                      // disc
    bytes.u16 (0);                      // play count
    bytes.u16 (track.year);
    bytes.u16 (track.sampleDepth);
    bytes.u16 (juce::jlimit (0, 0xffff, track.durationSeconds));
    bytes.u16 (0x29);
    bytes.u8 (track.colourId);
    bytes.u8 (juce::jlimit (0, 5, track.rating));
    bytes.u16 ((int) track.fileType);
    bytes.u16 (3);

    jassert (out.size() == 0x5e);

    // The offsets of the strings, from the start of the row, then the strings
    // one after another in slot order.
    const auto offsetsAt = out.size();
    out.resize (out.size() + strings.size() * 2);

    auto footprint = 0x88;

    for (size_t slot = 0; slot < strings.size(); ++slot)
    {
        put16 (out, offsetsAt + slot * 2, (int) out.size());
        const auto encoded = deviceString (strings[slot]);
        footprint += roundUp4 ((int) encoded.size());
        bytes.append (encoded);
    }

    // Sized as rekordbox sizes them. That also keeps every row past the 221
    // bytes below which a CDJ-350 is reported to crash in its track list.
    footprint = roundUp4 (footprint) + 4;
    jassert ((int) out.size() <= footprint);

    tracks.push_back (Row { out, footprint, true });
}

int DeviceDatabase::addPlaylist (int parentId, const juce::String& name, bool isFolder)
{
    const auto id = ++numPlaylists;
    std::vector<juce::uint8> out;
    Bytes bytes { out };
    bytes.u32 (parentId);
    bytes.u32 (0);
    bytes.u32 (nextSortOrder[parentId]++);
    bytes.u32 (id);
    bytes.u32 (isFolder ? 1 : 0);
    bytes.append (deviceString (limited (name, 255)));
    playlistTree.push_back (Row { out, roundUp4 ((int) out.size()), false });
    return id;
}

void DeviceDatabase::addToPlaylist (int playlistId, int trackId)
{
    auto& entry = nextEntry[playlistId];
    std::vector<juce::uint8> out;
    Bytes bytes { out };
    bytes.u32 (++entry);
    bytes.u32 (trackId);
    bytes.u32 (playlistId);
    playlistEntries.push_back (Row { out, 12, false });
}

juce::MemoryBlock DeviceDatabase::build() const
{
    // Every table's rows, in type order.
    std::array<std::vector<Row>, numTables> rows;

    rows[(size_t) Table::tracks] = tracks;
    rows[(size_t) Table::genres] = genres;
    rows[(size_t) Table::artists] = artists;
    rows[(size_t) Table::albums] = albums;
    rows[(size_t) Table::labels] = labels;
    rows[(size_t) Table::keys] = keys;
    rows[(size_t) Table::playlistTree] = playlistTree;
    rows[(size_t) Table::playlistEntries] = playlistEntries;
    rows[(size_t) Table::artwork] = artwork;

    const auto fixed = [] (const std::vector<std::vector<juce::uint8>>& source)
    {
        std::vector<Row> out;

        for (const auto& bytes : source)
            out.push_back (Row { bytes, (int) bytes.size(), false });

        return out;
    };

    rows[(size_t) Table::colours] = fixed (colourRows);
    rows[(size_t) Table::columns] = fixed (columnRows);
    rows[(size_t) Table::menu] = fixed (menuRows);
    rows[(size_t) Table::menuOrder] = fixed (table18Rows);

    {
        // The database's info row: the number of tracks and the day it was
        // made. Without it a CDJ-2000NXS shows no track information, and an
        // XDJ-XZ is reported to refuse the stick.
        std::vector<juce::uint8> out;
        Bytes bytes { out };
        bytes.u16 (0x0280);
        bytes.u16 (0);                  // index shift
        bytes.u32 ((juce::int64) tracks.size());
        bytes.u32 (0);
        bytes.append (deviceString (creationDate));   // at 0x0c
        const auto offsetsAt = out.size();
        bytes.u8 (0);
        bytes.u8 (0);
        out[offsetsAt] = (juce::uint8) out.size();
        bytes.append (deviceString ("1000"));
        out[offsetsAt + 1] = (juce::uint8) out.size();
        bytes.append (deviceString ({}));
        out.resize (40, 0);
        rows[(size_t) Table::databaseInfo] = { Row { out, 40, true } };
    }

    // Rows go onto pages greedily, a page taking rows until the next one and
    // its index entry would not fit.
    using Page = std::vector<Row>;
    std::array<std::vector<Page>, numTables> pages;
    constexpr int heapSpace = pageSize - pageHeaderSize;

    for (size_t t = 0; t < (size_t) numTables; ++t)
    {
        int used = 0;

        for (const auto& row : rows[t])
        {
            auto* page = pages[t].empty() ? nullptr : &pages[t].back();

            if (page == nullptr
                || used + row.footprint + rowIndexBytes ((int) page->size() + 1) > heapSpace)
            {
                pages[t].emplace_back();
                page = &pages[t].back();
                used = 0;
            }

            page->push_back (row);
            used += row.footprint;
        }
    }

    // Table t's index page is page 2t + 1 and its first data page 2t + 2;
    // for a table with no rows that page is left empty, as the page it would
    // grow into. Further data pages follow from page 41, table by table.
    std::array<std::vector<int>, numTables> pageNumbers;
    int nextPage = 2 * numTables + 1;

    for (size_t t = 0; t < (size_t) numTables; ++t)
        for (size_t p = 0; p < pages[t].size(); ++p)
            pageNumbers[t].push_back (p == 0 ? (int) (2 * t + 2) : nextPage++);

    const auto numPages = nextPage;

    // A table that has data pages grows into a page past the end of the file.
    // rekordbox hands those out with the info table first, then the others.
    std::array<int, numTables> emptyCandidate {};

    for (size_t t = 0; t < (size_t) numTables; ++t)
        emptyCandidate[t] = (int) (2 * t + 2);

    {
        int candidate = numPages;
        emptyCandidate[(size_t) Table::databaseInfo] = candidate++;

        for (size_t t = 0; t < (size_t) numTables; ++t)
            if (t != (size_t) Table::databaseInfo && ! pages[t].empty())
                emptyCandidate[t] = candidate++;
    }

    int nextUnused = numPages;

    for (size_t t = 0; t < (size_t) numTables; ++t)
        nextUnused = juce::jmax (nextUnused, emptyCandidate[t] + 1);

    // Sequences count writes. Index pages are written once, the fixed tables
    // next, as rekordbox does when it makes a database, then everything else
    // in page order. The info row's page has 1, as in rekordbox's own empty
    // export; with that, an export of nothing is rekordbox's byte for byte.
    std::map<int, int> sequenceOf;

    for (const auto page : pageNumbers[(size_t) Table::databaseInfo])
        sequenceOf[page] = 1;

    int sequence = 2;

    for (const auto t : { Table::colours, Table::columns, Table::menu, Table::menuOrder })
        for (const auto page : pageNumbers[(size_t) t])
            sequenceOf[page] = sequence++;

    std::vector<int> others;

    for (size_t t = 0; t < (size_t) numTables; ++t)
        for (const auto page : pageNumbers[t])
            if (sequenceOf.count (page) == 0)
                others.push_back (page);

    std::sort (others.begin(), others.end());

    for (const auto page : others)
        sequenceOf[page] = sequence++;

    juce::MemoryBlock file ((size_t) numPages * pageSize, true);
    auto* base = static_cast<juce::uint8*> (file.getData());

    // The file header.
    put32 (base + 0x04, pageSize);
    put32 (base + 0x08, numTables);
    put32 (base + 0x0c, (juce::uint32) nextUnused);
    put32 (base + 0x10, 5);
    put32 (base + 0x14, (juce::uint32) (sequence - 1 + 4));

    for (size_t t = 0; t < (size_t) numTables; ++t)
    {
        auto* pointer = base + 0x1c + 16 * t;
        put32 (pointer, (juce::uint32) t);
        put32 (pointer + 4, (juce::uint32) emptyCandidate[t]);
        put32 (pointer + 8, (juce::uint32) (2 * t + 1));
        put32 (pointer + 12, (juce::uint32) (pageNumbers[t].empty() ? (int) (2 * t + 1) : pageNumbers[t].back()));
    }

    for (size_t t = 0; t < (size_t) numTables; ++t)
    {
        const auto firstData = pageNumbers[t].empty() ? -1 : pageNumbers[t].front();

        // The index page. A fresh database lists nothing in it: its entries
        // are for pages holding deleted rows.
        {
            const auto number = (int) (2 * t + 1);
            auto* page = base + (size_t) number * pageSize;
            put32 (page + 0x04, (juce::uint32) number);
            put32 (page + 0x08, (juce::uint32) t);
            put32 (page + 0x0c, (juce::uint32) (firstData > 0 ? firstData : emptyCandidate[t]));
            put32 (page + 0x10, 1);
            page[0x1b] = indexPageFlags;

            put16 (page + 0x20, 0x1fff);
            put16 (page + 0x22, 0x1fff);
            put16 (page + 0x24, 0x03ec);
            put16 (page + 0x26, 0);
            put32 (page + 0x28, (juce::uint32) number);
            put32 (page + 0x2c, firstData > 0 ? (juce::uint32) firstData : 0x03ffffffu);
            put32 (page + 0x30, 0x03ffffffu);
            put32 (page + 0x34, 0);
            put16 (page + 0x38, 0);
            put16 (page + 0x3a, 0x1fff);

            for (int at = 0x3c; at + 4 <= pageSize - 20; at += 4)
                put32 (page + at, 0x1ffffff8u);
        }

        for (size_t p = 0; p < pages[t].size(); ++p)
        {
            const auto& pageRows = pages[t][p];
            const auto number = pageNumbers[t][p];
            const auto next = p + 1 < pages[t].size() ? pageNumbers[t][p + 1] : emptyCandidate[t];
            auto* page = base + (size_t) number * pageSize;

            const auto numRows = (int) pageRows.size();
            int used = 0;

            for (int slot = 0; slot < numRows; ++slot)
            {
                const auto& row = pageRows[(size_t) slot];
                auto* at = page + pageHeaderSize + used;
                std::copy (row.bytes.begin(), row.bytes.end(), at);

                if (row.hasIndexShift)
                    put16 (at + 2, 0x20 * slot);

                // The row index, from the end of the page backwards: per group
                // of sixteen, two flag words and then the offsets.
                const auto group = slot / rowGroupSize;
                const auto inGroup = slot % rowGroupSize;
                auto* groupEnd = page + pageSize - rowGroupBytes * group;
                put16 (groupEnd - 6 - 2 * inGroup, used);

                used += row.footprint;
            }

            for (int group = 0; group * rowGroupSize < numRows; ++group)
            {
                const auto inGroup = juce::jmin (rowGroupSize, numRows - group * rowGroupSize);
                const auto flags = (int) ((1u << inGroup) - 1u);
                auto* groupEnd = page + pageSize - rowGroupBytes * group;
                put16 (groupEnd - 4, flags);    // which rows are present
                put16 (groupEnd - 2, flags);    // which were written in the last transaction
            }

            put32 (page + 0x04, (juce::uint32) number);
            put32 (page + 0x08, (juce::uint32) t);
            put32 (page + 0x0c, (juce::uint32) next);
            put32 (page + 0x10, (juce::uint32) sequenceOf[number]);

            // Thirteen bits of row offsets and eleven of rows, packed.
            const auto packed = (juce::uint32) numRows | ((juce::uint32) numRows << 13);
            page[0x18] = (juce::uint8) (packed & 0xff);
            page[0x19] = (juce::uint8) ((packed >> 8) & 0xff);
            page[0x1a] = (juce::uint8) ((packed >> 16) & 0xff);
            page[0x1b] = dataPageFlags;
            put16 (page + 0x1c, heapSpace - used - rowIndexBytes (numRows));
            put16 (page + 0x1e, used);
            put16 (page + 0x20, numRows);       // the last transaction wrote them all
            put16 (page + 0x22, 0);
        }
    }

    return file;
}

} // namespace opendj::pioneer
