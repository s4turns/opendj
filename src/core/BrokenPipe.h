/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#if ! JUCE_WINDOWS
 #include <csignal>
#endif

namespace opendj
{

/** Makes writing to a connection the other end has closed an error that can be
    dealt with. Left alone it is a signal that ends the whole application, and
    JUCE's sockets leave it alone. Call before writing to one; any thread. */
inline void ignoreBrokenPipes() noexcept
{
   #if ! JUCE_WINDOWS
    static const bool ignored = [] { std::signal (SIGPIPE, SIG_IGN); return true; }();
    juce::ignoreUnused (ignored);
   #endif
}

} // namespace opendj
