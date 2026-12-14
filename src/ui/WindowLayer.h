/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace opendj::windowlayer
{

/** What the window holding a component is drawn into, such as CAMetalLayer on
    a Mac, or empty where that cannot be asked. A build asking for JUCE's Metal
    layer still gets the ordinary one on a Mac with no Metal device, and this
    is how to tell which it got. */
juce::String describe (juce::Component& component);

/** True when the window is drawn through JUCE's Metal layer, which paints only
    what changed. Measured for #48, redrawing at sixty frames a second is
    cheaper there than thirty is without it, and more than twice as dear as
    thirty on the ordinary layer, which repaints the union of every change. */
inline bool isMetal (juce::Component& component)
{
    return describe (component) == "CAMetalLayer";
}

#if ! JUCE_MAC
inline juce::String describe (juce::Component&) { return {}; }
#endif

} // namespace opendj::windowlayer
