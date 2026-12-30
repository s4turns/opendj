/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "library/PioneerAnalysis.h"

#include <cmath>
#include <map>
#include <utility>
#include <vector>

using namespace opendj;
using namespace opendj::pioneer;

namespace
{
    juce::uint32 readBig32 (const juce::uint8* b)
    {
        return ((juce::uint32) b[0] << 24) | ((juce::uint32) b[1] << 16) | ((juce::uint32) b[2] << 8) | b[3];
    }

    int readBig16 (const juce::uint8* b)
    {
        return (b[0] << 8) | b[1];
    }

    /** A file's tags, by name, in order, each as its whole bytes. */
    std::vector<std::pair<juce::String, std::vector<juce::uint8>>> tagsOf (const juce::MemoryBlock& file)
    {
        const auto* bytes = static_cast<const juce::uint8*> (file.getData());
        REQUIRE (file.getSize() >= 28);
        REQUIRE (juce::String::fromUTF8 ((const char*) bytes, 4) == "PMAI");
        REQUIRE (readBig32 (bytes + 4) == 28);
        REQUIRE (readBig32 (bytes + 8) == file.getSize());

        std::vector<std::pair<juce::String, std::vector<juce::uint8>>> tags;
        size_t at = 28;

        while (at < file.getSize())
        {
            REQUIRE (at + 12 <= file.getSize());
            const auto length = readBig32 (bytes + at + 8);
            REQUIRE (length >= readBig32 (bytes + at + 4));
            REQUIRE (at + length <= file.getSize());
            tags.emplace_back (juce::String::fromUTF8 ((const char*) bytes + at, 4),
                               std::vector<juce::uint8> (bytes + at, bytes + at + length));
            at += length;
        }

        return tags;
    }

    juce::StringArray namesOf (const juce::MemoryBlock& file)
    {
        juce::StringArray names;

        for (const auto& [name, bytes] : tagsOf (file))
            names.add (name);

        return names;
    }

    Envelope envelopeOf (int entries, float peak, float low, float mid, float high)
    {
        Envelope e;
        e.peak.assign ((size_t) entries, peak);
        e.low.assign ((size_t) entries, low);
        e.mid.assign ((size_t) entries, mid);
        e.high.assign ((size_t) entries, high);
        return e;
    }
}

TEST_CASE ("Analysis folders are where players look for them", "[pioneer][anlz]")
{
    // The folders of rekordbox's own demo export, and the published test path.
    CHECK (analysisFolderFor ("/Contents/Loopmasters/UnknownAlbum/Demo Track 1.mp3") == "P016/0000875E");
    CHECK (analysisFolderFor ("/Contents/Loopmasters/UnknownAlbum/Demo Track 2.mp3") == "P053/0001D21F");
    CHECK (analysisFolderFor ("/Contents/ARTISTTEST1/ALBUMTEST1/TITLETEST1.mp3") == "P051/0001D603");
}

TEST_CASE ("A grid of one tempo counts bars from its downbeat", "[pioneer][anlz]")
{
    // 128 BPM from 25 ms, as rekordbox's demo track 1 has it: 368 beats.
    const auto grid = constantGrid (128.0, 0.025, 172.3);
    REQUIRE (grid.size() == 368);
    CHECK (grid[0].beatInBar == 1);
    CHECK (grid[0].milliseconds == 25);
    CHECK (grid[0].tempoHundredths == 12800);
    CHECK (grid[1].beatInBar == 2);
    CHECK (grid[1].milliseconds == 494);       // rekordbox's own beat 2
    CHECK (grid[4].beatInBar == 1);
    CHECK (grid.back().beatInBar == 4);

    // A downbeat a beat and a half in: the grid starts half a beat in, with
    // the beat before the downbeat, a 4.
    const auto later = constantGrid (120.0, 0.75, 10.0);
    REQUIRE (later.size() >= 3);
    CHECK (later[0].milliseconds == 250);
    CHECK (later[0].beatInBar == 4);
    CHECK (later[1].milliseconds == 750);
    CHECK (later[1].beatInBar == 1);
    CHECK (later[2].beatInBar == 2);

    // Further in, the bar is counted back to the start.
    const auto deep = constantGrid (120.0, 1.75, 10.0);
    CHECK (deep[0].milliseconds == 250);
    CHECK (deep[0].beatInBar == 2);

    CHECK (constantGrid (0.0, 0.0, 10.0).empty());
}

TEST_CASE ("Silence looks as rekordbox draws it", "[pioneer][anlz]")
{
    const auto silent = envelopeOf (600, 0, 0, 0, 0);

    for (auto b : waveforms::blueDetail (silent))
        CHECK (b == 0xe0);

    for (auto b : waveforms::bluePreview (silent))
        CHECK (b == 0xa2);

    for (auto b : waveforms::tinyPreview (silent))
        CHECK (b == 1);
}

