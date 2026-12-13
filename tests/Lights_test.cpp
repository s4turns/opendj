/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "light/DmxOutput.h"
#include "light/LightController.h"
#include "light/LightSettings.h"
#include "light/LightShow.h"
#include "light/Os2l.h"
#include "light/SerialPort.h"
#include "light/ServiceFinder.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

#if ! JUCE_WINDOWS
 #include <cstdlib>
 #include <fcntl.h>
 #include <unistd.h>
#endif

#if defined (__clang__) || defined (__GNUC__)
 // What is compared here is written and read back, and has nothing done to it.
 #pragma GCC diagnostic ignored "-Wfloat-equal"
#endif

using namespace opendj;
using Catch::Matchers::WithinAbs;

namespace
{
    std::vector<int> bytesOf (const juce::MemoryBlock& block)
    {
        const auto* data = static_cast<const juce::uint8*> (block.getData());
        return { data, data + block.getSize() };
    }

    std::vector<int> part (const std::vector<int>& all, size_t start, size_t count)
    {
        REQUIRE (start + count <= all.size());
        return { all.begin() + (std::ptrdiff_t) start, all.begin() + (std::ptrdiff_t) (start + count) };
    }

    /** Every channel something else, with the first and last worth finding. */
    DmxFrame numbered()
    {
        DmxFrame frame;

        for (size_t i = 0; i < frame.size(); ++i)
            frame[i] = (std::uint8_t) (i * 7 + 3);

        return frame;
    }

    std::vector<int> numberedBytes()
    {
        const auto frame = numbered();
        return { frame.begin(), frame.end() };
    }

    LightMusic musicAt (double beat, double bpm = 120.0)
    {
        LightMusic music;
        music.position = { 0, beat, bpm };
        return music;
    }

    float brightnessOf (const LightColour& c) { return std::max ({ c.r, c.g, c.b }); }

    bool waitFor (const std::function<bool()>& condition, int timeoutMs = 8000)
    {
        const auto start = juce::Time::getMillisecondCounter();

        while (juce::Time::getMillisecondCounter() - start < (juce::uint32) timeoutMs)
        {
            if (condition())
                return true;

            juce::Thread::sleep (5);
        }

        return condition();
    }

    //==========================================================================

    struct Dns
    {
        void word (int value) { out.writeShortBigEndian ((short) value); }

        void header (int flags, int questions, int answers, int extra = 0)
        {
            word (0);
            word (flags);
            word (questions);
            word (answers);
            word (0);
            word (extra);
        }

        void label (const juce::String& text)
        {
            out.writeByte ((char) text.getNumBytesAsUTF8());
            out.write (text.toRawUTF8(), text.getNumBytesAsUTF8());
        }

        void name (std::initializer_list<const char*> labels)
        {
            for (const auto* one : labels)
                label (juce::String::fromUTF8 (one));

            out.writeByte (0);
        }

        void pointer (size_t to) { word (0xc000 | (int) to); }

        /** The rest of a record, after whose it is. */
        void record (int type, const juce::MemoryBlock& contents)
        {
            word (type);
            word (0x8001);
            out.writeIntBigEndian (120);
            word ((int) contents.getSize());
            out.write (contents.getData(), contents.getSize());
        }

        size_t position() const { return out.getDataSize(); }
        juce::MemoryBlock bytes() const { return out.getMemoryBlock(); }

        juce::MemoryOutputStream out;
    };

    juce::MemoryBlock serviceRecord (int port)
    {
        Dns dns;
        dns.word (0);
        dns.word (0);
        dns.word (port);
        dns.name ({ "computer", "local" });
        return dns.bytes();
    }

    const juce::String service ("_os2l._tcp");

    /** As Bonjour answers: whose it is written once and pointed at after. */
    juce::MemoryBlock fullAnswer()
    {
        Dns dns;
        dns.header (0x8400, 1, 1, 1);

        const auto serviceAt = dns.position();
        dns.name ({ "_OS2L", "_tcp", "local" });        // and in other letters
        dns.word (12);
        dns.word (1);

        dns.pointer (serviceAt);
        const auto instanceAt = dns.position() + 10;
        Dns instance;
        instance.label ("Lights, 2. floor");
        instance.pointer (serviceAt);
        dns.record (12, instance.bytes());

        dns.pointer (instanceAt);
        dns.record (33, serviceRecord (10123));
        return dns.bytes();
    }

    std::optional<mdns::Answer> read (const juce::MemoryBlock& data, const juce::String& what = service)
    {
        return mdns::readAnswer (data.getData(), data.getSize(), what);
    }

    //==========================================================================

    /** Lighting software, as far as a connection to it goes. */
    struct Software
    {
        Software()
        {
            REQUIRE (listener.createListener (0, "127.0.0.1"));
            REQUIRE (listener.getBoundPort() > 0);
        }

        juce::String address() const { return "127.0.0.1:" + juce::String (listener.getBoundPort()); }

        void accept()
        {
            REQUIRE (listener.waitUntilReady (true, 8000) == 1);
            socket.reset (listener.waitForNextConnection());
            REQUIRE (socket != nullptr);
            received.clear();
        }

        void say (const juce::String& text)
        {
            REQUIRE (socket->write (text.toRawUTF8(), (int) text.getNumBytesAsUTF8()) == (int) text.getNumBytesAsUTF8());
        }

        bool hears (const std::function<bool (const juce::String&)>& what, int timeoutMs = 8000)
        {
            return waitFor ([&]
            {
                if (socket->waitUntilReady (true, 0) == 1)
                {
                    char data[2048];

                    if (const auto size = socket->read (data, sizeof (data), false); size > 0)
                        received << juce::String::fromUTF8 (data, size);
                }

                return what (received);
            }, timeoutMs);
        }

        bool hears (const juce::String& what) { return hears ([&what] (const auto& all) { return all.contains (what); }); }

        juce::StreamingSocket listener;
        std::unique_ptr<juce::StreamingSocket> socket;
        juce::String received;
    };

    struct TestJuce { juce::ScopedJuceInitialiser_GUI juce; };
}

//==============================================================================
// What goes out
//==============================================================================

TEST_CASE ("Art-Net is written as its specification has it", "[lights][dmx]")
{
    const auto bytes = bytesOf (dmx::artNetPacket (numbered(), 0x1234, 7));

    REQUIRE (bytes.size() == 530);
    REQUIRE (part (bytes, 0, 18) == std::vector<int> { 'A', 'r', 't', '-', 'N', 'e', 't', 0,
                                                       0x00, 0x50,      // low byte first
                                                       0, 14,           // and high byte first
                                                       7, 0,
                                                       0x34, 0x12,
                                                       0x02, 0x00 });
    REQUIRE (part (bytes, 18, 512) == numberedBytes());

    REQUIRE (bytesOf (dmx::artNetPoll()) == std::vector<int> { 'A', 'r', 't', '-', 'N', 'e', 't', 0, 0x00, 0x20, 0, 14, 0, 0 });

    // Fifteen bits of universe is all there are.
    REQUIRE (bytesOf (dmx::artNetPacket (numbered(), 0xffff, 1))[15] == 0x7f);
}

