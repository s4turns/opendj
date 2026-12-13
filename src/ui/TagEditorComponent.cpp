/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/TagEditorComponent.h"

#include "library/CoverArt.h"
#include "ui/TrackColours.h"

namespace opendj
{

namespace
{
    constexpr int coverPixels = 360;
    constexpr int otherColour = 1000;

    const juce::Colour backgroundColour { 0xff1c1c22 };
    const juce::Colour fieldColour { 0xff15151a };
}

void TagEditorComponent::show (Library& library, const TrackRecord& track, const Hooks& hooks)
{
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (new TagEditorComponent (library, track, hooks));
    options.dialogTitle = "Edit tags";
    options.dialogBackgroundColour = backgroundColour;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

TagEditorComponent::TagEditorComponent (Library& libraryToUse, const TrackRecord& track, const Hooks& hooksToUse)
    : library (libraryToUse), original (track), hooks (hooksToUse)
{
    addRow (title, "Title", track.title);
    addRow (artist, "Artist", track.artist);
    addRow (album, "Album", track.album);
    addRow (genre, "Genre", track.genre);
    addRow (key, "Key", track.key);
    addRow (comment, "Comment", track.comment);

    const auto addChoice = [this] (juce::Label& label, juce::ComboBox& box, const juce::String& name)
    {
        label.setText (name, juce::dontSendNotification);
        label.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (label);
        box.setTitle (name);
        addAndMakeVisible (box);
    };

    addChoice (ratingLabel, rating, "Rating");
    rating.addItem ("None", 1);

    for (int stars = 1; stars <= 5; ++stars)
        rating.addItem (juce::String::repeatedString (juce::String::fromUTF8 ("\xe2\x98\x85"), stars), stars + 1);

    rating.setSelectedId (track.rating + 1, juce::dontSendNotification);

    addChoice (colourLabel, colour, "Colour");
    colour.addItem ("None", 1);
    colour.setSelectedId (1, juce::dontSendNotification);

    for (size_t i = 0; i < trackColours.size(); ++i)
    {
        colour.addItem (trackColours[i].name, (int) i + 2);

        if (trackColours[i].argb == track.colour)
            colour.setSelectedId ((int) i + 2, juce::dontSendNotification);
    }

    if (track.colour != 0 && colour.getSelectedId() == 1)
    {
        colour.addItem ("As it is", otherColour);
        colour.setSelectedId (otherColour, juce::dontSendNotification);
    }

    const auto writable = TagWriter::canWrite (track.file);

    inFileToo.setToggleState (writable, juce::dontSendNotification);
    inFileToo.setEnabled (writable);
    inFileToo.onClick = [this]
    {
        // A cover is kept in the file or not at all.
        chooseButton.setEnabled (inFileToo.getToggleState());
        removeButton.setEnabled (inFileToo.getToggleState() && cover.isValid());
    };
    addAndMakeVisible (inFileToo);

    note.setText (writable ? "The rating and colour are kept in the library only."
                           : "OpenDJ writes to MP3 and FLAC files. For this one everything is kept in the library only.",
                  juce::dontSendNotification);
    note.setFont (juce::FontOptions (12.0f));
    note.setColour (juce::Label::textColourId, juce::Colours::grey);
    addAndMakeVisible (note);

    chooseButton.onClick = [this] { chooseCover(); };
    chooseButton.setEnabled (writable);
    addAndMakeVisible (chooseButton);

    removeButton.onClick = [this] { newCover = juce::MemoryBlock(); setCover ({}); };
    removeButton.setEnabled (false);
    addAndMakeVisible (removeButton);

    saveButton.onClick = [this] { save(); };
    addAndMakeVisible (saveButton);

    cancelButton.onClick = [this] { close(); };
    addAndMakeVisible (cancelButton);

    setSize (640, 310);

    juce::Thread::launch ([safe = juce::Component::SafePointer<TagEditorComponent> (this), file = track.file]
    {
        const auto image = CoverArt::load (file, coverPixels);

        juce::MessageManager::callAsync ([safe, image]
        {
            if (safe != nullptr && ! safe->newCover.has_value())
                safe->setCover (image);
        });
    });
}

void TagEditorComponent::addRow (Row& row, const juce::String& name, const juce::String& text)
{
    row.label.setText (name, juce::dontSendNotification);
    row.label.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (row.label);

    row.editor.setTitle (name);
    row.editor.setText (text, false);
    row.editor.setColour (juce::TextEditor::backgroundColourId, fieldColour);
    row.editor.onReturnKey = [this] { save(); };
    addAndMakeVisible (row.editor);
}

void TagEditorComponent::setCover (const juce::Image& image)
{
    cover = image;
    removeButton.setEnabled (cover.isValid() && inFileToo.getToggleState());
    repaint();
}

void TagEditorComponent::chooseCover()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a cover", original.file.getParentDirectory(), "*.jpg;*.jpeg;*.png");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<TagEditorComponent> (this)] (const juce::FileChooser& result)
    {
        juce::MemoryBlock data;

        if (safe == nullptr || ! result.getResult().existsAsFile() || ! result.getResult().loadFileAsData (data))
            return;

        const auto image = CoverArt::decode (data, coverPixels);

        if (! image.isValid())
        {
            safe->note.setText ("That is not a picture OpenDJ can read.", juce::dontSendNotification);
            return;
        }

        safe->newCover = data;
        safe->setCover (image);
    });
}

