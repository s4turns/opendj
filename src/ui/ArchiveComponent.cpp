/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/ArchiveComponent.h"

namespace opendj
{

namespace
{
    const juce::Colour backgroundColour { 0xff15151a };
    const juce::Colour rowColour { 0xff1c1c22 };
    const juce::Colour selectedColour { 0xff2c3a44 };
    const juce::Colour accentColour { 0xff35c2f0 };
    const juce::Colour warningColour { 0xffe8a33d };

    juce::String lengthOf (double seconds)
    {
        if (seconds <= 0.0)
            return {};

        const auto whole = juce::roundToInt (seconds);
        return juce::String (whole / 60) + ":" + juce::String (whole % 60).paddedLeft ('0', 2);
    }

    juce::String sizeOf (juce::int64 bytes)
    {
        if (bytes <= 0)
            return {};

        return juce::String ((double) bytes / (1024.0 * 1024.0), 1) + " MB";
    }
}

//==============================================================================

class ArchiveComponent::ItemList final : public juce::ListBoxModel
{
public:
    explicit ItemList (ArchiveComponent& ownerToUse) : owner (ownerToUse) {}

    int getNumRows() override { return (int) owner.items.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) owner.items.size()))
            return;

        const auto& item = owner.items[(size_t) row];

        if (selected)
            g.fillAll (selectedColour);

        const auto licence = archive::licenceName (item.licenceUrl);
        auto area = juce::Rectangle<int> (0, 0, width, height).reduced (6, 0);

        g.setColour (licence.isEmpty() ? warningColour : juce::Colours::grey);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (licence.isEmpty() ? juce::String ("no licence given") : licence,
                    area.removeFromRight (130), juce::Justification::centredRight, true);

        g.setColour (juce::Colours::lightgrey);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (item.creator.isEmpty() ? item.title : item.title + "  -  " + item.creator,
                    area, juce::Justification::centredLeft, true);
    }

    void selectedRowsChanged (int row) override { owner.showItem (row); }

private:
    ArchiveComponent& owner;
};

class ArchiveComponent::TrackList final : public juce::ListBoxModel
{
public:
    explicit TrackList (ArchiveComponent& ownerToUse) : owner (ownerToUse) {}

    int getNumRows() override { return (int) owner.details.tracks.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) owner.details.tracks.size()))
            return;

        const auto& track = owner.details.tracks[(size_t) row];

        if (selected)
            g.fillAll (selectedColour);

        auto area = juce::Rectangle<int> (0, 0, width, height).reduced (6, 0);

        g.setColour (juce::Colours::grey);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (track.format + "   " + sizeOf (track.bytes), area.removeFromRight (150),
                    juce::Justification::centredRight, true);
        g.drawText (lengthOf (track.seconds), area.removeFromRight (50), juce::Justification::centredRight, true);
        g.drawText (track.number > 0 ? juce::String (track.number) : juce::String(), area.removeFromLeft (26),
                    juce::Justification::centredLeft, true);

        g.setColour (juce::Colours::lightgrey);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (track.artist.isEmpty() || track.artist == owner.details.creator ? track.title
                                                                                    : track.artist + "  -  " + track.title,
                    area, juce::Justification::centredLeft, true);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { owner.fetch (row, true); }
    void returnKeyPressed (int row) override { owner.fetch (row, true); }

private:
    ArchiveComponent& owner;
};

//==============================================================================

