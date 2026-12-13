/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/ITunesImport.h"

#include "library/RekordboxImport.h"

#include <map>
#include <set>

namespace opendj
{

namespace
{
    /** A property list's dictionary: its keys and values are in turn, side by
        side, rather than one inside the other. */
    class Dictionary
    {
    public:
        explicit Dictionary (const juce::XmlElement* element)
        {
            if (element == nullptr || ! element->hasTagName ("dict"))
                return;

            for (auto* child : element->getChildWithTagNameIterator ("key"))
                if (auto* value = child->getNextElement(); value != nullptr && ! value->hasTagName ("key"))
                    values[child->getAllSubText()] = value;
        }

        const juce::XmlElement* element (const char* key) const
        {
            const auto found = values.find (key);
            return found != values.end() ? found->second : nullptr;
        }

        juce::String text (const char* key) const
        {
            auto* value = element (key);
            return value != nullptr ? value->getAllSubText().trim() : juce::String();
        }

        int number (const char* key) const { return text (key).getIntValue(); }

        bool isTrue (const char* key) const
        {
            auto* value = element (key);
            return value != nullptr && value->hasTagName ("true");
        }

        bool isFalse (const char* key) const
        {
            auto* value = element (key);
            return value != nullptr && value->hasTagName ("false");
        }

    private:
        std::map<juce::String, const juce::XmlElement*> values;
    };

    juce::String notOneOfThese()
    {
        return "This is not an iTunes or Music library. In Music, use File > Library > Export Library.";
    }

    /** The folders a playlist is in and its own name: "Techno / Peak time". */
    juce::String pathOf (const juce::String& id, const std::map<juce::String, Dictionary>& playlists)
    {
        juce::StringArray names;
        std::set<juce::String> seen;

        for (auto at = id; at.isNotEmpty() && seen.insert (at).second;)
        {
            const auto found = playlists.find (at);

            if (found == playlists.end())
                break;

            names.insert (0, found->second.text ("Name"));
            at = found->second.text ("Parent Persistent ID");
        }

        return names.joinIntoString (" / ");
    }
}

//==============================================================================

ImportedCollection ITunesImport::parse (const juce::String& xml)
{
    ImportedCollection collection;
    collection.source = "Music";

    const auto root = juce::XmlDocument::parse (xml);

    if (root == nullptr || ! root->hasTagName ("plist"))
    {
        collection.error = notOneOfThese();
        return collection;
    }

    const Dictionary library (root->getFirstChildElement());
    auto* tracks = library.element ("Tracks");

    if (tracks == nullptr || ! tracks->hasTagName ("dict"))
    {
        collection.error = notOneOfThese();
        return collection;
    }

    std::map<juce::String, juce::File> filesById;

    for (auto* element : tracks->getChildWithTagNameIterator ("dict"))
    {
        const Dictionary entry (element);

        if (entry.isTrue ("Podcast") || entry.isTrue ("Has Video") || entry.isTrue ("Movie") || entry.isTrue ("TV Show"))
            continue;

        ImportedTrack track;
        track.file = RekordboxImport::fileFromLocation (entry.text ("Location"));

        if (track.file == juce::File())
            continue;

        track.title = entry.text ("Name");
        track.artist = entry.text ("Artist");
        track.album = entry.text ("Album");
        track.genre = entry.text ("Genre");
        track.comment = entry.text ("Comments");
        track.durationSeconds = entry.number ("Total Time") / 1000.0;

        // One it has worked out from the album's is not anybody's opinion.
        if (! entry.isTrue ("Rating Computed"))
            track.rating = juce::jlimit (0, 5, juce::roundToInt (entry.number ("Rating") / 20.0));

        filesById[entry.text ("Track ID")] = track.file;
        collection.tracks.push_back (std::move (track));
    }

    auto* lists = library.element ("Playlists");

    if (lists == nullptr)
        return collection;

    std::map<juce::String, Dictionary> byId;

    for (auto* element : lists->getChildWithTagNameIterator ("dict"))
        if (const Dictionary entry (element); entry.text ("Playlist Persistent ID").isNotEmpty())
            byId.emplace (entry.text ("Playlist Persistent ID"), entry);

    for (auto* element : lists->getChildWithTagNameIterator ("dict"))
    {
        const Dictionary entry (element);

        // The ones it makes for itself: everything, all the music, purchases.
        if (entry.isTrue ("Master") || entry.isTrue ("Folder") || entry.isFalse ("Visible")
            || entry.element ("Distinguished Kind") != nullptr)
            continue;

        ImportedPlaylist playlist;
        playlist.name = pathOf (entry.text ("Playlist Persistent ID"), byId);

        if (playlist.name.isEmpty())
            playlist.name = entry.text ("Name");

        if (auto* items = entry.element ("Playlist Items"))
            for (auto* item : items->getChildWithTagNameIterator ("dict"))
                if (const auto found = filesById.find (Dictionary (item).text ("Track ID")); found != filesById.end())
                    playlist.files.push_back (found->second);

        if (playlist.name.isNotEmpty() && ! playlist.files.empty())
            collection.playlists.push_back (std::move (playlist));
    }

    return collection;
}

ImportedCollection ITunesImport::read (const juce::File& xmlFile)
{
    if (! xmlFile.existsAsFile())
    {
        ImportedCollection collection;
        collection.source = "Music";
        collection.error = "Could not find " + xmlFile.getFullPathName();
        return collection;
    }

    return parse (xmlFile.loadFileAsString());
}

} // namespace opendj
