/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/RealtimeStats.h"

#include <juce_core/juce_core.h>

#include <array>
#include <cstring>

namespace opendj::paintstats
{

/** What painting the window costs, for measuring (#48). Message thread only.

    Each named kind of work keeps how long it took and how many times it ran.
    It also keeps the gap between one run and the next for the first instance
    it saw, so the scrolling waveform of one deck says how often a new frame of
    it actually reached the screen, which a timer's rate does not. Off unless
    switched on, and then a clock read either side of each paint. */
struct Entry
{
    const char* name = nullptr;
    const void* tracked = nullptr;
    double lastStart = 0.0;
    DurationHistogram took;
    DurationHistogram gap;
};

inline bool enabled = false;

inline std::array<Entry, 16>& entries()
{
    static std::array<Entry, 16> all;
    return all;
}

inline double nowMicros() noexcept
{
    return (double) juce::Time::getHighResolutionTicks() * 1.0e6
         / (double) juce::Time::getHighResolutionTicksPerSecond();
}

inline Entry* find (const char* name) noexcept
{
    for (auto& entry : entries())
    {
        if (entry.name == nullptr)
        {
            entry.name = name;
            return &entry;
        }

        if (std::strcmp (entry.name, name) == 0)
            return &entry;
    }

    return nullptr;
}

/** Times its own lifetime as one run of the named work. */
class Scope
{
public:
    Scope (const char* name, const void* instance = nullptr) noexcept
    {
        if (! enabled)
            return;

        entry = find (name);
        start = nowMicros();

        if (entry == nullptr)
            return;

        if (entry->tracked == nullptr)
            entry->tracked = instance;

        if (instance == entry->tracked)
        {
            if (entry->lastStart > 0.0)
                entry->gap.add (start - entry->lastStart);

            entry->lastStart = start;
        }
    }

    ~Scope()
    {
        if (entry != nullptr)
            entry->took.add (nowMicros() - start);
    }

private:
    Entry* entry = nullptr;
    double start = 0.0;

    JUCE_DECLARE_NON_COPYABLE (Scope)
};

} // namespace opendj::paintstats