ArchiveComponent::ArchiveComponent (std::unique_ptr<ArchiveClient> clientToUse)
    : client (std::move (clientToUse)), folder (defaultFolder()),
      itemModel (std::make_unique<ItemList> (*this)), trackModel (std::make_unique<TrackList> (*this))
{
    searchBox.setTextToShowWhenEmpty ("Search the Internet Archive's music: an artist, a genre, a netlabel...",
                                      juce::Colours::grey);
    searchBox.onReturnKey = [this] { search(); };
    addAndMakeVisible (searchBox);

    licensedOnly.setToggleState (true, juce::dontSendNotification);
    licensedOnly.setTooltip ("Only items that say what may be done with them, such as a Creative Commons licence");
    addAndMakeVisible (licensedOnly);

    searchButton.onClick = [this] { search(); };
    addAndMakeVisible (searchButton);

    folderButton.setTooltip ("Where tracks are kept");
    folderButton.onClick = [this] { chooseFolder(); };
    addAndMakeVisible (folderButton);

    for (auto* label : { &status, &itemTitle, &itemLicence })
    {
        label->setColour (juce::Label::textColourId, juce::Colours::lightgrey);
        label->setFont (juce::FontOptions (13.0f));
        addAndMakeVisible (*label);
    }

    status.setColour (juce::Label::textColourId, juce::Colours::grey);
    itemTitle.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    itemLicence.setColour (juce::Label::textColourId, juce::Colours::grey);

    for (auto* link : { &pageLink, &licenceLink })
    {
        link->setFont (juce::FontOptions (13.0f), false, juce::Justification::centredLeft);
        link->setColour (juce::HyperlinkButton::textColourId, accentColour);
        addChildComponent (*link);
    }

    itemList.setModel (itemModel.get());
    trackList.setModel (trackModel.get());

    for (auto* list : { &itemList, &trackList })
    {
        list->setRowHeight (22);
        list->setColour (juce::ListBox::backgroundColourId, rowColour);
        addAndMakeVisible (*list);
    }

    loadButton.setTooltip ("Fetch the chosen track and put it on a deck that is not playing");
    loadButton.onClick = [this] { fetch (trackList.getSelectedRow(), true); };
    addAndMakeVisible (loadButton);

    downloadButton.setTooltip ("Fetch the chosen track into the library");
    downloadButton.onClick = [this] { fetch (trackList.getSelectedRow(), false); };
    addAndMakeVisible (downloadButton);

    setStatus ("Nothing is sent to the Internet Archive until you search. What you fetch is kept in "
               + folder.getFullPathName() + ". Each item says what may be done with it: check before you play it out.");
}

ArchiveComponent::~ArchiveComponent()
{
    itemList.setModel (nullptr);
    trackList.setModel (nullptr);
}

juce::File ArchiveComponent::defaultFolder()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory)
        .getChildFile ("OpenDJ").getChildFile ("Internet Archive");
}

void ArchiveComponent::setFolder (const juce::File& newFolder)
{
    folder = newFolder == juce::File() ? defaultFolder() : newFolder;
}

void ArchiveComponent::setStatus (const juce::String& text, bool problem)
{
    status.setText (text, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, problem ? warningColour : juce::Colours::grey);
}

void ArchiveComponent::search()
{
    const auto words = searchBox.getText().trim();

    if (words.isEmpty())
        return;

    setStatus ("Searching...");

    client->search (words, licensedOnly.getToggleState(),
                    [safe = juce::Component::SafePointer<ArchiveComponent> (this)]
                    (std::vector<archive::Item> found, int numFound, juce::String error)
    {
        if (safe == nullptr)
            return;

        if (error.isNotEmpty())
            return safe->setStatus (error, true);

        // The item shown belonged to the last search, so it goes with it, and
        // Load cannot fetch from something no longer listed.
        safe->items = std::move (found);
        safe->itemList.deselectAllRows();
        safe->clearItem();
        safe->itemList.updateContent();
        safe->itemList.repaint();
        safe->setStatus (numFound == 0 ? juce::String ("Nothing found.")
                                       : juce::String (numFound) + (numFound == 1 ? " item" : " items")
                                         + (numFound > (int) safe->items.size()
                                                ? ", the " + juce::String ((int) safe->items.size()) + " most downloaded shown."
                                                : juce::String (".")));
    });
}

void ArchiveComponent::clearItem()
{
    shownIdentifier.clear();
    details = {};
    trackList.deselectAllRows();
    trackList.updateContent();
    trackList.repaint();
    itemTitle.setText ({}, juce::dontSendNotification);
    itemLicence.setText ({}, juce::dontSendNotification);
    pageLink.setVisible (false);
    licenceLink.setVisible (false);
}

