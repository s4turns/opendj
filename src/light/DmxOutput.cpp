/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "light/DmxOutput.h"

#include "light/MulticastSocket.h"
#include "light/SerialPort.h"

#include <algorithm>
#include <cstring>

namespace opendj
{

namespace
{
    constexpr int artDmx = 0x5000;
    constexpr int artPoll = 0x2000;
    constexpr int artPollReply = 0x2100;
    constexpr int artNetVersion = 14;

    const char artNetId[8] = { 'A', 'r', 't', '-', 'N', 'e', 't', 0 };

    void writeArtNetHeader (juce::MemoryOutputStream& out, int opcode)
    {
        out.write (artNetId, sizeof (artNetId));
        out.writeShort ((short) opcode);                    // low byte first
        out.writeShortBigEndian (artNetVersion);            // high byte first
    }

    /** The length of everything from here on, as ACN writes one. */
    void writeAcnLength (juce::MemoryOutputStream& out, size_t length)
    {
        out.writeShortBigEndian ((short) (0x7000 | length));
    }
}

NetworkAddress NetworkAddress::parse (const juce::String& text, int defaultPort)
{
    NetworkAddress address { text.trim(), defaultPort };

    // One colon is a port. More are an IPv6 address.
    if (const auto colon = address.host.indexOfChar (':'); colon >= 0 && colon == address.host.lastIndexOfChar (':'))
    {
        const auto port = address.host.substring (colon + 1).getIntValue();
        address.host = address.host.substring (0, colon).trim();

        if (port > 0 && port < 65536)
            address.port = port;
    }

    // Lights are spoken to over IPv4, which is not the first answer to this.
    if (address.host.equalsIgnoreCase ("localhost"))
        address.host = "127.0.0.1";

    return address;
}

juce::MemoryBlock dmx::artNetPacket (const DmxFrame& frame, int universe, int sequence)
{
    juce::MemoryOutputStream out;
    writeArtNetHeader (out, artDmx);
    out.writeByte ((char) sequence);
    out.writeByte (0);                                      // the physical port it came from
    out.writeByte ((char) (universe & 0xff));
    out.writeByte ((char) ((universe >> 8) & 0x7f));
    out.writeShortBigEndian ((short) frame.size());
    out.write (frame.data(), frame.size());
    return out.getMemoryBlock();
}

juce::MemoryBlock dmx::artNetPoll()
{
    juce::MemoryOutputStream out;
    writeArtNetHeader (out, artPoll);
    out.writeByte (0);                                      // answer once, and no more
    out.writeByte (0);                                      // no diagnostics
    return out.getMemoryBlock();
}

juce::String dmx::artNetNodeName (const void* data, size_t size)
{
    constexpr size_t shortName = 26, longName = 44, end = 108;
    const auto* bytes = static_cast<const juce::uint8*> (data);

    if (size < end || std::memcmp (data, artNetId, sizeof (artNetId)) != 0
        || (bytes[8] | bytes[9] << 8) != artPollReply)
        return {};

    const auto text = [bytes] (size_t start, size_t length)
    {
        juce::String result;

        for (size_t i = 0; i < length && bytes[start + i] != 0; ++i)
            if (bytes[start + i] >= 32 && bytes[start + i] < 127)
                result << (char) bytes[start + i];

        return result.trim();
    };

    const auto name = text (longName, end - longName);
    const auto brief = text (shortName, longName - shortName);
    return name.isNotEmpty() ? name : brief.isNotEmpty() ? brief : juce::String ("Art-Net node");
}

juce::MemoryBlock dmx::sAcnPacket (const DmxFrame& frame, int universe, int sequence, const juce::Uuid& source, bool last)
{
    constexpr size_t total = 638, rootStart = 16, framingStart = 38, dmpStart = 115;

    juce::MemoryOutputStream out;

    // Root layer
    out.writeShortBigEndian (0x0010);
    out.writeShortBigEndian (0);
    out.write ("ASC-E1.17\0\0\0", 12);
    writeAcnLength (out, total - rootStart);
    out.writeIntBigEndian (4);                              // E1.31 data
    out.write (source.getRawData(), 16);

    // Framing layer
    writeAcnLength (out, total - framingStart);
    out.writeIntBigEndian (2);                              // a data packet
    char name[64] = "OpenDJ";
    out.write (name, sizeof (name));
    out.writeByte (100);                                    // the usual priority
    out.writeShortBigEndian (0);                            // not synchronised
    out.writeByte ((char) sequence);
    out.writeByte (last ? 0x40 : 0);
    out.writeShortBigEndian ((short) universe);

    // DMP layer
    writeAcnLength (out, total - dmpStart);
    out.writeByte (2);                                      // set property
    out.writeByte ((char) 0xa1);
    out.writeShortBigEndian (0);
    out.writeShortBigEndian (1);
    out.writeShortBigEndian ((short) (frame.size() + 1));
    out.writeByte (0);                                      // DMX start code
    out.write (frame.data(), frame.size());

    jassert (out.getDataSize() == total);
    return out.getMemoryBlock();
}

juce::String dmx::sAcnMulticast (int universe)
{
    return "239.255." + juce::String ((universe >> 8) & 0xff) + "." + juce::String (universe & 0xff);
}

juce::MemoryBlock dmx::usbProMessage (const DmxFrame& frame)
{
    const auto length = frame.size() + 1;

    juce::MemoryOutputStream out;
    out.writeByte (0x7e);
    out.writeByte (6);                                      // send DMX
    out.writeShort ((short) length);                        // low byte first
    out.writeByte (0);                                      // DMX start code
    out.write (frame.data(), frame.size());
    out.writeByte ((char) 0xe7);
    return out.getMemoryBlock();
}

//==============================================================================

std::vector<ArtNetNode> findArtNetNodes (juce::String& error, const std::function<bool()>& stop)
{
    std::vector<ArtNetNode> nodes;
    juce::DatagramSocket socket (true);

    // Nodes answer to this port whichever one they were asked from.
    if (! socket.bindToPort (dmx::artNetPort))
    {
        error = "Another program on this computer is using Art-Net, so nodes cannot be looked for.";
        return nodes;
    }

    const auto poll = dmx::artNetPoll();
    juce::Array<juce::IPAddress> addresses { juce::IPAddress::broadcast() };

    for (const auto& address : juce::IPAddress::getAllAddresses (false))
        if (const auto broadcast = juce::IPAddress::getInterfaceBroadcastAddress (address); ! broadcast.isNull())
            addresses.addIfNotAlreadyThere (broadcast);

    auto sent = false;

    for (const auto& address : addresses)
        sent = socket.write (address.toString(), dmx::artNetPort, poll.getData(), (int) poll.getSize()) > 0 || sent;

    if (! sent)
    {
        error = "The network cannot be reached.";
        return nodes;
    }

    const auto end = juce::Time::getMillisecondCounter() + 3000;

    while (juce::Time::getMillisecondCounter() < end && ! stop())
    {
        if (socket.waitUntilReady (true, 100) != 1)
            continue;

        char data[1500];
        juce::String sender;
        int port = 0;
        const auto size = socket.read (data, sizeof (data), false, sender, port);
        const auto name = size > 0 ? dmx::artNetNodeName (data, (size_t) size) : juce::String();

        if (name.isNotEmpty() && std::none_of (nodes.begin(), nodes.end(),
                                               [&sender] (const auto& node) { return node.address == sender; }))
            nodes.push_back ({ name, sender });
    }

    return nodes;
}

//==============================================================================

void DmxOutput::goDark()
{
    DmxFrame dark {};

    // Three times, since nothing says whether any of it arrives.
    for (int i = 0; i < 3; ++i)
    {
        send (dark);
        juce::Thread::sleep (25);
    }
}

namespace
{
    int nextSequence (int& sequence)
    {
        // 0 is for not counting.
        sequence = sequence >= 255 ? 1 : sequence + 1;
        return sequence;
    }

