/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>

namespace opendj
{

/** Finding something on the local network by the kind of service it is, the way
    Bonjour and Avahi do. One question and its answers is all there is here, so
    nothing need be installed for it. */
namespace mdns
{
    /** The answer to who provides a service: where the port is known, the port,
        and otherwise the question to ask to be told it. */
    struct Answer
    {
        int port = 0;
        juce::MemoryBlock nextQuestion;
    };

    /** Asks who there is. `service` is like "_os2l._tcp". */
    juce::MemoryBlock question (const juce::String& service);

    /** Reads what came back, which anybody may have sent. Nothing when it is
        not an answer about this service. */
    std::optional<Answer> readAnswer (const void* data, size_t size, const juce::String& service);

    struct Found
    {
        juce::String host;
        int port = 0;
    };

    /** Asks and waits for up to a second and a half. `stop` is asked whether to
        give up sooner. */
    std::optional<Found> find (const juce::String& service, const std::function<bool()>& stop);
}

} // namespace opendj
