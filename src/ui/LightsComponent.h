/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "light/LightController.h"

#include <functional>
#include <memory>

namespace opendj
{

/** The lights: the DMX sent from here behind one tab, and the lighting software
    that is told about the beat behind another. Everything takes effect as it is
    changed. */
class LightsComponent final : public juce::TabbedComponent
{
public:
    /** The window, which must be gone before the lights are. */
    static juce::DialogWindow* show (LightController& lights);

    explicit LightsComponent (LightController& lights);

    void paint (juce::Graphics& g) override;

private:
    class DmxTab;
    class SoftwareTab;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LightsComponent)
};

} // namespace opendj