TEST_CASE ("sACN is written as E1.31 has it", "[lights][dmx]")
{
    const juce::Uuid source ("00112233445566778899aabbccddeeff");
    const auto bytes = bytesOf (dmx::sAcnPacket (numbered(), 0x0102, 200, source, false));

    REQUIRE (bytes.size() == 638);

    // Root
    REQUIRE (part (bytes, 0, 16) == std::vector<int> { 0, 0x10, 0, 0, 'A', 'S', 'C', '-', 'E', '1', '.', '1', '7', 0, 0, 0 });
    REQUIRE (part (bytes, 16, 2) == std::vector<int> { 0x72, 0x6e });       // 622 to the end
    REQUIRE (part (bytes, 18, 4) == std::vector<int> { 0, 0, 0, 4 });

    std::vector<int> id;

    for (int i = 0; i < 16; ++i)
        id.push_back (i * 0x11);

    REQUIRE (part (bytes, 22, 16) == id);

    // Framing
    REQUIRE (part (bytes, 38, 2) == std::vector<int> { 0x72, 0x58 });       // 600
    REQUIRE (part (bytes, 40, 4) == std::vector<int> { 0, 0, 0, 2 });
    REQUIRE (part (bytes, 44, 7) == std::vector<int> { 'O', 'p', 'e', 'n', 'D', 'J', 0 });
    REQUIRE (part (bytes, 51, 57) == std::vector<int> (57, 0));
    REQUIRE (bytes[108] == 100);
    REQUIRE (part (bytes, 109, 2) == std::vector<int> { 0, 0 });
    REQUIRE (bytes[111] == 200);
    REQUIRE (bytes[112] == 0);
    REQUIRE (part (bytes, 113, 2) == std::vector<int> { 1, 2 });

    // DMP
    REQUIRE (part (bytes, 115, 2) == std::vector<int> { 0x72, 0x0b });      // 523
    REQUIRE (part (bytes, 117, 9) == std::vector<int> { 2, 0xa1, 0, 0, 0, 1, 0x02, 0x01, 0 });
    REQUIRE (part (bytes, 126, 512) == numberedBytes());

    REQUIRE (bytesOf (dmx::sAcnPacket (numbered(), 1, 0, source, true))[112] == 0x40);
    REQUIRE (dmx::sAcnMulticast (1) == "239.255.0.1");
    REQUIRE (dmx::sAcnMulticast (0x0102) == "239.255.1.2");
    REQUIRE (dmx::sAcnMulticast (63999) == "239.255.249.255");
}

TEST_CASE ("a USB Pro is written to as its makers have it", "[lights][dmx]")
{
    const auto bytes = bytesOf (dmx::usbProMessage (numbered()));

    REQUIRE (bytes.size() == 518);
    REQUIRE (part (bytes, 0, 5) == std::vector<int> { 0x7e, 6, 0x01, 0x02, 0 });    // 513, low byte first
    REQUIRE (part (bytes, 5, 512) == numberedBytes());
    REQUIRE (bytes.back() == 0xe7);
}

TEST_CASE ("an Art-Net node says what it is called, and nothing else does", "[lights][dmx]")
{
    std::vector<char> reply (239, 0);
    std::memcpy (reply.data(), "Art-Net", 8);
    reply[8] = 0x00;
    reply[9] = 0x21;
    std::memcpy (reply.data() + 26, "Short", 5);
    std::memcpy (reply.data() + 44, "A longer name", 13);

    REQUIRE (dmx::artNetNodeName (reply.data(), reply.size()) == "A longer name");

    auto brief = reply;
    std::fill (brief.begin() + 44, brief.begin() + 108, 0);
    REQUIRE (dmx::artNetNodeName (brief.data(), brief.size()) == "Short");
    std::fill (brief.begin() + 26, brief.begin() + 44, 0);
    REQUIRE (dmx::artNetNodeName (brief.data(), brief.size()).isNotEmpty());

    // No end to the name, and nothing to be shown on a screen in it.
    auto hostile = reply;
    std::fill (hostile.begin() + 26, hostile.end(), 'x');
    hostile[44] = '\n';
    hostile[45] = (char) 0xff;
    REQUIRE (dmx::artNetNodeName (hostile.data(), hostile.size()) == juce::String::repeatedString ("x", 62));

    for (size_t size = 0; size < 108; ++size)
        REQUIRE (dmx::artNetNodeName (reply.data(), size).isEmpty());

    // What was asked comes back to whoever asked everyone.
    const auto poll = dmx::artNetPoll();
    REQUIRE (dmx::artNetNodeName (poll.getData(), poll.getSize()).isEmpty());
    const auto packet = dmx::artNetPacket (numbered(), 0, 1);
    REQUIRE (dmx::artNetNodeName (packet.getData(), packet.getSize()).isEmpty());

    reply[0] = 'a';
    REQUIRE (dmx::artNetNodeName (reply.data(), reply.size()).isEmpty());
}

TEST_CASE ("an address may have a port", "[lights][dmx]")
{
    const auto is = [] (const juce::String& text, const juce::String& host, int port)
    {
        const auto address = NetworkAddress::parse (text, 100);
        INFO (text);
        REQUIRE (address.host == host);
        REQUIRE (address.port == port);
    };

    is ("", "", 100);
    is ("  2.0.0.10 ", "2.0.0.10", 100);
    is ("2.0.0.10:77", "2.0.0.10", 77);
    is (" lights.local : 77 ", "lights.local", 77);
    is ("lights:", "lights", 100);
    is ("lights:0", "lights", 100);
    is ("lights:65536", "lights", 100);
    is ("lights:-3", "lights", 100);
    is ("lights:words", "lights", 100);
    is ("localhost", "127.0.0.1", 100);
    is ("LocalHost:77", "127.0.0.1", 77);
    is (":77", "", 77);
    is ("fe80::1", "fe80::1", 100);
}

//==============================================================================
// What is shown
//==============================================================================

TEST_CASE ("a light's channels are in its own order", "[lights][show]")
{
    const LightColour colour { 1.0f, 0.5f, 0.0f };

    const auto write = [&colour] (const char* channels)
    {
        DmxFrame frame {};
        LightShow::writeFixture ({ "Light", 10, channels }, colour, frame);
        REQUIRE (std::all_of (frame.begin(), frame.begin() + 9, [] (auto value) { return value == 0; }));

        std::vector<int> written;

        for (size_t i = 0; i < std::strlen (channels); ++i)
            written.push_back (frame[9 + i]);

        return written;
    };

    REQUIRE (write ("RGB") == std::vector<int> { 255, 128, 0 });
    REQUIRE (write ("bgr") == std::vector<int> { 0, 128, 255 });
    REQUIRE (write ("F-R0G?B") == std::vector<int> { 255, 0, 255, 0, 128, 0, 0 });
    REQUIRE (write ("A") == std::vector<int> { 255 });
    REQUIRE (write ("D") == std::vector<int> { 255 });
    REQUIRE (write ("W") == std::vector<int> { 255 });
    REQUIRE (write ("RR") == std::vector<int> { 255, 255 });
    REQUIRE (write ("").empty());
}

TEST_CASE ("a dimmer dims, and the colours stay the colour", "[lights][show]")
{
    DmxFrame frame {};
    LightShow::writeFixture ({ "Light", 1, "DRGB" }, { 0.5f, 0.25f, 0.0f }, frame);
    REQUIRE (part ({ frame.begin(), frame.end() }, 0, 4) == std::vector<int> { 128, 255, 128, 0 });

    // Dark, and nothing divided by it.
    LightShow::writeFixture ({ "Light", 1, "DRGBW" }, {}, frame);
    REQUIRE (part ({ frame.begin(), frame.end() }, 0, 5) == std::vector<int> (5, 0));
}

TEST_CASE ("white does what the colours have in common", "[lights][show]")
{
    DmxFrame frame {};
    LightShow::writeFixture ({ "Light", 1, "RGBW" }, { 1.0f, 0.6f, 0.2f }, frame);
    REQUIRE (part ({ frame.begin(), frame.end() }, 0, 4) == std::vector<int> { 204, 102, 0, 51 });

    LightShow::writeFixture ({ "Light", 1, "DRGBW" }, { 0.5f, 0.5f, 0.5f }, frame);
    REQUIRE (part ({ frame.begin(), frame.end() }, 0, 5) == std::vector<int> { 128, 0, 0, 0, 255 });
}

TEST_CASE ("a light past the last channel is left out of the rest", "[lights][show]")
{
    DmxFrame frame {};

    for (const auto address : { 511, 512, 513, 100000, 0, -5, std::numeric_limits<int>::max() - 10 })
        LightShow::writeFixture ({ "Light", address, "FFF" }, { 1.0f, 1.0f, 1.0f }, frame);

    for (size_t i = 0; i < frame.size(); ++i)
        REQUIRE (frame[i] == (i >= 510 || i < 2 ? 255 : 0));
}