void TagEditorComponent::save()
{
    if (! saveButton.isEnabled())
        return;

    auto edited = original;
    TagEdit edit;

    // Only what was changed is written. Anything else in the file may say more
    // than what is shown here, such as several artists rather than one line.
    const auto take = [] (Row& row, juce::String& field, std::optional<juce::String>& change)
    {
        if (const auto text = row.editor.getText().trim(); text != field)
        {
            field = text;
            change = text;
        }
    };

    take (title, edited.title, edit.title);
    take (artist, edited.artist, edit.artist);
    take (album, edited.album, edit.album);
    take (genre, edited.genre, edit.genre);
    take (key, edited.key, edit.key);
    take (comment, edited.comment, edit.comment);
    edit.cover = newCover;

    edited.rating = rating.getSelectedId() - 1;

    if (const auto id = colour.getSelectedId(); id != otherColour)
        edited.colour = id >= 2 ? trackColours[(size_t) id - 2].argb : 0;

    const auto tagsChanged = edit.title || edit.artist || edit.album || edit.genre || edit.key;
    const auto writeFile = inFileToo.getToggleState() && (tagsChanged || edit.comment || edit.cover);

    // What was kept out of the file before goes in with the rest, since from
    // here on the file is what is gone by.
    if (writeFile && original.tagsEdited)
    {
        edit.title = edited.title;
        edit.artist = edited.artist;
        edit.album = edited.album;
        edit.genre = edited.genre;
        edit.key = edited.key;
    }

    saveButton.setEnabled (false);
    saveButton.setButtonText ("Saving...");

    // The whole file is read and written, and it may be on a slow disk.
    juce::Thread::launch ([safe = juce::Component::SafePointer<TagEditorComponent> (this), &target = library,
                           callbacks = hooks, edited, edit, tagsChanged, writeFile]
    {
        auto result = juce::Result::ok();

        if (writeFile || tagsChanged)
        {
            std::function<void()> afterWriting;

            if (writeFile && callbacks.beforeWriting != nullptr)
                afterWriting = callbacks.beforeWriting (edited.file);

            result = TagWriter::save (target, edited, edit, writeFile);

            if (result.wasOk() && afterWriting != nullptr)
                afterWriting();
        }

        if (result.wasOk() && ! target.setTrackDetails (edited.file, edited.rating, edited.colour, edited.comment))
            result = juce::Result::fail ("The track is no longer in the library.");

        juce::MessageManager::callAsync ([safe, callbacks, result, file = edited.file]
        {
            if (result.wasOk() && callbacks.saved != nullptr)
                callbacks.saved (file);

            if (safe != nullptr)
            {
                safe->saveButton.setEnabled (true);
                safe->saveButton.setButtonText ("Save");

                if (result.wasOk())
                    safe->close();
            }

            if (result.failed())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Edit tags",
                                                        file.getFileName() + " was not changed.\n\n" + result.getErrorMessage());
        });
    });
}

void TagEditorComponent::close()
{
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0);
}

void TagEditorComponent::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);
    g.setColour (fieldColour);
    g.fillRect (coverArea);

    if (cover.isValid())
    {
        g.drawImage (cover, coverArea.toFloat(), juce::RectanglePlacement::centred);
    }
    else
    {
        g.setColour (juce::Colours::dimgrey);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText ("No cover", coverArea, juce::Justification::centred);
    }
}

void TagEditorComponent::resized()
{
    auto area = getLocalBounds().reduced (14);

    auto buttons = area.removeFromBottom (28);
    saveButton.setBounds (buttons.removeFromRight (100));
    buttons.removeFromRight (8);
    cancelButton.setBounds (buttons.removeFromRight (100));
    inFileToo.setBounds (buttons.removeFromLeft (230));

    area.removeFromBottom (4);
    note.setBounds (area.removeFromBottom (20));
    area.removeFromBottom (6);

    auto side = area.removeFromLeft (180);
    coverArea = side.removeFromTop (180);
    side.removeFromTop (6);
    auto coverButtons = side.removeFromTop (26);
    chooseButton.setBounds (coverButtons.removeFromLeft (87));
    removeButton.setBounds (coverButtons.removeFromRight (87));

    for (auto* row : { &title, &artist, &album, &genre, &key, &comment })
    {
        auto line = area.removeFromTop (26);
        row->label.setBounds (line.removeFromLeft (80));
        row->editor.setBounds (line);
        area.removeFromTop (6);
    }

    auto line = area.removeFromTop (26);
    ratingLabel.setBounds (line.removeFromLeft (80));
    rating.setBounds (line.removeFromLeft (120));
    colourLabel.setBounds (line.removeFromLeft (80));
    colour.setBounds (line);
}

} // namespace opendj
