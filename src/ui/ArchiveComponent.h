/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "online/ArchiveClient.h"

#include <functional>
#include <memory>
#include <vector>

namespace opendj
{

/** Music from the Internet Archive: search it, look inside an item, and
    fetch a track to play. What is fetched is kept, in a folder the library
    watches, so it is analysed and found again like anything else.
*/
class ArchiveComponent final : public juce::Component
{
public:
    explicit ArchiveComponent (std::unique_ptr<ArchiveClient> client = std::make_unique<ArchiveClient>());
    ~ArchiveComponent() override;

    /** Where tracks are kept. */
    void setFolder (const juce::File& folder);
    juce::File getFolder() const { return folder; }

    /** Where tracks are kept unless somebody chooses somewhere else. */
    static juce::File defaultFolder();

    /** A track has arrived and should go on a deck. */
    std::function<void (const juce::File& file)> onLoad;

    /** A track has arrived in the folder, which the library should watch. */
    std::function<void (const juce::File& folder)> onDownloaded;

    /** The folder was changed, and should be remembered. */
    std::function<void (const juce::File& folder)> onFolderChanged;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class ItemList;
    class TrackList;

    void search();
    void showItem (int row);
    void clearItem();
    void fetch (int row, bool load);
    void chooseFolder();
    void setStatus (const juce::String& text, bool problem = false);

    std::unique_ptr<ArchiveClient> client;
    juce::File folder;

    juce::TextEditor searchBox;
    juce::ToggleButton licensedOnly { "Only with a licence" };
    juce::TextButton searchButton { "Search" }, folderButton { "Folder..." };
    juce::Label status, itemTitle, itemLicence;
    juce::HyperlinkButton pageLink { "Its page", {} }, licenceLink { "The licence", {} };
    juce::TextButton loadButton { "Load" }, downloadButton { "Download" };

    std::vector<archive::Item> items;
    archive::ItemDetails details;
    juce::String shownIdentifier;

    std::unique_ptr<ItemList> itemModel;
    std::unique_ptr<TrackList> trackModel;
    juce::ListBox itemList, trackList;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArchiveComponent)
};

} // namespace opendj
