/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/AudioEngine.h"

#include <array>
#include <memory>

namespace opendj
{

/** Setting up turntables with control records, one column a deck: which
    inputs, which speed, a meter and a scope to see the signal by, and a button
    that finds out the rest from the record itself.
*/
class TimecodeSetupComponent final : public juce::Component,
                                     private juce::Timer
{
public:
    explicit TimecodeSetupComponent (AudioEngine& engine);
    ~TimecodeSetupComponent() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Opens it in a window of its own. The window must be gone before the
        engine is. */
    static juce::DialogWindow* show (AudioEngine& engine);

private:
    class Column;

    void timerCallback() override;

    AudioEngine& engine;
    juce::Label explanation;
    std::array<std::unique_ptr<Column>, (size_t) AudioEngine::numDecks> columns;
};

} // namespace opendj