TEST_CASE ("Loud music stands tall and coloured", "[pioneer][anlz]")
{
    // Bass-heavy and loud.
    const auto loud = envelopeOf (6000, 0.95f, 0.9f, 0.3f, 0.1f);

    const auto detail = waveforms::blueDetail (loud);
    REQUIRE (detail.size() == 6000);
    CHECK ((detail[100] & 0x1f) >= 28);

    const auto preview = waveforms::bluePreview (loud);
    REQUIRE (preview.size() == 400);
    CHECK ((preview[200] & 0x1f) >= 25);

    const auto colour = waveforms::colourDetail (loud);
    REQUIRE (colour.size() == 12000);
    const auto word = (colour[200] << 8) | colour[201];
    CHECK ((word >> 13) == 7);                   // red: the lows lead
    CHECK (((word >> 10) & 7) < 7);
    CHECK ((word & 3) == 0);                     // the two spare bits stay clear

    CHECK (waveforms::colourPreview (loud).size() == 7200);
    CHECK (waveforms::threeBandPreview (loud).size() == 3600);
    CHECK (waveforms::threeBandDetail (loud).size() == 18000);
}

TEST_CASE ("A short track fills its preview", "[pioneer][anlz]")
{
    // Fewer entries than columns: a column with none repeats the one before.
    const auto preview = waveforms::bluePreview (envelopeOf (150, 0.5f, 0.5f, 0.1f, 0.1f));
    REQUIRE (preview.size() == 400);
    CHECK (preview[399] != 0);
}

TEST_CASE ("The envelope has rekordbox's number of entries", "[pioneer][anlz]")
{
    CHECK (Envelope::entriesFor (44100, 44100.0) == 150);
    CHECK (Envelope::entriesFor (44101, 44100.0) == 151);
    CHECK (Envelope::entriesFor (48000 * 60, 48000.0) == 9000);

    // A tone of a second: 150 entries, all of them carrying it.
    const double rate = 44100.0;
    juce::AudioBuffer<float> tone (2, 44100);

    for (int i = 0; i < tone.getNumSamples(); ++i)
        for (int ch = 0; ch < 2; ++ch)
            tone.setSample (ch, i, 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * i / rate));

    EnvelopeBuilder builder (rate);

    // In odd-sized blocks, to cross entries inside a block.
    for (int start = 0; start < tone.getNumSamples(); start += 1000)
    {
        const auto n = juce::jmin (1000, tone.getNumSamples() - start);
        juce::AudioBuffer<float> block (2, n);

        for (int ch = 0; ch < 2; ++ch)
            block.copyFrom (ch, 0, tone, ch, start, n);

        builder.add (block, n);
    }

    const auto envelope = builder.finish();
    REQUIRE (envelope.size() == 150);
    CHECK (envelope.peak[75] > 0.45f);
    CHECK (envelope.peak[75] < 0.55f);
    CHECK (envelope.mid[75] > envelope.low[75]);     // 1 kHz is a mid
    CHECK (envelope.mid[75] > envelope.high[75]);
}