    class ArtNetOutput final : public DmxOutput
    {
    public:
        ArtNetOutput (NetworkAddress destination, int universeToUse)
            : address (std::move (destination)), universe (universeToUse) {}

        bool send (const DmxFrame& frame) override
        {
            const auto packet = dmx::artNetPacket (frame, universe, nextSequence (sequence));
            return socket.write (address.host, address.port, packet.getData(), (int) packet.getSize()) == (int) packet.getSize();
        }

        juce::String describe() const override
        {
            return "Art-Net to " + address.host + ", universe " + juce::String (universe);
        }

    private:
        juce::DatagramSocket socket { true };   // since a broadcast address may be typed
        const NetworkAddress address;
        const int universe;
        int sequence = 0;
    };

    class SAcnOutput final : public DmxOutput
    {
    public:
        SAcnOutput (NetworkAddress destination, int universeToUse, const juce::String& id)
            : address (std::move (destination)), universe (juce::jmax (1, universeToUse)), source (id)
        {
        }

        bool send (const DmxFrame& frame) override { return sendPacket (frame, false); }

        void goDark() override
        {
            DmxOutput::goDark();

            // And that this is all there is, so that nothing waits for more.
            for (int i = 0; i < 3; ++i)
                sendPacket ({}, true);
        }

        juce::String describe() const override
        {
            return "sACN, universe " + juce::String (universe);
        }

