/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "online/ArchiveCatalogue.h"

#include <algorithm>
#include <map>

namespace opendj::archive
{

namespace
{
    const juce::String base { "https://archive.org" };

    /** A field that may be a string, a number or a list of them. */
    juce::String textOf (const juce::var& value)
    {
        if (auto* list = value.getArray())
        {
            juce::StringArray parts;

            for (const auto& part : *list)
                if (part.isString() || part.isInt() || part.isInt64() || part.isDouble())
                    parts.add (part.toString().trim());

            parts.removeEmptyStrings();
            return parts.joinIntoString (", ");
        }

        if (value.isString() || value.isInt() || value.isInt64() || value.isDouble())
            return value.toString().trim();

        return {};
    }

    juce::var parse (const juce::String& answer)
    {
        if (answer.length() > largestAnswerBytes || nestingDepth (answer) > deepestAnswer)
            return {};

        return juce::JSON::parse (answer);
    }

    /** "262.28", "04:22" or "1:02:03" as seconds; 0 when it is none of them. */
    double secondsOf (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.isEmpty())
            return 0.0;

        if (! trimmed.containsChar (':'))
            return juce::jmax (0.0, trimmed.getDoubleValue());

        auto seconds = 0.0;

        for (const auto& part : juce::StringArray::fromTokens (trimmed, ":", {}))
            seconds = seconds * 60.0 + juce::jmax (0.0, part.getDoubleValue());

        return seconds;
    }

    /** How good a copy of a track is to fetch, or 0 when no deck can play it. */
    int preference (const juce::String& format)
    {
        const auto f = format.toLowerCase();

        if (f.contains ("flac"))                                    return 6;
        if (f == "wave" || f.contains ("aiff"))                    return 5;
        if (f == "vbr mp3" || f.startsWith ("320kbps") || f.startsWith ("256kbps")) return 4;
        if (f.contains ("mp3") && ! f.startsWith ("64kbps"))        return 3;
        if (f.contains ("ogg vorbis"))                              return 2;
        if (f.startsWith ("64kbps mp3"))                            return 1;
        return 0;
    }
}

bool isPlausibleIdentifier (const juce::String& identifier)
{
    return identifier.isNotEmpty() && identifier.length() <= 256
        && identifier.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")
        && identifier != "." && identifier != "..";
}

juce::URL searchUrl (const juce::String& words, bool licensedOnly, int page)
{
    // The words go in brackets as they are, so whatever search syntax they use
    // cannot leave the audio-only condition behind.
    auto query = "(" + words.trim().replace ("(", " ").replace (")", " ") + ") AND mediatype:audio";

    if (licensedOnly)
        query << " AND licenseurl:*";

    return juce::URL (base + "/advancedsearch.php")
        .withParameter ("q", query)
        .withParameter ("fl[]", "identifier")
        .withParameter ("fl[]", "title")
        .withParameter ("fl[]", "creator")
        .withParameter ("fl[]", "licenseurl")
        .withParameter ("fl[]", "downloads")
        .withParameter ("sort[]", "downloads desc")
        .withParameter ("rows", juce::String (resultsPerPage))
        .withParameter ("page", juce::String (juce::jmax (1, page)))
        .withParameter ("output", "json");
}

juce::URL detailsUrl (const juce::String& identifier)
{
    return juce::URL (base + "/metadata/" + juce::URL::addEscapeChars (identifier, false));
}

juce::URL fileUrl (const juce::String& identifier, const juce::String& fileName)
{
    juce::StringArray parts;

    for (const auto& part : juce::StringArray::fromTokens (fileName, "/", {}))
        parts.add (juce::URL::addEscapeChars (part, false));

    return juce::URL (base + "/download/" + juce::URL::addEscapeChars (identifier, false) + "/"
                      + parts.joinIntoString ("/"));
}

juce::URL pageUrl (const juce::String& identifier)
{
    return juce::URL (base + "/details/" + juce::URL::addEscapeChars (identifier, false));
}

std::vector<Item> parseSearch (const juce::String& answer, int* numFound)
{
    std::vector<Item> items;
    const auto root = parse (answer);
    const auto response = root.getProperty ("response", {});

    if (numFound != nullptr)
        *numFound = juce::jmax (0, (int) response.getProperty ("numFound", 0));

    if (auto* docs = response.getProperty ("docs", {}).getArray())
    {
        for (const auto& doc : *docs)
        {
            Item item;
            item.identifier = textOf (doc.getProperty ("identifier", {}));

            if (! isPlausibleIdentifier (item.identifier))
                continue;

            item.title = textOf (doc.getProperty ("title", {}));
            item.creator = textOf (doc.getProperty ("creator", {}));
            item.licenceUrl = textOf (doc.getProperty ("licenseurl", {}));
            item.downloads = juce::jmax<juce::int64> (0, (juce::int64) doc.getProperty ("downloads", 0));

            if (item.title.isEmpty())
                item.title = item.identifier;

            items.push_back (std::move (item));

            if ((int) items.size() >= resultsPerPage * 4)
                break;
        }
    }

    return items;
}

