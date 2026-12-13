/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace opendj
{

/** What the Internet Archive says about its music, read from its answers.

    Only building addresses and reading answers: nothing here goes near the
    network, so all of it can be tried on saved answers. Everything read is
    treated as coming from a stranger, since in the end it does.
*/
namespace archive
{
    /** One item: an album, a mix, a netlabel release, a recording. */
    struct Item
    {
        juce::String identifier;
        juce::String title;
        juce::String creator;
        juce::String licenceUrl;    ///< empty when the item does not say
        juce::int64 downloads = 0;
    };

    /** One track of an item, as the file that is best to fetch for it. */
    struct Track
    {
        juce::String fileName;      ///< as the Archive names it, which may include folders
        juce::String title;
        juce::String artist;
        juce::String album;
        juce::String format;
        int number = 0;             ///< 0 when the item does not number its tracks
        double seconds = 0.0;       ///< 0 when it does not say
        juce::int64 bytes = 0;      ///< 0 when it does not say
    };

    struct ItemDetails
    {
        juce::String title;
        juce::String creator;
        juce::String licenceUrl;
        std::vector<Track> tracks;
    };

    /** The most results asked for at a time. */
    constexpr int resultsPerPage = 50;

    /** The longest track offered, which is the most a deck will load. */
    constexpr double longestSeconds = 60.0 * 60.0;

    /** The largest file offered: a whole hour as 24-bit FLAC is about this. */
    constexpr juce::int64 largestBytes = 1024LL * 1024 * 1024;

    /** The largest answer read as text, past which it is not believed. */
    constexpr int largestAnswerBytes = 16 * 1024 * 1024;

    /** A search of everything that is audio for these words, most downloaded
        first. With licensedOnly, only items that name a licence. */
    juce::URL searchUrl (const juce::String& words, bool licensedOnly, int page = 1);

    juce::URL detailsUrl (const juce::String& identifier);

    /** Where a file of an item is fetched from. Each part of its name is
        escaped, so a name with spaces, a '#' or a '?' cannot become a different
        address. */
    juce::URL fileUrl (const juce::String& identifier, const juce::String& fileName);

    /** The item's own page, for a person to read. */
    juce::URL pageUrl (const juce::String& identifier);

    /** Whether an identifier is one the Archive could have given: letters,
        digits, '.', '-' and '_' only. Anything else is not put in an address. */
    bool isPlausibleIdentifier (const juce::String& identifier);

    /** The answer to a search, or nothing if it is not one. */
    std::vector<Item> parseSearch (const juce::String& answer, int* numFound = nullptr);

    /** An item's tracks, one file each, in order. Of the copies of a track the
        Archive keeps, the one it was given is chosen when a deck can play it,
        and otherwise its best copy that a deck can. Tracks too long or too
        large to load are left out. */
    ItemDetails parseDetails (const juce::String& answer);

    /** A licence in a few words: "CC BY-NC-ND 3.0", "Public domain". Empty for
        no licence; the address itself for one not known here. */
    juce::String licenceName (const juce::String& licenceUrl);

    /** Where a fetched file goes under a folder: a folder for the item, and the
        file's own name made safe. Never outside the folder, whatever the name
        says. Empty if no safe name can be made. */
    juce::File localFile (const juce::File& folder, const juce::String& identifier, const juce::String& fileName);

    /** How deep brackets go in a piece of JSON, outside strings. A parser
        follows them by calling itself, so this is looked at first. */
    int nestingDepth (const juce::String& json);

    /** The deepest an answer from the Archive is allowed to go. Its real
        answers go about four deep. */
    constexpr int deepestAnswer = 32;
}

} // namespace opendj
