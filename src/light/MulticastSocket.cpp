/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

// Ahead of anything that might bring in the windows.h it does not get on with.
#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
#else
 #include <arpa/inet.h>
 #include <netinet/in.h>
 #include <sys/socket.h>
#endif

#include "light/MulticastSocket.h"

namespace opendj
{

namespace
{
    /** A cable plugged in, or a network joined, is found within this long. */
    constexpr juce::uint32 msBetweenLooks = 5000;

    bool sendFrom (const juce::DatagramSocket& socket, const juce::IPAddress& address)
    {
        in_addr from {};

        if (inet_pton (AF_INET, address.toString().toRawUTF8(), &from) != 1)
            return false;

       #if JUCE_WINDOWS
        const auto handle = (SOCKET) socket.getRawSocketHandle();
       #else
        const auto handle = socket.getRawSocketHandle();
       #endif

        return ::setsockopt (handle, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*> (&from), sizeof (from)) == 0;
    }
}

void MulticastSocket::findConnections()
{
    const auto now = juce::Time::getMillisecondCounter();

    if (! sockets.empty() && now - lastLook < msBetweenLooks)
        return;

    lastLook = now;

    juce::Array<juce::IPAddress> found;

    // Some of what Windows lists are groups themselves.
    for (const auto& address : juce::IPAddress::getAllAddresses (false))
        if (! address.isNull() && address.address[0] < 224)
            found.addIfNotAlreadyThere (address);

    found.addIfNotAlreadyThere (juce::IPAddress::local());

    if (! sockets.empty() && found == addresses)
        return;

    addresses = found;
    sockets.clear();

    for (const auto& address : addresses)
    {
        auto socket = std::make_unique<juce::DatagramSocket>();

        if (socket->bindToPort (0) && sendFrom (*socket, address))
            sockets.push_back (std::move (socket));
    }
}

bool MulticastSocket::write (const juce::String& group, int port, const juce::MemoryBlock& data)
{
    findConnections();
    auto sent = false;

    // Some may lead nowhere. That is for the others to make up for.
    for (auto& socket : sockets)
        sent = socket->write (group, port, data.getData(), (int) data.getSize()) == (int) data.getSize() || sent;

    return sent;
}

int MulticastSocket::read (void* data, int size, juce::String& sender)
{
    for (auto& socket : sockets)
    {
        int port = 0;

        if (socket->waitUntilReady (true, 0) == 1)
            if (const auto got = socket->read (data, size, false, sender, port); got > 0)
                return got;
    }

    return 0;
}

} // namespace opendj