    private:
        bool sendPacket (const DmxFrame& frame, bool last)
        {
            const auto packet = dmx::sAcnPacket (frame, universe, sequence++ & 0xff, source, last);

            if (address.host.isEmpty())
                return everyone.write (dmx::sAcnMulticast (universe), address.port, packet);

            return socket.write (address.host, address.port, packet.getData(), (int) packet.getSize()) == (int) packet.getSize();
        }

        juce::DatagramSocket socket;
        MulticastSocket everyone;
        const NetworkAddress address;
        const int universe;
        const juce::Uuid source;
        int sequence = 0;
    };

    class UsbProOutput final : public DmxOutput
    {
    public:
        bool open (const juce::String& name) { port = name; return serial.open (name); }

        bool send (const DmxFrame& frame) override
        {
            const auto message = dmx::usbProMessage (frame);
            return serial.write (message.getData(), message.getSize());
        }

        juce::String describe() const override { return "USB, on " + port; }

    private:
        SerialPort serial;
        juce::String port;
    };
}

std::unique_ptr<DmxOutput> DmxOutput::open (const LightSettings& settings, juce::String& error)
{
    switch (settings.connection)
    {
        case DmxConnection::artNet:
        {
            auto address = NetworkAddress::parse (settings.address, dmx::artNetPort);

            if (address.host.isEmpty())
            {
                error = "Type the address of the Art-Net node, or press Find.";
                return nullptr;
            }

            return std::make_unique<ArtNetOutput> (std::move (address), juce::jlimit (0, 32767, settings.universe));
        }

        case DmxConnection::sAcn:
            return std::make_unique<SAcnOutput> (NetworkAddress::parse (settings.address, dmx::sAcnPort),
                                                 settings.universe, settings.sourceId);

        case DmxConnection::usbPro:
        {
            if (settings.serialPort.isEmpty())
            {
                error = "Choose the USB port the interface is on.";
                return nullptr;
            }

            auto output = std::make_unique<UsbProOutput>();

            if (! output->open (settings.serialPort))
            {
                error = settings.serialPort + " cannot be opened. Is the interface plugged in, and no other program using it?";
                return nullptr;
            }

            return output;
        }
    }

    return nullptr;
}

} // namespace opendj