TEST_CASE ("brightness and blackout reach every light", "[lights][show]")
{
    LightSettings settings;
    settings.program = LightProgram::chase;
    settings.fixtures = { { "One", 1, "RGBF" }, { "Two", 20, "D" } };

    LightShow show;
    DmxFrame frame;
    frame.fill (99);
    std::vector<LightColour> shown;

    show.render (settings, musicAt (0.0), false, 0.025, frame, shown);
    REQUIRE (shown.size() == 2);
    REQUIRE (brightnessOf (shown[0]) == 1.0f);
    REQUIRE (*std::max_element (frame.begin(), frame.begin() + 3) == 255);
    REQUIRE (frame[19] > 0);
    REQUIRE (frame[100] == 0);              // whatever was there before

    settings.brightness = 0.5f;
    show.render (settings, musicAt (0.0), false, 0.025, frame, shown);
    REQUIRE (*std::max_element (frame.begin(), frame.begin() + 3) == 128);

    show.render (settings, musicAt (0.0), true, 0.025, frame, shown);
    REQUIRE (std::all_of (shown.begin(), shown.end(), [] (const auto& c) { return brightnessOf (c) == 0.0f; }));
    REQUIRE (frame[0] + frame[1] + frame[2] + frame[19] == 0);
    REQUIRE (frame[3] == 255);              // held, for a light that is off without it

    settings.fixtures.clear();
    show.render (settings, musicAt (0.0), false, 0.025, frame, shown);
    REQUIRE (shown.empty());
    REQUIRE (std::all_of (frame.begin(), frame.end(), [] (auto value) { return value == 0; }));
}

