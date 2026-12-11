/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "light/ServiceFinder.h"

#include "light/MulticastSocket.h"

#include <string>
#include <vector>

namespace opendj
{

namespace
{
    constexpr int typePtr = 12, typeSrv = 33;
    constexpr int mdnsPort = 5353;
    constexpr const char* mdnsGroup = "224.0.0.251";

    /** A name as it is written there: labels, which can have anything in them,
        dots as well. */
    using Labels = std::vector<std::string>;

    Labels labelsOf (const juce::String& service)
    {
        Labels labels;

        for (const auto& label : juce::StringArray::fromTokens (service + ".local", ".", {}))
            labels.push_back (label.toStdString());

        return labels;
    }

    bool same (const std::string& a, const std::string& b)
    {
        return juce::String::fromUTF8 (a.data(), (int) a.size())
                   .equalsIgnoreCase (juce::String::fromUTF8 (b.data(), (int) b.size()));
    }

    /** Whether a name is the service's own, or that of one providing it when
        `extra` is 1. */
    bool endsWith (const Labels& name, const Labels& service, size_t extra)
    {
        if (name.size() != service.size() + extra)
            return false;

        for (size_t i = 0; i < service.size(); ++i)
            if (! same (name[i + extra], service[i]))
                return false;

        return true;
    }

    juce::MemoryBlock questionFor (const Labels& name, int type)
    {
        juce::MemoryOutputStream out;

        for (const auto header : { 0, 0, 1, 0, 0, 0 })      // one question
            out.writeShortBigEndian ((short) header);

        for (const auto& label : name)
        {
            out.writeByte ((char) label.size());
            out.write (label.data(), label.size());
        }

        out.writeByte (0);
        out.writeShortBigEndian ((short) type);
        out.writeShortBigEndian ((short) 0x8001);           // internet, and answer me alone
        return out.getMemoryBlock();
    }

    /** Reads bytes somebody else sent, and past the end is no bytes at all. */
    struct Reader
    {
        const juce::uint8* data;
        size_t size;
        size_t position = 0;
        bool ok = true;

        int byte()
        {
            if (position >= size)
            {
                ok = false;
                return 0;
            }

            return data[position++];
        }

        int word() { const auto high = byte(); return high << 8 | byte(); }

        void skip (size_t count)
        {
            if (count > size - position)
                ok = false;
            else
                position += count;
        }

        Labels name()
        {
            Labels labels;
            auto back = size;           // where to carry on from after a jump
            auto jumped = false;

            // As many steps as a name can have, so that one pointing at itself
            // comes to an end.
            for (int steps = 0; steps < 128 && ok; ++steps)
            {
                const auto length = byte();

                if ((length & 0xc0) == 0xc0)
                {
                    const auto target = (size_t) ((length & 0x3f) << 8 | byte());

                    if (! jumped)
                        back = position;

                    jumped = true;

                    if (! ok || target >= size)
                        break;

                    position = target;
                    continue;
                }

                if ((length & 0xc0) != 0 || ! ok)
                    break;

                if (length == 0)
                {
                    if (jumped)
                        position = back;

                    return labels;
                }

                const auto start = position;
                skip ((size_t) length);

                if (ok)
                    labels.emplace_back (reinterpret_cast<const char*> (data) + start, (size_t) length);
            }

            ok = false;
            return {};
        }
    };
}

juce::MemoryBlock mdns::question (const juce::String& service)
{
    return questionFor (labelsOf (service), typePtr);
}

std::optional<mdns::Answer> mdns::readAnswer (const void* data, size_t size, const juce::String& service)
{
    const auto wanted = labelsOf (service);
    Reader reader { static_cast<const juce::uint8*> (data), size };

    reader.word();
    const auto isAnswer = (reader.word() & 0x8000) != 0;
    const auto questions = reader.word();
    const auto records = reader.word() + reader.word() + reader.word();

    if (! reader.ok || ! isAnswer)
        return {};

    for (int i = 0; i < questions && reader.ok; ++i)
    {
        reader.name();
        reader.skip (4);
    }

    Labels provider;

    for (int i = 0; i < records && reader.ok; ++i)
    {
        const auto owner = reader.name();
        const auto type = reader.word();
        reader.skip (6);                                    // class and lifetime
        const auto length = (size_t) reader.word();

        if (! reader.ok)
            break;

        const auto start = reader.position;
        reader.skip (length);

        if (! reader.ok)
            break;

        Reader contents = reader;
        contents.position = start;

        if (type == typeSrv && endsWith (owner, wanted, 1))
        {
            contents.skip (4);                              // priority and weight

            if (const auto port = contents.word(); contents.ok && port > 0)
                return Answer { port, {} };
        }
        else if (type == typePtr && endsWith (owner, wanted, 0) && provider.empty())
        {
            if (const auto name = contents.name(); contents.ok && endsWith (name, wanted, 1))
                provider = name;
        }
    }

    if (provider.empty())
        return {};

    return Answer { 0, questionFor (provider, typeSrv) };
}

std::optional<mdns::Found> mdns::find (const juce::String& service, const std::function<bool()>& stop)
{
    MulticastSocket socket;
    auto toAsk = question (service);

    // Asked again, since nothing says whether it arrived.
    for (int attempt = 0; attempt < 3 && ! stop(); ++attempt)
    {
        socket.write (mdnsGroup, mdnsPort, toAsk);
        const auto end = juce::Time::getMillisecondCounter() + 500;

        while (juce::Time::getMillisecondCounter() < end && ! stop())
        {
            char data[9000];
            juce::String sender;
            const auto size = socket.read (data, sizeof (data), sender);

            if (size <= 0)
            {
                juce::Thread::sleep (20);
                continue;
            }

            const auto answer = readAnswer (data, (size_t) size, service);

            if (! answer.has_value())
                continue;

            // Whoever answers for a service is who has it.
            if (answer->port > 0)
                return Found { sender, answer->port };

            // Once, however many times they say so.
            if (toAsk != answer->nextQuestion)
            {
                toAsk = answer->nextQuestion;
                socket.write (mdnsGroup, mdnsPort, toAsk);
            }
        }
    }

    return {};
}

} // namespace opendj