TEST_CASE ("Analysis files hold their tags in rekordbox's order", "[pioneer][anlz]")
{
    const juce::String path ("/Contents/Artist/Album/Track.mp3");
    const auto envelope = envelopeOf (30 * 150, 0.6f, 0.5f, 0.3f, 0.2f);
    const auto grid = constantGrid (125.0, 0.1, 30.0);

    std::vector<Cue> cues;
    cues.push_back (withNearestColour ({ 1, 1.5, "Drop" }, 0xe5, 0x48, 0x4d));
    cues.push_back (withNearestColour ({ 3, 12.25, {} }, 0x46, 0xa7, 0x58));

    const auto files = makeAnalysisFiles (path, envelope, grid, cues);

    CHECK (namesOf (files.dat) == juce::StringArray ({ "PPTH", "PVBR", "PQTZ", "PWAV", "PWV2", "PCOB", "PCOB" }));
    CHECK (namesOf (files.ext) == juce::StringArray ({ "PPTH", "PWV3", "PCOB", "PCOB", "PCO2", "PCO2", "PWV5", "PWV4" }));
    CHECK (namesOf (files.twoEx) == juce::StringArray ({ "PPTH", "PWV7", "PWV6", "PWVC" }));

    std::map<juce::String, std::vector<juce::uint8>> dat;

    for (const auto& [name, bytes] : tagsOf (files.dat))
        if (dat.count (name) == 0)
            dat[name] = bytes;

    // The path, in UTF-16 with its terminator counted.
    const auto& ppth = dat["PPTH"];
    CHECK (readBig32 (ppth.data() + 12) == (juce::uint32) (path.length() + 1) * 2);
    CHECK (ppth[16] == 0);
    CHECK (ppth[17] == '/');

    // The grid.
    const auto& pqtz = dat["PQTZ"];
    CHECK (readBig32 (pqtz.data() + 16) == 0x00080000u);
    CHECK (readBig32 (pqtz.data() + 20) == (juce::uint32) grid.size());
    CHECK (readBig16 (pqtz.data() + 24) == 1);
    CHECK (readBig16 (pqtz.data() + 26) == 12500);
    CHECK (readBig32 (pqtz.data() + 28) == 100);

    // The hot cues: two, A at 1.5 s and C at 12.25 s.
    const auto& pcob = dat["PCOB"];
    CHECK (readBig32 (pcob.data() + 12) == 1);
    CHECK (readBig16 (pcob.data() + 18) == 2);
    CHECK (readBig32 (pcob.data() + 24 + 12) == 1);
    CHECK (readBig32 (pcob.data() + 24 + 0x20) == 1500);
    CHECK (readBig32 (pcob.data() + 24 + 56 + 12) == 3);
    CHECK (readBig32 (pcob.data() + 24 + 56 + 0x20) == 12250);

    // The extended cues carry the name and a colour of the palette.
    for (const auto& [name, bytes] : tagsOf (files.ext))
    {
        if (name != "PCO2" || readBig32 (bytes.data() + 12) != 1)
            continue;

        CHECK (readBig16 (bytes.data() + 16) == 2);
        const auto* entry = bytes.data() + 20;
        CHECK (juce::String::fromUTF8 ((const char*) entry, 4) == "PCP2");
        const auto commentLength = readBig32 (entry + 0x28);
        CHECK (commentLength == 10);            // "Drop" and its terminator
        CHECK (readBig32 (entry + 8) == 0x2c + commentLength + 4 + 40);

        // The second, C, has no name: no comment bytes, and rekordbox's 88.
        const auto* second = entry + readBig32 (entry + 8);
        CHECK (readBig32 (second + 12) == 3);
        CHECK (readBig32 (second + 0x28) == 0);
        CHECK (readBig32 (second + 8) == 88);
        const auto* colour = entry + 0x2c + commentLength;
        CHECK (colour[0] > 0);
        CHECK (colour[1] > colour[3]);          // red, for slot one's red
    }

    // The detail waveforms run at 150 entries a second.
    for (const auto& [name, bytes] : tagsOf (files.ext))
    {
        if (name == "PWV3")
            CHECK (readBig32 (bytes.data() + 16) == 4500u);

        if (name == "PWV5")
            CHECK (readBig32 (bytes.data() + 20) == 0x00960305u);
    }
}

/** Writes analysis files of a made-up track where OPENDJ_PIONEER_OUT says, for
    reading them back with other tools by hand. */
TEST_CASE ("Write analysis files for comparison", "[.pioneer-write]")
{
    const auto out = juce::SystemStats::getEnvironmentVariable ("OPENDJ_PIONEER_OUT", {});

    if (out.isEmpty())
        SKIP ("OPENDJ_PIONEER_OUT is not set");

    const auto folder = juce::File (out).getSiblingFile ("anlz");
    REQUIRE (folder.createDirectory());

    Envelope envelope;

    for (int i = 0; i < 60 * 150; ++i)
    {
        const auto beat = (float) (0.5 + 0.5 * std::cos (i * 2.0 * juce::MathConstants<double>::pi / 70.0));
        envelope.peak.push_back (0.3f + 0.6f * beat);
        envelope.low.push_back (0.2f + 0.7f * beat);
        envelope.mid.push_back (0.3f);
        envelope.high.push_back (0.1f + 0.1f * beat);
    }

    std::vector<Cue> cues { withNearestColour ({ 1, 2.0, "Intro" }, 0xe5, 0x48, 0x4d),
                            withNearestColour ({ 2, 30.0, {} }, 0xff, 0x8b, 0x3e) };

    const auto files = makeAnalysisFiles ("/Contents/Artist/Album/Track.mp3", envelope,
                                          constantGrid (128.0, 0.2, 60.0), cues);

    REQUIRE (folder.getChildFile ("ANLZ0000.DAT").replaceWithData (files.dat.getData(), files.dat.getSize()));
    REQUIRE (folder.getChildFile ("ANLZ0000.EXT").replaceWithData (files.ext.getData(), files.ext.getSize()));
    REQUIRE (folder.getChildFile ("ANLZ0000.2EX").replaceWithData (files.twoEx.getData(), files.twoEx.getSize()));
}