TEST_CASE ("a pulse is brightest on the beat, and a new colour every bar", "[lights][show]")
{
    const auto at = [] (double beat, double bpm = 120.0)
    {
        return LightShow::colourOf (LightProgram::pulse, musicAt (beat, bpm), 0.0, 1, 4);
    };

    REQUIRE_THAT (brightnessOf (at (0.0)), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (brightnessOf (at (5.0)), WithinAbs (1.0, 1.0e-6));
    REQUIRE (brightnessOf (at (0.25)) > brightnessOf (at (0.5)));
    REQUIRE (brightnessOf (at (0.99)) < 0.2f);
    REQUIRE (brightnessOf (at (0.99)) > 0.0f);

    // Before the first downbeat too.
    REQUIRE_THAT (brightnessOf (at (-3.0)), WithinAbs (1.0, 1.0e-6));
    REQUIRE (brightnessOf (at (-3.01)) < 0.2f);

    const auto colourful = [] (const LightColour& c) { return std::vector<float> { c.r, c.g, c.b }; };

    for (int bar = -7; bar < 7; ++bar)
    {
        REQUIRE (colourful (at (bar * 4.0)) == colourful (at (bar * 4.0 + 3.0)));
        REQUIRE (colourful (at (bar * 4.0)) != colourful (at (bar * 4.0 + 4.0)));
    }
}

TEST_CASE ("nothing flashes more than three times a second", "[lights][show]")
{
    for (const auto program : { LightProgram::pulse, LightProgram::chase, LightProgram::wash })
        for (const auto numLights : { 1, 2, 8 })
            for (double bpm = 60.0; bpm <= 220.0; bpm += 5.0)
            {
                // Ten seconds of one light, counting the times it comes on.
                auto flashes = 0;
                auto dark = false;

                for (int ms = 0; ms < 10000; ms += 5)
                {
                    const auto level = brightnessOf (LightShow::colourOf (program, musicAt (ms / 1000.0 * bpm / 60.0, bpm), 0.0, 0, numLights));

                    if (level < 0.3f)
                        dark = true;
                    else if (dark && level > 0.7f)
                    {
                        dark = false;
                        ++flashes;
                    }
                }

                INFO ("program " << (int) program << ", " << numLights << " lights at " << bpm << " BPM");
                REQUIRE (flashes <= 30);
            }
}

namespace
{
    /** Renders `seconds` of something as the lights are sent it, and goes by
        what they are sent. */
    std::vector<std::vector<LightColour>> rendered (LightProgram program, int numLights, double seconds,
                                                    const std::function<LightMusic (double)>& musicAtTime)
    {
        LightSettings settings;
        settings.program = program;

        for (int i = 0; i < numLights; ++i)
            settings.fixtures.push_back ({ "Light", 1 + i * 3, "RGB" });

        LightShow show;
        DmxFrame frame;
        std::vector<LightColour> shown;
        std::vector<std::vector<LightColour>> lights ((size_t) numLights);

        for (int i = 0; i < (int) (seconds * 40.0); ++i)
        {
            show.render (settings, musicAtTime (i / 40.0), false, 0.025, frame, shown);

            for (size_t light = 0; light < lights.size(); ++light)
                lights[light].push_back (shown[light]);
        }

        return lights;
    }

    /** The frames on which something began to go up by more than a tenth. */
    std::vector<int> risesOf (const std::vector<float>& levels)
    {
        std::vector<int> rises;
        auto rising = false;
        auto low = 0.0f, high = 0.0f;

        for (size_t i = 0; i < levels.size(); ++i)
        {
            if (! rising)
            {
                low = std::min (low, levels[i]);

                if (levels[i] > low + 0.101f)
                {
                    rises.push_back ((int) i);
                    rising = true;
                    high = levels[i];
                }
            }
            else
            {
                high = std::max (high, levels[i]);

                if (levels[i] < high - 0.101f)
                {
                    rising = false;
                    low = levels[i];
                }
            }
        }

        return rises;
    }

    template <typename Of>
    std::vector<float> levelsOf (const std::vector<LightColour>& light, Of of)
    {
        std::vector<float> levels;

        for (const auto& colour : light)
            levels.push_back (of (colour));

        return levels;
    }

    int mostInOneSecond (const std::vector<int>& frames)
    {
        auto most = 0;

        for (size_t i = 0; i < frames.size(); ++i)
            most = std::max (most, (int) std::count_if (frames.begin() + (std::ptrdiff_t) i, frames.end(),
                                                        [&] (int frame) { return frame < frames[i] + 40; }));

        return most;
    }
}

TEST_CASE ("whatever the music does, no light flashes more than three times in a second", "[lights][show]")
{
    const auto atBeat = [] (double beat, double bpm, float bass = 0.0f)
    {
        auto music = musicAt (beat, bpm);
        music.levels = { bass, bass, bass };
        return music;
    };

    struct Case
    {
        const char* name;
        std::function<LightMusic (double)> music;
    };

    const Case cases[] = {
        { "a quarter-beat roll at 128", [&] (double t) { return atBeat (16.0 + std::fmod (t * 128.0 / 60.0, 0.25), 128.0); } },
        { "one over the end of a bar", [&] (double t) { return atBeat (15.9 + std::fmod (t * 128.0 / 60.0, 0.25), 128.0); } },
        { "an eighth-beat roll", [&] (double t) { return atBeat (3.95 + std::fmod (t * 140.0 / 60.0, 0.125), 140.0); } },
        { "a scratch", [&] (double t) { return atBeat (16.0 + 0.6 * std::sin (t * 2.0 * 3.14159 * 4.0), 120.0); } },
        { "a wide scratch", [&] (double t) { return atBeat (16.0 + 9.0 * std::sin (t * 2.0 * 3.14159 * 2.5), 120.0); } },
        { "a spin", [&] (double t) { return atBeat (t * 40.0, 120.0); } },
        { "fast bass", [&] (double t) { return atBeat (t * 2.9, 174.0, std::fmod (t * 8.0, 1.0) < 0.5 ? 1.0f : 0.0f); } },
        { "bass that never goes dark", [&] (double t) { return atBeat (t * 2.9, 174.0, std::fmod (t * 13.0, 1.0) < 0.5 ? 1.0f : 0.8f); } },
        { "on and off", [&] (double t) { return std::fmod (t * 6.0, 1.0) < 0.5 ? atBeat (t * 2.0, 120.0, 1.0f) : LightMusic(); } },
        { "every which way", [&, random = std::make_shared<juce::Random> (32)] (double)
            { return atBeat (random->nextDouble() * 40.0 - 20.0, 60.0 + 140.0 * random->nextDouble(), random->nextFloat()); } }
    };

    for (const auto& one : cases)
        for (int program = 0; program < numLightPrograms; ++program)
            for (const auto numLights : { 1, 2, 4 })
                for (const auto& light : rendered ((LightProgram) program, numLights, 8.0, one.music))
                {
                    INFO (one.name << ", program " << program << ", of " << numLights << " lights");
                    REQUIRE (mostInOneSecond (risesOf (levelsOf (light, brightnessOf))) <= 3);

                    // Red is what does it most easily, and a light changing
                    // colour is as much of a flash to whoever sees only that.
                    REQUIRE (mostInOneSecond (risesOf (levelsOf (light, [] (const auto& c) { return c.r; }))) <= 4);

                    std::vector<int> turns;

                    for (size_t i = 1; i < light.size(); ++i)
                    {
                        const auto a = brightnessOf (light[i - 1]), b = brightnessOf (light[i]);

                        if (a > 0.05f && b > 0.05f
                            && std::max ({ std::abs (light[i].r / b - light[i - 1].r / a), std::abs (light[i].g / b - light[i - 1].g / a),
                                           std::abs (light[i].b / b - light[i - 1].b / a) }) > 0.11f)
                            turns.push_back ((int) i);
                    }

                    REQUIRE (mostInOneSecond (turns) <= 3);
                }
}

TEST_CASE ("ordinary music is not held back by that", "[lights][show]")
{
    for (const auto bpm : { 90.0, 128.0, 140.0, 169.0 })
        for (const auto& light : rendered (LightProgram::pulse, 2, 10.0, [bpm] (double t) { return musicAt (t * bpm / 60.0, bpm); }))
        {
            const auto levels = levelsOf (light, brightnessOf);
            INFO (bpm << " BPM");
            REQUIRE (std::abs ((int) risesOf (levels).size() - (int) (bpm / 6.0)) <= 1);

            // And all the way, as soon as it can be.
            for (double beat = 1.0; beat < bpm / 6.0 - 1.0; beat += 1.0)
            {
                const auto frame = (size_t) std::ceil (beat * 60.0 / bpm * 40.0);
                REQUIRE (std::max (levels[frame], levels[frame + 1]) > 0.8f);
            }
        }
}

TEST_CASE ("a chase goes round the lights a beat at a time", "[lights][show]")
{
    for (int beat = -9; beat < 9; ++beat)
        for (int light = 0; light < 3; ++light)
        {
            const auto level = brightnessOf (LightShow::colourOf (LightProgram::chase, musicAt (beat + 0.5), 0.0, light, 3));
            const auto lit = ((beat % 3) + 3) % 3 == light;
            INFO ("beat " << beat << ", light " << light);
            REQUIRE (lit == (level > 0.9f));
        }

    // One light has nowhere to go, so it changes colour.
    const auto first = LightShow::colourOf (LightProgram::chase, musicAt (0.5), 0.0, 0, 1);
    const auto second = LightShow::colourOf (LightProgram::chase, musicAt (1.5), 0.0, 0, 1);
    REQUIRE (brightnessOf (second) > 0.9f);
    REQUIRE ((first.r != second.r || first.g != second.g || first.b != second.b));
}

TEST_CASE ("a wash drifts, across the lights and with the beat", "[lights][show]")
{
    const auto at = [] (double beat, int light) { return LightShow::colourOf (LightProgram::wash, musicAt (beat), 0.0, light, 4); };

    REQUIRE (brightnessOf (at (0.0, 0)) == 1.0f);
    REQUIRE (at (0.0, 0).g != at (0.0, 1).g);
    REQUIRE (at (0.0, 0).g != at (8.0, 0).g);

    // And not in jumps.
    for (double beat = -32.0; beat < 80.0; beat += 0.05)
        REQUIRE (std::abs (at (beat, 0).g - at (beat + 0.05, 0).g) < 0.02f);
}

TEST_CASE ("the sound has a light for each part of it", "[lights][show]")
{
    LightMusic music;
    music.levels = { 0.9f, 0.4f, 0.0f };

    const auto at = [&music] (int light, int numLights) { return brightnessOf (LightShow::colourOf (LightProgram::sound, music, 0.0, light, numLights)); };

    REQUIRE_THAT (at (0, 3), WithinAbs (0.9, 1.0e-6));
    REQUIRE_THAT (at (1, 3), WithinAbs (0.4, 1.0e-6));
    REQUIRE (at (2, 3) == 0.0f);
    REQUIRE_THAT (at (3, 6), WithinAbs (0.9, 1.0e-6));

    const auto single = LightShow::colourOf (LightProgram::sound, music, 0.0, 0, 1);
    REQUIRE (single.r == 0.9f);
    REQUIRE (single.g == 0.0f);
    REQUIRE (single.b == 0.4f);
}

TEST_CASE ("with nothing playing the lights are low and slow", "[lights][show]")
{
    LightSettings settings;
    settings.fixtures = { { "One", 1, "RGB" } };

    LightShow show;
    DmxFrame frame;
    std::vector<LightColour> shown;

    for (const auto program : { LightProgram::pulse, LightProgram::chase, LightProgram::wash })
    {
        settings.program = program;
        show.render (settings, {}, false, 0.025, frame, shown);
        REQUIRE_THAT (brightnessOf (shown[0]), WithinAbs (0.3, 1.0e-6));
    }

    const auto before = shown[0];

    for (int i = 0; i < 400; ++i)
        show.render (settings, {}, false, 0.025, frame, shown);

    REQUIRE ((before.r != shown[0].r || before.g != shown[0].g || before.b != shown[0].b));
}

//==============================================================================
// Levels
//==============================================================================

TEST_CASE ("the bass, the middle and the top are told apart", "[lights][levels]")
{
    const auto levelsOf = [] (double frequency, float amplitude)
    {
        LightLevels levels;
        levels.prepare (48000.0);

        juce::AudioBuffer<float> audio (2, 4800);

        for (int i = 0; i < audio.getNumSamples(); ++i)
            for (int channel = 0; channel < 2; ++channel)
                audio.setSample (channel, i, amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * frequency * i / 48000.0));

        // Something in all three first, for it to be measured against.
        juce::AudioBuffer<float> noise (2, 4800);
        juce::Random random (3);

        for (int i = 0; i < noise.getNumSamples(); ++i)
            for (int channel = 0; channel < 2; ++channel)
                noise.setSample (channel, i, (random.nextFloat() - 0.5f) * 0.5f + 0.5f * (float) std::sin (i * 0.0078));

        levels.write (noise, noise.getNumSamples());
        levels.take (0.025);
        levels.write (audio, 480);
        levels.take (1.0);              // the change over
        levels.write (audio, audio.getNumSamples());
        return levels.take (1.0);       // and past the fall from it
    };

    const auto bass = levelsOf (50.0, 0.8f);
    REQUIRE (bass[0] > 0.9f);
    REQUIRE (bass[0] > bass[2]);

    const auto top = levelsOf (12000.0, 0.8f);
    REQUIRE (top[2] > 0.9f);
    REQUIRE (top[0] < 0.2f);

    const auto middle = levelsOf (700.0, 0.8f);
    REQUIRE (middle[1] > 0.9f);
    REQUIRE (middle[0] < middle[1]);
}

TEST_CASE ("silence is dark, and a level falls away", "[lights][levels]")
{
    LightLevels levels;
    levels.prepare (48000.0);

    juce::AudioBuffer<float> audio (2, 512);
    audio.clear();
    levels.write (audio, 512);
    REQUIRE (levels.take (0.025) == std::array<float, 3> {});

    for (int i = 0; i < 512; ++i)
        for (int channel = 0; channel < 2; ++channel)
            audio.setSample (channel, i, 0.5f);

    levels.write (audio, 512);
    const auto loud = levels.take (0.025);
    REQUIRE_THAT (loud[0], WithinAbs (1.0, 1.0e-6));

    const auto after = levels.take (0.1);
    REQUIRE_THAT (after[0], WithinAbs (0.7, 1.0e-5));
    REQUIRE (levels.take (1.0)[0] == 0.0f);

    // One channel is fine, and so is a number that is not one, once.
    juce::AudioBuffer<float> mono (1, 512);
    mono.clear();
    mono.setSample (0, 3, std::numeric_limits<float>::quiet_NaN());
    levels.write (mono, 512);
    levels.write (audio, 512);

    for (const auto level : levels.take (0.025))
        REQUIRE ((std::isfinite (level) && level >= 0.0f && level <= 1.0f));
}