ItemDetails parseDetails (const juce::String& answer)
{
    ItemDetails details;
    const auto root = parse (answer);
    const auto metadata = root.getProperty ("metadata", {});

    details.title = textOf (metadata.getProperty ("title", {}));
    details.creator = textOf (metadata.getProperty ("creator", {}));
    details.licenceUrl = textOf (metadata.getProperty ("licenseurl", {}));

    auto* files = root.getProperty ("files", {}).getArray();

    if (files == nullptr)
        return details;

    // Every copy of a track names the file it was made from, so they gather
    // under that. What the track is called comes from the original, which is
    // the copy that carries the tags.
    struct Group
    {
        Track described;
        Track best;
        int bestPreference = 0;
        bool original = false;
    };

    std::map<juce::String, Group> groups;
    auto filesSeen = 0;

    for (const auto& file : *files)
    {
        if (++filesSeen > 20000)
            break;

        const auto name = textOf (file.getProperty ("name", {}));

        if (name.isEmpty())
            continue;

        const auto isOriginal = textOf (file.getProperty ("source", {})) == "original";
        const auto key = isOriginal ? name : textOf (file.getProperty ("original", {}));

        if (key.isEmpty())
            continue;

        Track track;
        track.fileName = name;
        track.format = textOf (file.getProperty ("format", {}));
        track.title = textOf (file.getProperty ("title", {}));
        track.artist = textOf (file.getProperty ("artist", {}));
        track.album = textOf (file.getProperty ("album", {}));

        if (track.artist.isEmpty())
            track.artist = textOf (file.getProperty ("creator", {}));

        track.number = juce::jmax (0, textOf (file.getProperty ("track", {})).upToFirstOccurrenceOf ("/", false, false).getIntValue());
        track.seconds = secondsOf (textOf (file.getProperty ("length", {})));
        track.bytes = juce::jmax<juce::int64> (0, textOf (file.getProperty ("size", {})).getLargeIntValue());

        auto& group = groups[key];

        if (isOriginal)
        {
            group.described = track;
            group.original = true;
        }
        else if (group.described.seconds <= 0.0 && track.seconds > 0.0)
        {
            group.described.seconds = track.seconds;
        }

        // The original wins a tie: it is what was given, and nothing was lost
        // making it.
        const auto rank = preference (track.format);
        const auto fits = track.bytes <= largestBytes;

        if (rank > 0 && fits && (rank > group.bestPreference || (rank == group.bestPreference && isOriginal)))
        {
            group.best = track;
            group.bestPreference = rank;
        }
    }

    for (auto& [key, group] : groups)
    {
        if (! group.original || group.bestPreference == 0)
            continue;

        auto track = group.best;
        const auto& described = group.described;

        track.title = described.title.isNotEmpty() ? described.title
                                                   : juce::File::createFileWithoutCheckingPath (key).getFileNameWithoutExtension();
        track.artist = described.artist.isNotEmpty() ? described.artist : details.creator;
        track.album = described.album.isNotEmpty() ? described.album : details.title;
        track.number = described.number > 0 ? described.number : track.number;
        track.seconds = described.seconds > 0.0 ? described.seconds : track.seconds;

        if (track.seconds > longestSeconds)
            continue;

        details.tracks.push_back (std::move (track));
    }

    std::stable_sort (details.tracks.begin(), details.tracks.end(), [] (const Track& a, const Track& b)
    {
        if ((a.number > 0) != (b.number > 0))
            return a.number > 0;

        if (a.number != b.number)
            return a.number < b.number;

        return a.fileName.compareNatural (b.fileName) < 0;
    });

    return details;
}

juce::String licenceName (const juce::String& licenceUrl)
{
    const auto url = licenceUrl.trim().toLowerCase();

    if (url.isEmpty())
        return {};

    if (url.contains ("publicdomain/zero"))
        return "CC0 (public domain)";

    if (url.contains ("publicdomain"))
        return "Public domain";

    if (url.contains ("creativecommons.org/licenses/"))
    {
        // .../licenses/by-nc-nd/3.0/us/
        const auto path = url.fromFirstOccurrenceOf ("/licenses/", false, false);
        const auto parts = juce::StringArray::fromTokens (path, "/", {});

        if (parts.size() >= 1 && parts[0].containsOnly ("abcdefghijklmnopqrstuvwxyz-") && parts[0].isNotEmpty())
            return "CC " + parts[0].toUpperCase() + (parts.size() >= 2 && parts[1].containsOnly ("0123456789.") ? " " + parts[1] : juce::String());
    }

    return licenceUrl.trim().substring (0, 200);
}

juce::File localFile (const juce::File& folder, const juce::String& identifier, const juce::String& fileName)
{
    if (! isPlausibleIdentifier (identifier))
        return {};

    const auto itemFolder = folder.getChildFile (identifier);
    auto file = itemFolder;

    // Folders inside an item are kept, but each part is made a legal name on
    // its own, and a part that would climb out, or is nothing, is refused. A
    // leading '~' is refused too: JUCE takes it for the home folder.
    for (const auto& part : juce::StringArray::fromTokens (fileName, "/\\", {}))
    {
        const auto safe = juce::File::createLegalFileName (part.trim());

        if (safe.isEmpty() || safe.startsWithChar ('.') || safe.startsWithChar ('~'))
            return {};

        file = file.getChildFile (safe);
    }

    if (! file.isAChildOf (itemFolder))
        return {};

    return file;
}

int nestingDepth (const juce::String& json)
{
    // JUCE's parser takes strings in either kind of quote, so this does too,
    // and a string ends only at the kind it began with.
    auto depth = 0, deepest = 0;
    juce::juce_wchar quote = 0;
    auto escaped = false;

    for (auto p = json.getCharPointer(); ! p.isEmpty(); ++p)
    {
        const auto c = *p;

        if (quote != 0)
        {
            if (escaped)
                escaped = false;
            else if (c == '\\')
                escaped = true;
            else if (c == quote)
                quote = 0;

            continue;
        }

        if (c == '"' || c == '\'')
            quote = c;
        else if (c == '[' || c == '{')
            deepest = std::max (deepest, ++depth);
        else if (c == ']' || c == '}')
            depth = std::max (0, depth - 1);
    }

    return deepest;
}

} // namespace opendj::archive
