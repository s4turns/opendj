/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "library/Library.h"
#include "library/PioneerExport.h"

#include <functional>
#include <memory>

namespace opendj
{

/** The window that sets up an export to a USB stick for Pioneer DJ players:
    which stick, the whole library or some playlists, and which players it has
    to work on. It says before anything is written if the stick will not do,
    and hands the choice back for the export to run without it. */
class StickExportComponent final : public juce::Component
{
public:
    using Start = std::function<void (const pioneer::ExportOptions&)>;

    static void show (Library& library, pioneer::Players lastPlayers, Start start);

    StickExportComponent (Library& library, pioneer::Players lastPlayers, Start start);

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Removable volumes, as best each system can say. */
    static juce::Array<juce::File> findSticks();

private:
    void refreshSticks (const juce::File& select = {});
    void stickChanged();
    void chooseFolder();
    void updateState();
    void startExport();
    void close();
    juce::File selectedStick() const;

    Library& library;
    const Start start;

    juce::Label stickLabel, whatLabel, playersLabel, note;
    juce::ComboBox stickBox, playersBox;
    juce::TextButton folderButton { "Folder..." };
    juce::ToggleButton wholeLibrary { "The whole library" }, somePlaylists { "These playlists:" };

    juce::Viewport playlistView;
    juce::Component playlistHolder;
    std::vector<std::unique_ptr<juce::ToggleButton>> playlistToggles;
    std::vector<PlaylistInfo> playlists;

    juce::Array<juce::File> sticks;
    juce::File chosenFolder;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::TextButton exportButton { "Export" }, cancelButton { "Cancel" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StickExportComponent)
};

} // namespace opendj