//==============================================================================
// Settings
//==============================================================================

TEST_CASE ("the lights' settings survive being written down", "[lights][settings]")
{
    LightSettings settings;
    settings.os2l = true;
    settings.os2lAddress = "lights.local:1234";
    settings.buttons = { "Blackout", juce::String::fromUTF8 ("R\xc3\xb6k"), "\"Quoted\"", "", "5", "6", "7", "8" };
    settings.dmx = true;
    settings.connection = DmxConnection::usbPro;
    settings.address = "2.0.0.10";
    settings.universe = 17;
    settings.serialPort = "/dev/cu.usbserial-1";
    settings.fixtures = { { "Left", 1, "DRGBW" }, { "Right", 6, "RGB" } };
    settings.program = LightProgram::sound;
    settings.brightness = 0.25f;
    settings.leadMs = -120.0;
    settings.sourceId = "00112233445566778899aabbccddeeff";

    const auto read = LightSettings::fromVar (juce::JSON::parse (juce::JSON::toString (settings.toVar())));
    REQUIRE (read.os2l);
    REQUIRE (read.os2lAddress == settings.os2lAddress);
    REQUIRE (read.buttons == settings.buttons);
    REQUIRE (read.dmx);
    REQUIRE (read.connection == settings.connection);
    REQUIRE (read.address == settings.address);
    REQUIRE (read.universe == 17);
    REQUIRE (read.serialPort == settings.serialPort);
    REQUIRE (read.fixtures == settings.fixtures);
    REQUIRE (read.program == settings.program);
    REQUIRE (read.brightness == 0.25f);
    REQUIRE (read.leadMs == -120.0);
    REQUIRE (read.sourceId == settings.sourceId);
}

