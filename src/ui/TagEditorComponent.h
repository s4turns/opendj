/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "library/Library.h"
#include "library/TagWriter.h"

#include <functional>
#include <memory>
#include <optional>

namespace opendj
{

/** A window for putting a track's tags right: what it is called, how it is
    rated, and its cover.

    They go in the library, and unless told otherwise in the file as well, so
    that every other program sees them. A kind of file that cannot be written to
    has them in the library alone, and the window says so.
*/
class TagEditorComponent final : public juce::Component
{
public:
    /** A file is being written to, and has been: what is kept about it
        elsewhere, going by its size and date, has to be told. Called on
        whichever thread writes it. */
    struct Hooks
    {
        std::function<std::function<void()> (const juce::File&)> beforeWriting;
        std::function<void (const juce::File&)> saved;      ///< message thread
    };

    static void show (Library& library, const TrackRecord& track, const Hooks& hooks);

    TagEditorComponent (Library& library, const TrackRecord& track, const Hooks& hooks);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    struct Row
    {
        juce::Label label;
        juce::TextEditor editor;
    };

    void addRow (Row& row, const juce::String& name, const juce::String& text);
    void chooseCover();
    void setCover (const juce::Image& image);
    void save();
    void close();

    Library& library;
    const TrackRecord original;
    const Hooks hooks;

    Row title, artist, album, genre, key, comment;
    juce::Label ratingLabel, colourLabel, note;
    juce::ComboBox rating, colour;
    juce::ToggleButton inFileToo { "Save in the music file too" };

    juce::Image cover;
    juce::Rectangle<int> coverArea;
    juce::TextButton chooseButton { "Cover..." }, removeButton { "Remove" };
    std::optional<juce::MemoryBlock> newCover;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::TextButton saveButton { "Save" }, cancelButton { "Cancel" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TagEditorComponent)
};

} // namespace opendj
