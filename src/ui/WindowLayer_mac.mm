/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/WindowLayer.h"

#import <AppKit/AppKit.h>

namespace opendj::windowlayer
{

juce::String describe (juce::Component& component)
{
    auto* peer = component.getPeer();

    if (peer == nullptr)
        return {};

    auto* view = static_cast<NSView*> (peer->getNativeHandle());

    if (view == nil || view.layer == nil)
        return {};

    return juce::String ([[view.layer class] description].UTF8String);
}

} // namespace opendj::windowlayer