TEST_CASE ("nonsense in the lights' settings is their defaults", "[lights][settings]")
{
    for (const auto* text : { "{}", "[]", "7", "null", "\"text\"", R"({ "lights": 3, "buttons": "x", "universe": "many" })" })
    {
        const auto read = LightSettings::fromVar (juce::JSON::parse (juce::String (text)));
        REQUIRE_FALSE (read.dmx);
        REQUIRE_FALSE (read.os2l);
        REQUIRE (read.fixtures.empty());
        REQUIRE (read.universe == 0);
        REQUIRE (read.brightness == 1.0f);
        REQUIRE (read.program == LightProgram::pulse);
    }

    const auto read = LightSettings::fromVar (juce::JSON::parse (juce::String (R"({
        "connection": "pigeon", "program": "disco", "brightness": 40, "universe": -2, "lead_ms": 1e9,
        "buttons": ["a", 2, null, "d", "e", "f", "g", "h", "i", "j"],
        "lights": [ { "address": 9999, "channels": 12 }, 5, null, { "name": "Fine", "address": 4, "channels": "RGB" }, {} ]
    })")));

    REQUIRE (read.connection == DmxConnection::artNet);
    REQUIRE (read.program == LightProgram::pulse);
    REQUIRE (read.brightness == 1.0f);
    REQUIRE (read.universe == 0);
    REQUIRE (read.leadMs == 500.0);
    REQUIRE (read.buttons[7] == "h");
    REQUIRE (read.fixtures.size() == 3);
    REQUIRE (read.fixtures[0].address == 512);
    REQUIRE (read.fixtures[1] == LightFixture { "Fine", 4, "RGB" });
}

//==============================================================================
// Beats
//==============================================================================

TEST_CASE ("each beat is counted once, as it begins", "[lights][os2l]")
{
    os2l::BeatCounter counter;
    std::vector<os2l::Beat> beats;

    // Two seconds and a bit at 120, from before the first downbeat.
    for (juce::uint32 ms = 0; ms < 2300; ms += 4)
        if (const auto beat = counter.update ({ 0, -1.2 + ms / 500.0, 120.0 }, ms))
            beats.push_back (*beat);

    REQUIRE (beats.size() == 5);

    for (size_t i = 0; i < beats.size(); ++i)
    {
        REQUIRE (beats[i].number == (juce::int64) i - 1);
        REQUIRE (beats[i].bpm == 120.0);
        REQUIRE (beats[i].changed == (i == 0));
    }

    REQUIRE_FALSE (counter.update ({ -1, 0.0, 0.0 }, 5000).has_value());
    REQUIRE_FALSE (counter.update ({ 0, std::numeric_limits<double>::quiet_NaN(), 120.0 }, 5100).has_value());
    REQUIRE_FALSE (counter.update ({ 0, 3.0, 0.0 }, 5200).has_value());
}

TEST_CASE ("a loop going round is a beat, and a hand going back is not", "[lights][os2l]")
{
    os2l::BeatCounter counter;
    juce::uint32 now = 10000;
    const auto at = [&] (double beat) { return counter.update ({ 1, beat, 120.0 }, now += 500); };

    REQUIRE_FALSE (at (3.9).has_value());
    REQUIRE (at (4.01)->changed);
    REQUIRE_FALSE (at (5.01)->changed);
    REQUIRE_FALSE (at (6.02)->changed);
    REQUIRE_FALSE (at (7.01)->changed);

    const auto round = at (4.02);
    REQUIRE (round.has_value());
    REQUIRE (round->number == 4);
    REQUIRE (round->changed);
    REQUIRE_FALSE (at (5.02)->changed);

    // Back over the beat, and forwards again.
    REQUIRE_FALSE (at (4.97).has_value());
    const auto again = at (5.03);
    REQUIRE (again.has_value());
    REQUIRE (again->changed);
}

TEST_CASE ("a loop a beat long is a beat each time round, and a shorter one is none", "[lights][os2l]")
{
    const auto beatsOf = [] (double start, double length)
    {
        os2l::BeatCounter counter;
        std::vector<juce::uint32> sent;

        counter.update ({ 0, start - 0.9, 120.0 }, 0);

        // Five seconds of it, which is ten beats.
        for (juce::uint32 ms = 4; ms <= 5000; ms += 4)
            if (counter.update ({ 0, start + std::fmod (ms / 500.0, length), 120.0 }, ms).has_value())
                sent.push_back (ms);

        return sent;
    };

    for (const auto start : { 16.0, 16.004, 15.996, 16.3, 16.5, 16.8, -4.0 })
    {
        const auto sent = beatsOf (start, 1.0);
        INFO ("a loop from " << start);
        REQUIRE (sent.size() >= 9);
        REQUIRE (sent.size() <= 11);

        for (size_t i = 2; i < sent.size(); ++i)
            REQUIRE (std::abs ((int) (sent[i] - sent[i - 1]) - 500) <= 8);
    }

    REQUIRE (beatsOf (16.0, 0.25).size() <= 1);
    REQUIRE (beatsOf (16.3, 0.5).size() <= 1);
    REQUIRE (beatsOf (16.0, 2.0).size() >= 9);
    REQUIRE (beatsOf (16.0, 4.0).size() >= 9);
}

TEST_CASE ("another deck or another tempo is a change", "[lights][os2l]")
{
    os2l::BeatCounter counter;
    juce::uint32 now = 10000;
    const auto at = [&] (int deck, double beat, double bpm) { return counter.update ({ deck, beat, bpm }, now += 500); };

    at (0, 0.5, 120.0);
    REQUIRE (at (0, 1.0, 120.0)->changed);
    REQUIRE_FALSE (at (0, 2.0, 120.0)->changed);
    REQUIRE (at (0, 3.0, 121.0)->changed);
    REQUIRE_FALSE (at (0, 4.0, 121.0)->changed);

    // The other is part way through a beat of its own, which is not a beat.
    REQUIRE_FALSE (at (2, 44.5, 121.0).has_value());
    const auto other = at (2, 45.0, 121.0);
    REQUIRE (other->changed);
    REQUIRE (other->number == 45);

    // And stopping and starting again.
    REQUIRE_FALSE (at (-1, 0.0, 0.0).has_value());
    REQUIRE_FALSE (at (2, 45.9, 121.0).has_value());
    REQUIRE (at (2, 46.0, 121.0)->changed);
}

TEST_CASE ("beats do not come faster than music has them", "[lights][os2l]")
{
    os2l::BeatCounter counter;
    auto sent = 0;

    // A spin of the platter: a beat every ten milliseconds, for a second.
    for (juce::uint32 ms = 0; ms < 1000; ms += 10)
        if (counter.update ({ 0, ms / 10.0, 120.0 }, ms).has_value())
            ++sent;

    REQUIRE (sent > 0);
    REQUIRE (sent <= 7);

    // The clock going round after fifty days does not hold anything up.
    os2l::BeatCounter late;
    const auto end = std::numeric_limits<juce::uint32>::max();
    late.update ({ 0, 0.5, 120.0 }, end - 600);
    REQUIRE (late.update ({ 0, 1.0, 120.0 }, end - 100).has_value());
    REQUIRE_FALSE (late.update ({ 0, 2.0, 120.0 }, end + 40u).has_value());
    REQUIRE (late.update ({ 0, 3.0, 120.0 }, end + 400u).has_value());
}

TEST_CASE ("what is said to lighting software is what OS2L says", "[lights][os2l]")
{
    REQUIRE (os2l::beatMessage ({ 42, 120.0, false }) == R"({"evt":"beat","change":false,"pos":42,"bpm":120.00})");
    REQUIRE (os2l::beatMessage ({ -4, 127.456, true }) == R"({"evt":"beat","change":true,"pos":-4,"bpm":127.46})");
    REQUIRE (os2l::buttonMessage ("blackout", true) == R"({"evt":"btn","name":"blackout","state":"on"})");
    REQUIRE (os2l::buttonMessage ("blackout", false) == R"({"evt":"btn","name":"blackout","state":"off"})");
    REQUIRE (os2l::commandMessage (42, 100.0) == R"({"evt":"cmd","id":42,"param":100.0})");
    REQUIRE (os2l::commandMessage (1, 250.0).contains ("\"param\":100.0"));
    REQUIRE (os2l::commandMessage (1, -3.0).contains ("\"param\":0.0"));

    for (const auto& name : { juce::String ("\"a\" \\ b"), juce::String::fromUTF8 ("R\xc3\xb6k \xe6\x9d\xb1"), juce::String ("a\nb\t{}") })
    {
        const auto message = os2l::buttonMessage (name, true);
        REQUIRE (juce::JSON::parse (message)["name"].toString() == name);
        REQUIRE_FALSE (message.containsChar ('\n'));
    }
}

TEST_CASE ("feedback is read however it arrives", "[lights][os2l]")
{
    const juce::String whole (R"({"evt":"feedback","name":"one","state":"on"}
        {"evt":"feedback","name":"two","page":"p","state":"off"}{"evt":"other","name":"three","state":"on"})");

    for (int split = 0; split <= whole.length(); ++split)
    {
        auto received = whole.substring (0, split);
        auto all = os2l::takeFeedback (received);
        received << whole.substring (split);

        for (const auto& feedback : os2l::takeFeedback (received))
            all.push_back (feedback);

        REQUIRE (all.size() == 2);
        REQUIRE (all[0].name == "one");
        REQUIRE (all[0].on);
        REQUIRE (all[1].name == "two");
        REQUIRE_FALSE (all[1].on);
        REQUIRE (received.trim().isEmpty());
    }

    // Brackets in brackets, and no end to them.
    for (const auto& deep : { juce::String::repeatedString ("[", 200000) + "}",
                              juce::String::repeatedString ("{\"a\":", 50000) + "1" + juce::String::repeatedString ("}", 50000),
                              "{\"a\":" + juce::String::repeatedString ("[", 900) + "}",
                              "{\"evt\":\"feedback\",\"name\":\"" + juce::String::repeatedString ("x", 5000) + "\",\"state\":\"on\"}" })
    {
        auto received = deep + R"({"evt":"feedback","name":"fine","state":"on"})";
        const auto all = os2l::takeFeedback (received);
        REQUIRE (all.size() == 1);
        REQUIRE (all[0].name == "fine");
        REQUIRE (received.isEmpty());
    }

    juce::String rubbish ("}}} {}{\"evt\":7}{\"evt\":\"feedback\"}not json}{\"evt\":\"feedback\",\"na");
    REQUIRE (os2l::takeFeedback (rubbish).empty());
    REQUIRE (rubbish == "{\"evt\":\"feedback\",\"na");
}

//==============================================================================
// Finding it
//==============================================================================

TEST_CASE ("the question asked of the network is a question", "[lights][mdns]")
{
    const auto bytes = bytesOf (mdns::question (service));

    REQUIRE (bytes == std::vector<int> { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                                         5, '_', 'o', 's', '2', 'l', 4, '_', 't', 'c', 'p', 5, 'l', 'o', 'c', 'a', 'l', 0,
                                         0, 12, 0x80, 1 });

    // Nobody answers themselves.
    REQUIRE_FALSE (read (mdns::question (service)).has_value());
}

TEST_CASE ("an answer has a port, or somebody to ask for it", "[lights][mdns]")
{
    const auto full = read (fullAnswer());
    REQUIRE (full.has_value());
    REQUIRE (full->port == 10123);

    // Only who it is. Asked next is where, with their name as they wrote it.
    Dns dns;
    dns.header (0x8400, 0, 1);
    dns.name ({ "_os2l", "_tcp", "local" });
    Dns instance;
    instance.name ({ "Lights. 2", "_os2l", "_tcp", "local" });
    dns.record (12, instance.bytes());

    const auto who = read (dns.bytes());
    REQUIRE (who.has_value());
    REQUIRE (who->port == 0);

    Dns expected;
    expected.header (0, 1, 0);
    expected.name ({ "Lights. 2", "_os2l", "_tcp", "local" });
    expected.word (33);
    expected.word (0x8001);
    REQUIRE (who->nextQuestion == expected.bytes());

    // And that answered.
    Dns where;
    where.header (0x8400, 0, 1);
    where.name ({ "Lights. 2", "_os2l", "_tcp", "local" });
    where.record (33, serviceRecord (9996));
    REQUIRE (read (where.bytes())->port == 9996);
}

TEST_CASE ("what is not an answer about the service is nothing", "[lights][mdns]")
{
    REQUIRE_FALSE (read (fullAnswer(), "_http._tcp").has_value());
    REQUIRE_FALSE (read ({}).has_value());

    // Something else's port, though it was asked of everyone at once.
    Dns other;
    other.header (0x8400, 0, 1);
    other.name ({ "Printer", "_ipp", "_tcp", "local" });
    other.record (33, serviceRecord (631));
    REQUIRE_FALSE (read (other.bytes()).has_value());

    // A service that says it is something else.
    Dns lying;
    lying.header (0x8400, 0, 1);
    lying.name ({ "_os2l", "_tcp", "local" });
    Dns instance;
    instance.name ({ "Printer", "_ipp", "_tcp", "local" });
    lying.record (12, instance.bytes());
    REQUIRE_FALSE (read (lying.bytes()).has_value());

    Dns none;
    none.header (0x8400, 0, 1);
    none.name ({ "Lights", "_os2l", "_tcp", "local" });
    none.record (33, serviceRecord (0));
    REQUIRE_FALSE (read (none.bytes()).has_value());
}

TEST_CASE ("a name that goes round in circles is let go of", "[lights][mdns]")
{
    Dns self;
    self.header (0x8400, 0, 1);
    self.pointer (12);
    self.record (33, serviceRecord (1));
    REQUIRE_FALSE (read (self.bytes()).has_value());

    Dns circle;
    circle.header (0x8400, 1, 1);
    circle.label ("a");
    circle.pointer (16);
    circle.pointer (12);
    circle.word (0);
    circle.record (33, serviceRecord (1));
    REQUIRE_FALSE (read (circle.bytes()).has_value());

    Dns outside;
    outside.header (0x8400, 0, 1);
    outside.pointer (0x3fff);
    outside.record (33, serviceRecord (1));
    REQUIRE_FALSE (read (outside.bytes()).has_value());
}

TEST_CASE ("an answer cut short or made of anything is survived", "[lights][mdns]")
{
    const auto whole = fullAnswer();

    // In memory of its own each time, so that a byte too far is found out.
    for (size_t size = 0; size < whole.getSize(); ++size)
    {
        const juce::MemoryBlock cut (whole.getData(), size);

        if (const auto answer = read (cut))
            REQUIRE (answer->port == 0);
    }

    juce::Random random (32);

    for (int i = 0; i < 20000; ++i)
    {
        auto data = whole;
        auto* bytes = static_cast<char*> (data.getData());

        for (int change = random.nextInt (6); --change >= 0;)
            bytes[random.nextInt ((int) data.getSize())] = (char) random.nextInt (256);

        if (i % 4 == 0)
        {
            data.setSize ((size_t) random.nextInt (300));
            random.fillBitsRandomly (data.getData(), data.getSize());
        }

        if (const auto answer = read (data))
            REQUIRE ((answer->port >= 0 && answer->port < 65536));
    }
}

//==============================================================================
// Over real connections
//==============================================================================

TEST_CASE ("lighting software is told the beat and has its buttons pressed", "[lights][os2l][network]")
{
    TestJuce juce;
    Software software;
    const auto start = juce::Time::getMillisecondCounterHiRes();

    Os2lClient client (software.address(), [start]
    {
        return BeatPosition { 0, (juce::Time::getMillisecondCounterHiRes() - start) / 300.0, 200.0 };
    });

    software.accept();
    REQUIRE (waitFor ([&] { return client.isConnected(); }));
    REQUIRE (client.getStatus().startsWith ("Connected"));

    client.pressButton ("strobe \"one\"", true);
    client.pressButton ({}, true);
    client.sendCommand (3, 50.0);
    client.pressButton ("strobe \"one\"", false);

    // Outside the macro: MSVC cannot take a raw string with escaped quotes in one.
    const auto expected = R"({"evt":"btn","name":"strobe \"one\"","state":"on"}{"evt":"cmd","id":3,"param":50.0}{"evt":"btn","name":"strobe \"one\"","state":"off"})";
    REQUIRE (software.hears (expected));

    const auto numBeats = [] (const juce::String& text)
    {
        auto count = 0;

        for (int i = 0; (i = text.indexOf (i, "\"evt\":\"beat\"")) >= 0; ++i)
            ++count;

        return count;
    };

    REQUIRE (software.hears ([&] (const auto& all) { return numBeats (all) >= 4; }));
    REQUIRE (software.received.contains ("\"change\":false"));
    REQUIRE (software.received.contains ("\"bpm\":200.00"));

    software.say (R"({"evt":"feedback","name":"strobe","state":"on"}{"evt":"feedback","name":"wash","st)");
    REQUIRE (waitFor ([&] { return client.isLit ("strobe"); }));
    REQUIRE_FALSE (client.isLit ("wash"));
    software.say (R"(ate":"on"}{"evt":"feedback","name":"strobe","state":"off"})");
    REQUIRE (waitFor ([&] { return client.isLit ("wash") && ! client.isLit ("strobe"); }));
}

