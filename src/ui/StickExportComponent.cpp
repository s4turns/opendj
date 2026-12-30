/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/StickExportComponent.h"

namespace opendj
{

namespace
{
    const juce::Colour backgroundColour { 0xff1c1c22 };
    const juce::Colour fieldColour { 0xff15151a };
    const juce::Colour warningColour { 0xffe8a33c };

    constexpr int playersAny = 1;
    constexpr int playersNewer = 2;
    constexpr int otherFolder = 1000;
}

void StickExportComponent::show (Library& library, pioneer::Players lastPlayers, Start start)
{
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (new StickExportComponent (library, lastPlayers, std::move (start)));
    options.dialogTitle = "Export to USB for Pioneer DJ players";
    options.dialogBackgroundColour = backgroundColour;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

juce::Array<juce::File> StickExportComponent::findSticks()
{
    juce::Array<juce::File> found;

   #if JUCE_MAC
    // Every volume but the system's own, which is there as a link to "/".
    for (const auto& volume : juce::File ("/Volumes").findChildFiles (juce::File::findDirectories, false))
        if (! volume.isSymbolicLink() && ! volume.isHidden())
            found.add (volume);
   #elif JUCE_WINDOWS
    juce::Array<juce::File> roots;
    juce::File::findFileSystemRoots (roots);

    for (const auto& root : roots)
        if (root.isOnRemovableDrive() && root.isDirectory())
            found.add (root);
   #else
    const auto user = juce::SystemStats::getLogonName();

    for (const auto& base : { juce::File ("/media/" + user), juce::File ("/run/media/" + user), juce::File ("/media") })
        if (base.isDirectory())
            for (const auto& volume : base.findChildFiles (juce::File::findDirectories, false))
                if (volume.getFileName() != user && ! found.contains (volume))
                    found.add (volume);
   #endif

    return found;
}

StickExportComponent::StickExportComponent (Library& libraryToUse, pioneer::Players lastPlayers, Start startToUse)
    : library (libraryToUse), start (std::move (startToUse))
{
    const auto addLabel = [this] (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (label);
    };

    addLabel (stickLabel, "Stick");
    addLabel (whatLabel, "Export");
    addLabel (playersLabel, "For");

    stickBox.setTitle ("Stick");
    stickBox.onChange = [this] { stickChanged(); };
    addAndMakeVisible (stickBox);

    folderButton.setTooltip ("Export to any folder, such as the top of a stick this list does not show");
    folderButton.onClick = [this] { chooseFolder(); };
    addAndMakeVisible (folderButton);

    wholeLibrary.setRadioGroupId (1);
    somePlaylists.setRadioGroupId (1);
    wholeLibrary.setToggleState (true, juce::dontSendNotification);
    wholeLibrary.onClick = somePlaylists.onClick = [this] { updateState(); };
    addAndMakeVisible (wholeLibrary);
    addAndMakeVisible (somePlaylists);

    playlists = library.getPlaylists();

    for (const auto& playlist : playlists)
    {
        auto toggle = std::make_unique<juce::ToggleButton> (
            playlist.name + "  (" + juce::String (playlist.numTracks) + (playlist.numTracks == 1 ? " track)" : " tracks)"));
        toggle->onClick = [this] { updateState(); };
        playlistHolder.addAndMakeVisible (*toggle);
        playlistToggles.push_back (std::move (toggle));
    }

    playlistView.setViewedComponent (&playlistHolder, false);
    playlistView.setScrollBarsShown (true, false);
    addAndMakeVisible (playlistView);

    playersBox.setTitle ("Players");
    playersBox.addItem ("Any player that reads rekordbox sticks: FLAC and ALAC go as WAV", playersAny);
    playersBox.addItem ("CDJ-3000, CDJ-2000NXS2 or CDJ-TOUR1: FLAC and ALAC go as they are", playersNewer);
    playersBox.setSelectedId (lastPlayers == pioneer::Players::newer ? playersNewer : playersAny, juce::dontSendNotification);
    addAndMakeVisible (playersBox);

    note.setJustificationType (juce::Justification::topLeft);
    note.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (note);

    exportButton.onClick = [this] { startExport(); };
    cancelButton.onClick = [this] { close(); };
    addAndMakeVisible (exportButton);
    addAndMakeVisible (cancelButton);

    refreshSticks();
    setSize (560, 430);
}

void StickExportComponent::refreshSticks (const juce::File& select)
{
    sticks = findSticks();
    stickBox.clear (juce::dontSendNotification);

    for (int i = 0; i < sticks.size(); ++i)
        stickBox.addItem (sticks[i].getFileName().isNotEmpty() ? sticks[i].getFileName() : sticks[i].getFullPathName(), i + 1);

    if (chosenFolder != juce::File())
        stickBox.addItem (chosenFolder.getFullPathName(), otherFolder);

    if (select != juce::File())
        stickBox.setSelectedId (select == chosenFolder ? otherFolder : sticks.indexOf (select) + 1, juce::dontSendNotification);
    else if (! sticks.isEmpty())
        stickBox.setSelectedId (1, juce::dontSendNotification);

    stickBox.setTextWhenNothingSelected (sticks.isEmpty() ? "No stick found: plug one in, or choose a folder" : "Choose a stick");
    stickChanged();
}

juce::File StickExportComponent::selectedStick() const
{
    const auto id = stickBox.getSelectedId();

    if (id == otherFolder)
        return chosenFolder;

    return id > 0 && id <= sticks.size() ? sticks[id - 1] : juce::File();
}

void StickExportComponent::stickChanged()
{
    updateState();
}

void StickExportComponent::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose the stick, or the folder to export to");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<StickExportComponent> (this)] (const juce::FileChooser& c)
    {
        if (safe == nullptr || ! c.getResult().isDirectory())
            return;

        safe->chosenFolder = c.getResult();
        safe->refreshSticks (safe->chosenFolder);
    });
}

