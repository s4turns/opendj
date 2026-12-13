/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/CoverArt.h"

#include "library/TagContainers.h"

namespace opendj
{

juce::MemoryBlock CoverArt::find (const juce::File& track)
{
    {
        juce::FileInputStream in (track);
        std::optional<TagPicture> picture;

        if (in.openedOk() && track.hasFileExtension ("mp3"))
        {
            if (const auto tag = Id3Tag::read (in))
                picture = tag->getPicture();
        }
        else if (in.openedOk() && track.hasFileExtension ("flac"))
        {
            if (const auto metadata = FlacMetadata::read (in))
                picture = metadata->getPicture();
        }

        if (picture.has_value() && ! picture->data.isEmpty())
            return picture->data;
    }

    for (const auto* name : { "cover", "folder", "front", "Cover", "Folder", "Front" })
    {
        for (const auto* extension : { ".jpg", ".jpeg", ".png" })
        {
            const auto file = track.getSiblingFile (juce::String (name) + extension);

            // Scans of a sleeve at printing size have been seen, and nobody
            // wants to wait for one.
            if (file.existsAsFile() && file.getSize() < 20 * 1024 * 1024)
            {
                juce::MemoryBlock data;

                if (file.loadFileAsData (data))
                    return data;
            }
        }
    }

    return {};
}

juce::Image CoverArt::decode (const juce::MemoryBlock& picture, int largestSide)
{
    if (picture.isEmpty())
        return {};

    const auto image = juce::ImageFileFormat::loadFrom (picture.getData(), picture.getSize());

    if (! image.isValid())
        return {};

    const auto side = juce::jmax (image.getWidth(), image.getHeight());

    if (side <= largestSide)
        return image;

    // In memory of its own: a thread in the background has no business with the
    // graphics card's.
    const auto scale = (double) largestSide / side;
    return juce::SoftwareImageType().convert (image).rescaled (juce::jmax (1, juce::roundToInt (image.getWidth() * scale)),
                           juce::jmax (1, juce::roundToInt (image.getHeight() * scale)),
                           juce::Graphics::highResamplingQuality);
}

juce::Image CoverArt::load (const juce::File& track, int largestSide)
{
    return decode (find (track), largestSide);
}

} // namespace opendj