TEST_CASE ("lighting software that goes away is gone back to", "[lights][os2l][network]")
{
    TestJuce juce;
    Software software;
    Os2lClient client (software.address(), [] { return BeatPosition { 0, juce::Time::getMillisecondCounterHiRes() / 200.0, 300.0 }; });

    for (int i = 0; i < 2; ++i)
    {
        software.accept();
        REQUIRE (waitFor ([&] { return client.isConnected(); }));
        REQUIRE (software.hears ("\"beat\""));
        software.say (R"({"evt":"feedback","name":"lit","state":"on"})");
        REQUIRE (waitFor ([&] { return client.isLit ("lit"); }));

        software.socket.reset();
        REQUIRE (waitFor ([&] { return ! client.isConnected(); }));

        // Nothing is kept to be sent late.
        client.pressButton ("late", true);
    }

    software.accept();
    REQUIRE (waitFor ([&] { return client.isConnected(); }));
    REQUIRE_FALSE (client.isLit ("lit"));
    REQUIRE (software.hears ("\"beat\""));
    REQUIRE_FALSE (software.received.contains ("late"));
}

TEST_CASE ("with nobody there it says so, and can be told to stop", "[lights][os2l][network]")
{
    TestJuce juce;
    juce::String nowhere;

    {
        Software software;
        nowhere = software.address();
    }

    Os2lClient client (nowhere, [] { return BeatPosition(); });
    REQUIRE (waitFor ([&] { return client.getStatus().startsWith ("Nothing answers"); }));
    REQUIRE_FALSE (client.isConnected());
}

namespace
{
    /** An Art-Net node, as far as listening goes. */
    struct Node
    {
        Node() { REQUIRE (socket.bindToPort (0, "127.0.0.1")); }

        juce::String address() const { return "127.0.0.1:" + juce::String (socket.getBoundPort()); }

        /** One packet, or nothing when none comes. */
        std::vector<int> next (int timeoutMs)
        {
            if (socket.waitUntilReady (true, timeoutMs) != 1)
                return {};

            unsigned char data[1500];
            const auto size = socket.read (data, sizeof (data), false);
            REQUIRE (size == 530);
            return { data, data + size };
        }

        std::vector<std::vector<int>> everything (int untilQuietMs)
        {
            std::vector<std::vector<int>> all;

            for (;;)
            {
                auto packet = next (untilQuietMs);

                if (packet.empty())
                    return all;

                all.push_back (std::move (packet));
            }
        }

        juce::DatagramSocket socket;
    };

    bool isDark (const std::vector<int>& packet)
    {
        return std::all_of (packet.begin() + 18, packet.end(), [] (int value) { return value == 0; });
    }
}

TEST_CASE ("lights are driven, and go out when they are switched off", "[lights][dmx][network]")
{
    TestJuce juce;
    Node node;

    LightController lights ([] (double) { return BeatPosition { 0, 0.0, 120.0 }; });

    LightSettings settings;
    settings.address = node.address();
    settings.universe = 3;
    settings.fixtures = { { "One", 1, "DRGB" } };
    lights.apply (settings);
    REQUIRE (node.next (200).empty());
    REQUIRE (lights.getDmxStatus() == "Off.");
    REQUIRE (juce::Uuid (lights.getSettings().sourceId).isNull() == false);

    settings = lights.getSettings();
    settings.dmx = true;
    lights.apply (settings);

    const auto first = node.next (2000);
    REQUIRE_FALSE (first.empty());
    REQUIRE (first[14] == 3);
    REQUIRE (first[18] == 255);
    REQUIRE_FALSE (isDark (first));
    const auto second = node.next (2000);
    REQUIRE (second[12] == first[12] + 1);
    REQUIRE (lights.isDmxConnected());
    REQUIRE (lights.getDmxStatus().contains ("Art-Net"));
    REQUIRE (lights.getShown().size() == 1);

    // About forty times a second.
    const auto start = juce::Time::getMillisecondCounter();
    auto count = 0;

    while (juce::Time::getMillisecondCounter() - start < 1000)
        if (! node.next (100).empty())
            ++count;

    // macOS may wake a program with no window up to 75 ms late to save power,
    // as it does on GitHub's machines, which makes each 25 ms wait about 100.
   #if JUCE_MAC
    constexpr auto fewest = 5;
   #else
    constexpr auto fewest = 15;
   #endif

    REQUIRE (count > fewest);
    REQUIRE (count < 60);

    lights.setBlackout (true);
    REQUIRE (waitFor ([&] { return isDark (node.next (1000)); }));
    lights.setBlackout (false);
    REQUIRE (waitFor ([&] { return ! isDark (node.next (1000)); }));
    lights.setBrightness (0.5f);
    REQUIRE (waitFor ([&] { return node.next (1000)[18] == 128; }));

    // Going to another universe leaves nothing on in this one.
    settings = lights.getSettings();
    REQUIRE (settings.brightness == 0.5f);
    settings.universe = 4;
    lights.apply (settings);
    std::vector<int> lastOfOld;

    REQUIRE (waitFor ([&]
    {
        const auto packet = node.next (1000);

        if (packet[14] == 3)
            lastOfOld = packet;

        return packet[14] == 4;
    }));
    REQUIRE (isDark (lastOfOld));

    settings.dmx = false;
    lights.apply (settings);
    const auto rest = node.everything (300);
    REQUIRE (rest.size() >= 3);
    REQUIRE (isDark (rest.back()));
    REQUIRE_FALSE (lights.isDmxConnected());
    REQUIRE (lights.getShown().empty());

    // On once more, and the application closed with it on.
    settings.dmx = true;
    lights.apply (settings);
    REQUIRE_FALSE (node.next (2000).empty());
    lights.stop();
    REQUIRE (isDark (node.everything (300).back()));
    lights.stop();
}