void StickExportComponent::updateState()
{
    const auto stick = selectedStick();
    const auto refusal = stick != juce::File() ? pioneer::StickExport::refusalFor (stick) : juce::String();
    const auto formatNote = stick != juce::File() && refusal.isEmpty() ? pioneer::StickExport::formatNoteFor (stick) : juce::String();

    for (auto& toggle : playlistToggles)
        toggle->setEnabled (somePlaylists.getToggleState());

    auto anyChosen = wholeLibrary.getToggleState();

    for (const auto& toggle : playlistToggles)
        anyChosen = anyChosen || toggle->getToggleState();

    juce::String text;

    if (stick == juce::File())
        text = "Choose the stick to export to.";
    else if (refusal.isNotEmpty())
        text = refusal;
    else if (formatNote.isNotEmpty())
        text = formatNote;
    else if (stick.getChildFile ("PIONEER").getChildFile (pioneer::StickExport::manifestName).existsAsFile())
        text = "OpenDJ has exported to this stick before. Tracks that have not changed are kept, and what is "
               "no longer exported is removed. Nothing else on the stick is touched.";
    else
        text = "The music goes in Contents, the library in PIONEER. Nothing else on the stick is touched.";

    note.setText (text, juce::dontSendNotification);
    note.setColour (juce::Label::textColourId, refusal.isNotEmpty() || formatNote.isNotEmpty() ? warningColour : juce::Colours::grey);

    exportButton.setEnabled (stick != juce::File() && refusal.isEmpty() && anyChosen);
}

void StickExportComponent::startExport()
{
    pioneer::ExportOptions options;
    options.stick = selectedStick();
    options.players = playersBox.getSelectedId() == playersNewer ? pioneer::Players::newer : pioneer::Players::any;
    options.wholeLibrary = wholeLibrary.getToggleState();

    for (size_t i = 0; i < playlistToggles.size(); ++i)
        if (playlistToggles[i]->getToggleState())
            options.playlists.push_back (playlists[i].id);

    if (start != nullptr)
        start (options);

    close();
}

void StickExportComponent::close()
{
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0);
}

void StickExportComponent::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);
    g.setColour (fieldColour);
    g.fillRect (playlistView.getBounds());
}

void StickExportComponent::resized()
{
    auto area = getLocalBounds().reduced (16);
    constexpr int labelWidth = 60;
    constexpr int rowHeight = 26;

    auto row = area.removeFromTop (rowHeight);
    stickLabel.setBounds (row.removeFromLeft (labelWidth));
    row.removeFromLeft (8);
    folderButton.setBounds (row.removeFromRight (80));
    row.removeFromRight (6);
    stickBox.setBounds (row);

    area.removeFromTop (12);
    row = area.removeFromTop (rowHeight);
    whatLabel.setBounds (row.removeFromLeft (labelWidth));
    row.removeFromLeft (8);
    wholeLibrary.setBounds (row);

    row = area.removeFromTop (rowHeight);
    row.removeFromLeft (labelWidth + 8);
    somePlaylists.setBounds (row);

    auto buttons = area.removeFromBottom (rowHeight);
    cancelButton.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    exportButton.setBounds (buttons.removeFromRight (90));
    area.removeFromBottom (10);

    note.setBounds (area.removeFromBottom (48).withTrimmedLeft (labelWidth + 8));
    area.removeFromBottom (6);

    row = area.removeFromBottom (rowHeight);
    playersLabel.setBounds (row.removeFromLeft (labelWidth));
    row.removeFromLeft (8);
    playersBox.setBounds (row);
    area.removeFromBottom (10);

    area.removeFromLeft (labelWidth + 8);
    playlistView.setBounds (area);

    const auto width = playlistView.getMaximumVisibleWidth();
    playlistHolder.setSize (width, juce::jmax (1, (int) playlistToggles.size() * 24 + 4));

    for (size_t i = 0; i < playlistToggles.size(); ++i)
        playlistToggles[i]->setBounds (6, 2 + (int) i * 24, width - 12, 24);
}

} // namespace opendj
