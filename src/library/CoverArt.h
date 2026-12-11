/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_graphics/juce_graphics.h>

namespace opendj
{

/** The picture that goes with a track. */
class CoverArt
{
public:
    /** The picture inside a file, MP3 or FLAC, or failing that one by a usual
        name in the same folder. Empty when there is neither. Reads from disk,
        so not on the message thread. */
    static juce::MemoryBlock find (const juce::File& track);

    /** The same as an image no bigger than this either way, or a null one. */
    static juce::Image load (const juce::File& track, int largestSide);

    static juce::Image decode (const juce::MemoryBlock& picture, int largestSide);
};

} // namespace opendj