TEST_CASE ("lights that cannot be reached say why, until they can", "[lights][dmx][network]")
{
    TestJuce juce;
    LightController lights ([] (double) { return BeatPosition(); });

    LightSettings settings;
    settings.dmx = true;
    lights.apply (settings);
    REQUIRE (waitFor ([&] { return lights.getDmxStatus().contains ("address"); }));
    REQUIRE_FALSE (lights.isDmxConnected());

    settings.connection = DmxConnection::usbPro;
    lights.apply (settings);
    REQUIRE (waitFor ([&] { return lights.getDmxStatus().contains ("USB port"); }));
    settings.serialPort = "/dev/opendj-no-such-port";
    lights.apply (settings);
    REQUIRE (waitFor ([&] { return lights.getDmxStatus().contains ("no-such-port"); }));

    Node node;
    settings.connection = DmxConnection::artNet;
    settings.address = node.address();
    lights.apply (settings);
    REQUIRE (waitFor ([&] { return lights.isDmxConnected(); }));
    REQUIRE_FALSE (node.next (1000).empty());
}

TEST_CASE ("a whole network may be sent to", "[lights][dmx][network]")
{
    TestJuce juce;
    LightSettings settings;

    for (const auto& address : juce::IPAddress::getAllAddresses (false))
    {
        const auto everyone = juce::IPAddress::getInterfaceBroadcastAddress (address);

        // A connection with just one other on it has no everyone.
        if (everyone.isNull() || everyone == address || everyone.address[3] != 255)
            continue;

        // To the port for what nobody wants.
        settings.address = everyone.toString() + ":9";
        juce::String error;
        const auto output = DmxOutput::open (settings, error);
        REQUIRE (output != nullptr);

        // One may be turned away now and then. Not being allowed to is always.
        REQUIRE (waitFor ([&] { return output->send ({}); }));
    }
}

TEST_CASE ("nobody waits for an address that does not answer", "[lights][os2l][network]")
{
    TestJuce juce;
    LightController lights ([] (double) { return BeatPosition(); });

    const auto apply = [&lights] (const LightSettings& settings)
    {
        const auto start = juce::Time::getMillisecondCounter();
        lights.apply (settings);
        return (int) (juce::Time::getMillisecondCounter() - start);
    };

    LightSettings settings;
    settings.os2l = true;

    // One that has to be looked up, one that is nobody's, and one to be found.
    for (const auto* address : { "opendj-no-such-lights.local", "192.0.2.1", "" })
    {
        settings.os2l = true;
        settings.os2lAddress = address;
        INFO ("address \"" << address << "\"");
        REQUIRE (apply (settings) < 250);
        juce::Thread::sleep (100);      // well into it

        settings.os2l = false;
        REQUIRE (apply (settings) < 250);
        REQUIRE (lights.getOs2lStatus() == "Off.");
    }

    // Nor for a connection that is there, to be gone back to.
    Software software;
    settings.os2l = true;
    settings.os2lAddress = software.address();
    REQUIRE (apply (settings) < 250);
    software.accept();
    REQUIRE (waitFor ([&] { return lights.isOs2lConnected(); }));

    // Closing is where they are waited for, and it comes to an end.
    const auto start = juce::Time::getMillisecondCounter();
    lights.stop();
    REQUIRE (juce::Time::getMillisecondCounter() - start < 20000);
    REQUIRE (lights.getOs2lStatus() == "Off.");
}

TEST_CASE ("the controller's buttons reach the lighting software", "[lights][os2l][network]")
{
    TestJuce juce;
    Software software;
    std::atomic<double> ahead { 0.0 };

    LightController lights ([&ahead] (double seconds) { ahead = seconds; return BeatPosition(); });
    REQUIRE (lights.getOs2lStatus() == "Off.");
    lights.pressButton (0, true);

    LightSettings settings;
    settings.os2l = true;
    settings.os2lAddress = software.address();
    settings.buttons[2] = "strobe";
    settings.leadMs = 80.0;
    lights.apply (settings);
    software.accept();
    REQUIRE (waitFor ([&] { return lights.isOs2lConnected(); }));

    lights.pressButton (2, true);
    lights.pressButton (3, true);       // nothing by that name
    lights.pressButton (8, true);
    lights.pressButton (-1, true);
    lights.sendCommand (0, 0.5f);
    REQUIRE (software.hears (R"({"evt":"btn","name":"strobe","state":"on"}{"evt":"cmd","id":1,"param":50.0})"));
    REQUIRE (waitFor ([&] { return ahead.load() == 0.08; }));

    software.say (R"({"evt":"feedback","name":"strobe","state":"on"})");
    REQUIRE (waitFor ([&] { return lights.isButtonLit (2); }));
    REQUIRE_FALSE (lights.isButtonLit (3));
    REQUIRE_FALSE (lights.isButtonLit (99));

    // Renaming a button is no reason to hang up.
    settings = lights.getSettings();
    settings.buttons[3] = "fog";
    lights.apply (settings);
    REQUIRE (lights.isOs2lConnected());
    lights.pressButton (3, true);
    REQUIRE (software.hears ("fog"));

    settings.os2l = false;
    lights.apply (settings);
    REQUIRE_FALSE (lights.isOs2lConnected());
}

#if ! JUCE_WINDOWS
TEST_CASE ("a USB interface is written to whole, newlines and all", "[lights][dmx][serial]")
{
    const auto control = ::posix_openpt (O_RDWR | O_NOCTTY);
    REQUIRE (control >= 0);
    REQUIRE (::grantpt (control) == 0);
    REQUIRE (::unlockpt (control) == 0);

    SerialPort port;
    REQUIRE (port.open (::ptsname (control)));

    // Every byte there is, since a terminal would have its way with some.
    const auto message = dmx::usbProMessage (numbered());
    std::vector<char> received;

    for (int i = 0; i < 4; ++i)
    {
        REQUIRE (port.write (message.getData(), message.getSize()));

        while (received.size() < message.getSize() * (size_t) (i + 1))
        {
            char data[600];
            const auto size = ::read (control, data, sizeof (data));
            REQUIRE (size > 0);
            received.insert (received.end(), data, data + size);
        }

        REQUIRE (std::memcmp (received.data() + message.getSize() * (size_t) i, message.getData(), message.getSize()) == 0);
    }

    // Nobody taking anything is given up on, and before long.
    const auto start = juce::Time::getMillisecondCounter();
    auto written = true;

    for (int i = 0; i < 200 && written; ++i)
        written = port.write (message.getData(), message.getSize());

    REQUIRE_FALSE (written);
    REQUIRE (juce::Time::getMillisecondCounter() - start < 3000);

    ::close (control);
    REQUIRE_FALSE (port.write (message.getData(), message.getSize()));
    port.close();
    REQUIRE_FALSE (port.write (message.getData(), message.getSize()));
}

TEST_CASE ("what is not a port is not written to", "[lights][dmx][serial]")
{
    const juce::TemporaryFile file (".txt");
    REQUIRE (file.getFile().replaceWithText ("somebody's work"));

    LightSettings settings;
    settings.connection = DmxConnection::usbPro;
    settings.serialPort = file.getFile().getFullPathName();
    juce::String error;
    REQUIRE (DmxOutput::open (settings, error) == nullptr);
    REQUIRE (error.isNotEmpty());
    REQUIRE (file.getFile().loadFileAsString() == "somebody's work");

    SerialPort port;
    REQUIRE_FALSE (port.open ({}));
    REQUIRE_FALSE (port.open ("/dev/null"));
    REQUIRE_FALSE (port.open (juce::File::getSpecialLocation (juce::File::tempDirectory).getFullPathName()));
}
#endif
