/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "light/LightShow.h"

#include <functional>
#include <memory>

namespace opendj
{

/** A host and a port out of "host" or "host:port". */
struct NetworkAddress
{
    juce::String host;
    int port = 0;

    static NetworkAddress parse (const juce::String& text, int defaultPort);
};

/** One message for each of the ways there are to send a universe. */
namespace dmx
{
    constexpr int artNetPort = 6454;
    constexpr int sAcnPort = 5568;

    juce::MemoryBlock artNetPacket (const DmxFrame& frame, int universe, int sequence);

    /** Asks every Art-Net node on the network to say it is there. */
    juce::MemoryBlock artNetPoll();

    /** What a node calls itself, when this is it saying it is there. Empty
        when it is anything else. */
    juce::String artNetNodeName (const void* data, size_t size);

    /** `last` says that nothing more is coming. */
    juce::MemoryBlock sAcnPacket (const DmxFrame& frame, int universe, int sequence,
                                  const juce::Uuid& source, bool last);

    /** The address everything that listens to a universe listens to. */
    juce::String sAcnMulticast (int universe);

    /** For Enttec's DMX USB Pro, and what is made to be like it. */
    juce::MemoryBlock usbProMessage (const DmxFrame& frame);
}

struct ArtNetNode
{
    juce::String name, address;
};

/** Asks the network for Art-Net nodes and waits for them to answer, which
    takes up to three seconds. `stop` is asked whether to give up. */
std::vector<ArtNetNode> findArtNetNodes (juce::String& error, const std::function<bool()>& stop);

/** Somewhere for DMX to go. */
class DmxOutput
{
public:
    virtual ~DmxOutput() = default;

    /** Null when it cannot be opened, with the reason why. */
    static std::unique_ptr<DmxOutput> open (const LightSettings& settings, juce::String& error);

    /** False when it did not get there. */
    virtual bool send (const DmxFrame& frame) = 0;

    /** Puts the lights out, since most stay as they were last told to be. */
    virtual void goDark();

    /** Where this is going, for somebody to read. */
    virtual juce::String describe() const = 0;
};

} // namespace opendj
