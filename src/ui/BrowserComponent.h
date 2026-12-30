/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "library/Library.h"
#include "library/LibraryScanner.h"
#include "ui/StemPrepareMenu.h"
#include "ui/TagEditorComponent.h"

#include "library/CollectionImport.h"
#include "library/PioneerExport.h"

#include <functional>
#include <vector>

namespace opendj
{

/** The track browser: folders down the side, a searchable, sortable track list,
    and the scanner's progress.

    The list is a view of one library query, re-run when the search, folder or
    sort order changes and, throttled, whenever the scanner writes. Rows are
    dragged onto the decks, double-clicked to load, or picked with the
    controller's browse encoder and load buttons.
*/
class BrowserComponent final : public juce::Component,
                               private juce::TableListBoxModel,
                               private juce::Timer
{
public:
    BrowserComponent (Library& libraryToUse, LibraryScanner& scannerToUse);
    ~BrowserComponent() override;

    /** Called with a file and a deck when the user asks for a load. A deck of
        -1 means "whichever is free", which is what a double-click means. */
    std::function<void (const juce::File&, int deck)> onLoad;

    /** Called after the right-click menu put a track in a playlist, so the
        playlist tab can show it. */
    std::function<void()> onPlaylistsChanged;

    /** What else to tell when a file's tags are written. */
    TagEditorComponent::Hooks tagHooks;

    /** Offers stems in the right-click menu, for the selection. */
    StemPrepareMenu stemPrepareMenu;

    /** The stem queue's line for the status, empty when it has nothing to say. */
    std::function<juce::String()> stemStatus;

    /** Every selected track. Message thread. */
    std::vector<juce::File> getSelectedFiles() const;

    /** The highlighted track, or an invalid file. Safe from any thread, so the
        controller's load button can ask on the MIDI thread. */
    juce::File getSelectedFile() const;

    /** Moves the highlight by a number of rows, negative for up. Message thread. */
    void moveSelection (int rows);

    /** Shows keys as Camelot numbers, 8A, or as notes, Am. */
    void setKeyNotation (bool camelot);

    /** Told when the Camelot button is pressed, so the decks can follow. */
    std::function<void (bool camelot)> onKeyNotationChanged;

    /** Colours each row's key by how it would mix with this one. An invalid key
        means nothing is playing, and the colours go. */
    void setHarmonicReference (const MusicalKey& key);

    /** The library's folders were changed from elsewhere, such as the
        Internet Archive tab adding its own, so the list is read again. */
    void foldersChanged() { refreshFolders(); }

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    // Track table
    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int width, int height, bool selected) override;
    void paintCell (juce::Graphics&, int row, int columnId, int width, int height, bool selected) override;
    void sortOrderChanged (int columnId, bool forwards) override;
    void cellDoubleClicked (int row, int columnId, const juce::MouseEvent&) override;
    void cellClicked (int row, int columnId, const juce::MouseEvent&) override;
    void selectedRowsChanged (int lastRowSelected) override;
    juce::String getCellTooltip (int row, int columnId) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>& selectedRows) override;

    // Folder list. Its own model object, because ListBoxModel and
    // TableListBoxModel both declare getNumRows() and one class cannot answer
    // the two lists differently.
    struct FolderListModel final : public juce::ListBoxModel
    {
        explicit FolderListModel (BrowserComponent& ownerToUse) : owner (ownerToUse) {}

        int getNumRows() override;
        void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
        void listBoxItemClicked (int row, const juce::MouseEvent&) override;

        BrowserComponent& owner;
    };

    void timerCallback() override;

    void requestRefresh();
    void refreshNow();
    void refreshFolders();
    void refreshStatus();
    void addFolderClicked();
    void removeFolderClicked();
    void importClicked();
    void exportClicked();
    void startExport (const pioneer::ExportOptions& options);
    void exportFinished (const pioneer::ExportResult& result, const juce::File& stick);
    void chooseImport (const juce::String& prompt, const juce::File& start, bool folder,
                       std::function<ImportedCollection (const juce::File&)> read);
    void editTags (const juce::File& file);
    juce::File folderForRow (int row) const;

    Library& library;
    LibraryScanner& scanner;

    juce::TextEditor searchBox;
    juce::TextButton addFolderButton { "Add folder..." };
    juce::TextButton removeFolderButton { "Remove" };
    juce::TextButton rescanButton { "Rescan" };
    juce::TextButton importButton { "Import..." };
    juce::TextButton exportButton { "Export..." };
    juce::TextButton camelotButton { "Camelot" };
    juce::Label statusLabel;

    bool camelotKeys = false;
    MusicalKey harmonicReference;

    // The library has the key as text, and the wheel's order is not that of any
    // text, so this sort is done here rather than in the query.
    bool sortByKey = false;
    bool keySortForwards = true;

    FolderListModel folderModel { *this };
    juce::ListBox folderList;
    juce::TableListBox table;

    std::vector<juce::File> folders;
    std::vector<TrackRecord> rows;
    LibraryQuery query;

    bool refreshPending = false;

    // An export to a stick runs on a thread of its own, its progress in the
    // status line.
    pioneer::Players exportPlayers = pioneer::Players::any;
    std::shared_ptr<pioneer::ExportProgress> exportProgress;
    std::unique_ptr<juce::Thread> exportThread;
    juce::String exportStickName;
    std::unique_ptr<juce::FileChooser> folderChooser, importChooser;

    mutable juce::CriticalSection selectionLock;
    juce::File selectedFile;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrowserComponent)
};

} // namespace opendj
