/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <vector>

namespace opendj
{

/** Sends to a multicast group out of every network connection there is.

    Left to itself the system picks one, and it need not be the one with the
    lights on it: with a VPN on, it is the VPN. */
class MulticastSocket
{
public:
    /** False when it could not be sent anywhere at all. */
    bool write (const juce::String& group, int port, const juce::MemoryBlock& data);

    /** One thing that was sent back, if anything was, and who by. Returns how
        big it is, and does not wait. */
    int read (void* data, int size, juce::String& sender);

private:
    void findConnections();

    juce::Array<juce::IPAddress> addresses;
    std::vector<std::unique_ptr<juce::DatagramSocket>> sockets;
    juce::uint32 lastLook = 0;
};

} // namespace opendj
