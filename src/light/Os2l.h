/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/BeatPosition.h"
#include "light/LightSettings.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <vector>

namespace opendj
{

/** Open Sound to Light: how DJ software tells lighting software where the beat
    is, and presses its buttons. See os2l.org. */
namespace os2l
{
    struct Beat
    {
        juce::int64 number = 0;     ///< 0, 4 and 8 begin bars
        double bpm = 0.0;
        bool changed = false;       ///< not simply the one after the last
    };

    juce::String beatMessage (const Beat& beat);
    juce::String buttonMessage (const juce::String& name, bool down);
    juce::String commandMessage (int id, double percent);

    struct Feedback
    {
        juce::String name;
        bool on = false;
    };

    /** Takes every whole message off the front of what has come in, and returns
        the ones that say a button should be lit, or not. */
    std::vector<Feedback> takeFeedback (juce::String& received);

    /** Tells one beat from the next. */
    class BeatCounter
    {
    public:
        /** Given where the music is, often, whether a beat has just begun.

            A hand on the platter goes back and forth over the same beat, which
            is not the beat happening again. A loop going round is, and lands at
            the start of one. */
        std::optional<Beat> update (const BeatPosition& position, juce::uint32 milliseconds);

    private:
        int deck = -1;
        juce::int64 last = 0;
        double lastPosition = 0.0;
        double lastBpm = 0.0;
        bool changed = true;
        std::optional<juce::uint32> lastSent;
    };
}

/** The connection to lighting software, kept up for as long as it runs. */
class Os2lClient final : private juce::Thread
{
public:
    /** `address` is a host, a host:port, or empty to find one. The position is
        asked for on another thread. */
    Os2lClient (const juce::String& address, std::function<BeatPosition()> position);
    ~Os2lClient() override;

    bool isConnected() const noexcept { return connected.load (std::memory_order_relaxed); }

    /** A sentence about how it is going. */
    juce::String getStatus() const;

    void pressButton (const juce::String& name, bool down);
    void sendCommand (int id, double percent);

    /** Whether the lighting software says a button is on. */
    bool isLit (const juce::String& name) const;

    /** Where QLC+ listens, which does not say that it is there. */
    static constexpr int usualPort = 9996;

private:
    void run() override;
    bool connect (juce::StreamingSocket& socket);
    void converse (juce::StreamingSocket& socket);
    void setStatus (const juce::String& text);
    void queue (const juce::String& message);

    const juce::String address;
    const std::function<BeatPosition()> findPosition;

    std::atomic<bool> connected { false };

    mutable std::mutex mutex;
    juce::String status;
    juce::StringArray waiting;
    juce::StringArray lit;
};

} // namespace opendj
