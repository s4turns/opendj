/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "light/Os2l.h"

#include "core/BrokenPipe.h"
#include "light/DmxOutput.h"
#include "light/ServiceFinder.h"

#include <cmath>
#include <utility>

namespace opendj
{

namespace
{
    juce::String quoted (const juce::String& text) { return juce::JSON::toString (juce::var (text)); }

    /** Faster than any music. Anything quicker is a hand on the platter. */
    constexpr juce::uint32 leastMsBetweenBeats = 150;
}

juce::String os2l::beatMessage (const Beat& beat)
{
    return "{\"evt\":\"beat\",\"change\":" + juce::String (beat.changed ? "true" : "false")
         + ",\"pos\":" + juce::String (beat.number)
         + ",\"bpm\":" + juce::String (beat.bpm, 2) + "}";
}

juce::String os2l::buttonMessage (const juce::String& name, bool down)
{
    return "{\"evt\":\"btn\",\"name\":" + quoted (name) + ",\"state\":\"" + (down ? "on" : "off") + "\"}";
}

juce::String os2l::commandMessage (int id, double percent)
{
    return "{\"evt\":\"cmd\",\"id\":" + juce::String (id)
         + ",\"param\":" + juce::String (juce::jlimit (0.0, 100.0, percent), 1) + "}";
}

std::vector<os2l::Feedback> os2l::takeFeedback (juce::String& received)
{
    std::vector<Feedback> all;

    for (;;)
    {
        // Nothing sent has anything inside it, so the first bracket to close
        // is the end.
        const auto end = received.indexOfChar ('}');

        if (end < 0)
            break;

        const auto text = received.substring (0, end + 1).trim();
        received = received.substring (end + 1);

        // Anybody may have sent it, and brackets inside brackets without end
        // would have the parser run out of stack.
        if (text.length() > 1024 || text.containsChar ('[') || text.lastIndexOfChar ('{') != 0)
            continue;

        const auto message = juce::JSON::parse (text);

        if (message["evt"].toString() == "feedback" && message["name"].toString().isNotEmpty())
            all.push_back ({ message["name"].toString(), message["state"].toString() == "on" });
    }

    return all;
}

std::optional<os2l::Beat> os2l::BeatCounter::update (const BeatPosition& position, juce::uint32 milliseconds)
{
    if (position.deck < 0 || position.bpm <= 0.0 || ! std::isfinite (position.beat))
    {
        deck = -1;
        return {};
    }

    const auto number = (juce::int64) std::floor (position.beat);
    const auto before = std::exchange (lastPosition, position.beat);

    if (position.deck != deck)
    {
        // Part way through a beat, most likely, so the first is the next.
        deck = position.deck;
        last = number;
        changed = true;
        return {};
    }

    // Back to the start of the same one is a loop a beat long. Shorter loops
    // than that are no beat at all, and are left for the lighting software to
    // count through.
    if (number == last && before - position.beat < 0.75)
        return {};

    const auto forwards = number >= last;
    const auto atTheStart = position.beat - (double) number < 0.5;

    if (number != last + 1 || std::abs (position.bpm - lastBpm) > 0.05)
        changed = true;

    last = number;

    if ((! forwards && ! atTheStart) || (lastSent.has_value() && milliseconds - *lastSent < leastMsBetweenBeats))
    {
        changed = true;
        return {};
    }

    const Beat beat { number, position.bpm, changed };
    lastBpm = position.bpm;
    lastSent = milliseconds;
    changed = false;
    return beat;
}

//==============================================================================

Os2lClient::Os2lClient (const juce::String& addressToUse, std::function<BeatPosition()> position)
    : juce::Thread ("OS2L"), address (addressToUse.trim()), findPosition (std::move (position))
{
    startThread();
}

Os2lClient::~Os2lClient()
{
    // For as long as it takes: looking up a name cannot be hurried, and a
    // thread that is made to stop leaves whatever it held locked.
    stopThread (-1);
}

juce::String Os2lClient::getStatus() const
{
    std::lock_guard<std::mutex> lock (mutex);
    return status;
}

void Os2lClient::setStatus (const juce::String& text)
{
    std::lock_guard<std::mutex> lock (mutex);
    status = text;
}

bool Os2lClient::isLit (const juce::String& name) const
{
    std::lock_guard<std::mutex> lock (mutex);
    return lit.contains (name);
}

void Os2lClient::pressButton (const juce::String& name, bool down)
{
    if (name.isNotEmpty())
        queue (os2l::buttonMessage (name, down));
}

void Os2lClient::sendCommand (int id, double percent)
{
    queue (os2l::commandMessage (id, percent));
}

void Os2lClient::queue (const juce::String& message)
{
    // With nobody to hear it, it would only be late.
    if (! isConnected())
        return;

    std::lock_guard<std::mutex> lock (mutex);

    if (waiting.size() < 256)
        waiting.add (message);
}

void Os2lClient::run()
{
    ignoreBrokenPipes();

    while (! threadShouldExit())
    {
        juce::StreamingSocket socket;

        if (connect (socket))
        {
            {
                std::lock_guard<std::mutex> lock (mutex);
                waiting.clear();
                lit.clear();
            }

            connected.store (true, std::memory_order_relaxed);
            converse (socket);
            connected.store (false, std::memory_order_relaxed);

            if (! threadShouldExit())
                setStatus ("The lighting software has gone. Looking for it again.");
        }

        wait (2000);
    }
}

bool Os2lClient::connect (juce::StreamingSocket& socket)
{
    constexpr int timeoutMs = 1500;

    if (address.isNotEmpty())
    {
        const auto to = NetworkAddress::parse (address, usualPort);
        setStatus ("Connecting to " + to.host + ".");

        if (socket.connect (to.host, to.port, timeoutMs))
        {
            setStatus ("Connected to " + to.host + ".");
            return true;
        }

        setStatus ("Nothing answers at " + to.host + " on port " + juce::String (to.port) + ".");
        return false;
    }

    if (getStatus().isEmpty())
        setStatus ("Looking for lighting software.");

    if (const auto found = mdns::find ("_os2l._tcp", [this] { return threadShouldExit(); }))
    {
        if (socket.connect (found->host, found->port, timeoutMs))
        {
            setStatus ("Connected to " + found->host + ".");
            return true;
        }
    }

    if (threadShouldExit())
        return false;

    if (socket.connect ("127.0.0.1", usualPort, 300))
    {
        setStatus ("Connected to lighting software on this computer.");
        return true;
    }

    setStatus ("No lighting software found yet. If it is running, type its address.");
    return false;
}

void Os2lClient::converse (juce::StreamingSocket& socket)
{
    os2l::BeatCounter counter;
    juce::String received;

    const auto send = [&socket] (const juce::String& message)
    {
        const auto size = (int) message.getNumBytesAsUTF8();
        return socket.waitUntilReady (false, 500) == 1 && socket.write (message.toRawUTF8(), size) == size;
    };

    while (! threadShouldExit())
    {
        if (const auto beat = counter.update (findPosition(), juce::Time::getMillisecondCounter()))
            if (! send (os2l::beatMessage (*beat)))
                return;

        juce::StringArray messages;

        {
            std::lock_guard<std::mutex> lock (mutex);
            messages.swapWith (waiting);
        }

        for (const auto& message : messages)
            if (! send (message))
                return;

        if (const auto ready = socket.waitUntilReady (true, 0); ready < 0)
            return;
        else if (ready == 1)
        {
            char data[1024];
            const auto size = socket.read (data, sizeof (data), false);

            if (size <= 0)
                return;

            received << juce::String::fromUTF8 (data, size);

            for (const auto& feedback : os2l::takeFeedback (received))
            {
                std::lock_guard<std::mutex> lock (mutex);

                if (! feedback.on)
                    lit.removeString (feedback.name);
                else if (lit.size() < 256)
                    lit.addIfNotAlreadyThere (feedback.name);
            }

            // Whatever this is, it is not what was agreed on.
            if (received.length() > 8192)
                received.clear();
        }

        wait (4);
    }
}

} // namespace opendj