void ArchiveComponent::showItem (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) items.size()))
        return clearItem();

    const auto item = items[(size_t) row];
    shownIdentifier = item.identifier;
    details = {};
    trackList.updateContent();
    trackList.repaint();

    itemTitle.setText (item.title, juce::dontSendNotification);
    itemLicence.setText ("Loading...", juce::dontSendNotification);
    itemLicence.setColour (juce::Label::textColourId, juce::Colours::grey);
    pageLink.setURL (archive::pageUrl (item.identifier));
    pageLink.setVisible (true);
    licenceLink.setVisible (false);

    client->details (item.identifier, [safe = juce::Component::SafePointer<ArchiveComponent> (this), identifier = item.identifier]
                                      (archive::ItemDetails found, juce::String error)
    {
        if (safe == nullptr || safe->shownIdentifier != identifier)
            return;

        if (error.isNotEmpty())
        {
            safe->itemLicence.setText (error, juce::dontSendNotification);
            return;
        }

        safe->details = std::move (found);
        safe->trackList.updateContent();
        safe->trackList.repaint();

        const auto licence = archive::licenceName (safe->details.licenceUrl);
        safe->itemLicence.setText (licence.isEmpty() ? juce::String ("No licence given: whether it may be played out is not known.")
                                                     : "Licence: " + licence,
                                   juce::dontSendNotification);
        safe->itemLicence.setColour (juce::Label::textColourId, licence.isEmpty() ? warningColour : juce::Colours::grey);

        const juce::URL licenceUrl (safe->details.licenceUrl);
        const auto linkable = licenceUrl.getScheme() == "https" || licenceUrl.getScheme() == "http";
        safe->licenceLink.setURL (linkable ? licenceUrl : juce::URL());
        safe->licenceLink.setVisible (linkable);

        if (safe->details.tracks.empty())
            safe->setStatus ("This item has nothing a deck can play.");

        safe->resized();
    });
}

void ArchiveComponent::fetch (int row, bool load)
{
    if (! juce::isPositiveAndBelow (row, (int) details.tracks.size()) || shownIdentifier.isEmpty())
        return setStatus ("Choose a track first.");

    const auto track = details.tracks[(size_t) row];
    setStatus ("Fetching " + track.title + "...");

    client->download (shownIdentifier, track, folder,
                      [safe = juce::Component::SafePointer<ArchiveComponent> (this), title = track.title] (float progress)
                      {
                          if (safe != nullptr)
                              safe->setStatus ("Fetching " + title + "... " + juce::String (juce::roundToInt (progress * 100.0f)) + "%");
                      },
                      [safe = juce::Component::SafePointer<ArchiveComponent> (this), load] (juce::File file, juce::String error)
                      {
                          if (safe == nullptr)
                              return;

                          if (error.isNotEmpty())
                              return safe->setStatus (error, true);

                          safe->setStatus ("Kept in the downloads folder as " + file.getRelativePathFrom (safe->folder)
                                           + ". It joins the library once it has been analysed.");

                          if (safe->onDownloaded != nullptr)
                              safe->onDownloaded (safe->folder);

                          // Which deck is decided now, when it has arrived, so a
                          // track that took a while cannot land on one that has
                          // started playing meanwhile.
                          if (load && safe->onLoad != nullptr)
                              safe->onLoad (file);
                      });
}

void ArchiveComponent::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Where to keep tracks from the Internet Archive", folder);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<ArchiveComponent> (this)] (const juce::FileChooser& chosen)
    {
        if (safe == nullptr || chosen.getResult() == juce::File())
            return;

        safe->setFolder (chosen.getResult());
        safe->setStatus ("Tracks will be kept in " + safe->folder.getFullPathName());

        if (safe->onFolderChanged != nullptr)
            safe->onFolderChanged (safe->folder);
    });
}

void ArchiveComponent::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);
}

void ArchiveComponent::resized()
{
    auto area = getLocalBounds().reduced (8);

    auto top = area.removeFromTop (26);
    folderButton.setBounds (top.removeFromRight (84));
    top.removeFromRight (6);
    searchButton.setBounds (top.removeFromRight (80));
    top.removeFromRight (6);
    licensedOnly.setBounds (top.removeFromRight (160));
    top.removeFromRight (6);
    searchBox.setBounds (top);

    area.removeFromTop (4);
    status.setBounds (area.removeFromTop (20));
    area.removeFromTop (4);

    auto left = area.removeFromLeft (area.getWidth() * 45 / 100);
    itemList.setBounds (left);
    area.removeFromLeft (8);

    itemTitle.setBounds (area.removeFromTop (20));
    auto licenceRow = area.removeFromTop (20);
    pageLink.setBounds (licenceRow.removeFromRight (70));
    licenceLink.setBounds (licenceRow.removeFromRight (90));
    itemLicence.setBounds (licenceRow);
    area.removeFromTop (4);

    auto buttons = area.removeFromBottom (26);
    loadButton.setBounds (buttons.removeFromLeft (90));
    buttons.removeFromLeft (6);
    downloadButton.setBounds (buttons.removeFromLeft (100));
    area.removeFromBottom (6);
    trackList.setBounds (area);
}

} // namespace opendj
