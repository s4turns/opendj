/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>

#include "analysis/TrackAnalysis.h"
#include "library/PioneerExport.h"

#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

using namespace opendj;
using namespace opendj::pioneer;

namespace
{
    void writeTone (const juce::File& file, juce::AudioFormat& format, double rate, int bits, double seconds)
    {
        juce::AudioBuffer<float> audio (2, (int) (rate * seconds));

        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            // A click each half second over a quiet tone, to give the waveform shape.
            const auto click = (i % (int) (rate / 2)) < 200 ? 0.8f : 0.0f;
            const auto v = click + 0.1f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / rate);
            audio.setSample (0, i, v);
            audio.setSample (1, i, v);
        }

        file.getParentDirectory().createDirectory();
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (new juce::FileOutputStream (file));
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                          .withSampleRate (rate)
                                                          .withNumChannels (2)
                                                          .withBitsPerSample (bits));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    }

    /** A library of three tracks, one of them needing no conversion, in a
        temporary folder, and an empty folder standing in for the stick. */
    struct Fixture
    {
        Fixture()
        {
            root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("opendj-stick-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            stick = root.getChildFile ("stick");
            REQUIRE (stick.createDirectory());
            REQUIRE (library.open (root.getChildFile ("library.sqlite")).wasOk());

            juce::WavAudioFormat wav;
            juce::FlacAudioFormat flac;
            plain = root.getChildFile ("music").getChildFile ("plain.wav");
            hiRes = root.getChildFile ("music").getChildFile ("hi-res.wav");
            lossless = root.getChildFile ("music").getChildFile ("lossless.flac");
            writeTone (plain, wav, 44100.0, 16, 3.0);
            writeTone (hiRes, wav, 96000.0, 24, 3.0);
            writeTone (lossless, flac, 44100.0, 16, 3.0);

            // A cover beside them all, wider than it is tall.
            {
                juce::Image cover (juce::Image::RGB, 300, 200, true);
                juce::Graphics g (cover);
                g.fillAll (juce::Colours::darkred);
                g.setColour (juce::Colours::white);
                g.fillEllipse (100.0f, 50.0f, 100.0f, 100.0f);

                juce::MemoryOutputStream jpeg;
                juce::JPEGImageFormat format;
                REQUIRE (format.writeImageToStream (cover, jpeg));
                REQUIRE (plain.getSiblingFile ("cover.jpg").replaceWithData (jpeg.getData(), jpeg.getDataSize()));
            }

            add (plain, "Plain", "Artist One", "Album: One", 120.0);
            add (hiRes, "High resolution", "Artist Two", {}, 125.0);
            add (lossless, "Lossless", {}, {}, 0.0);

            HotCues cues;
            cues.fill (-1.0);
            cues[0] = 0.5;
            cues[3] = 2.0;
            REQUIRE (library.setHotCues (plain, cues));
            library.setHotCueName (plain, 0, 0.5, "Drop");
            REQUIRE (library.setTrackDetails (plain, 4, 0xffe0433e, "A comment"));

            peakTime = library.createPlaylist ("Techno / Peak time");
            REQUIRE (library.addToPlaylist (peakTime, { hiRes, plain }));
            warmUp = library.createPlaylist ("Warm-up");
            REQUIRE (library.addToPlaylist (warmUp, { lossless }));
        }

        ~Fixture()
        {
            library.close();
            root.deleteRecursively();
        }

        void add (const juce::File& file, const juce::String& title, const juce::String& artist,
                  const juce::String& album, double bpm)
        {
            TrackRecord record;
            record.file = file;
            record.title = title;
            record.artist = artist;
            record.album = album;
            record.durationSeconds = 3.0;
            record.fileSize = file.getSize();
            record.fileModified = file.getLastModificationTime().toMilliseconds();
            REQUIRE (library.upsertTrack (record) > 0);

            if (bpm > 0.0)
            {
                TrackAnalysis analysis;
                analysis.bpm = bpm;
                analysis.firstBeatSeconds = 0.1;
                analysis.confidence = 0.9f;
                library.store (file, analysis, 3.0);
            }
        }

        ExportResult exportAll (Players players = Players::any)
        {
            ExportOptions options;
            options.stick = stick;
            options.players = players;
            ExportProgress progress;
            return StickExport::run (library, options, progress);
        }

        juce::StringArray filesOnStick() const
        {
            juce::StringArray files;

            for (const auto& f : stick.findChildFiles (juce::File::findFiles, true, "*"))
                files.add (f.getRelativePathFrom (stick).replaceCharacter ('\\', '/'));

            files.sort (true);
            return files;
        }

        juce::File root, stick, plain, hiRes, lossless;
        juce::int64 peakTime = 0, warmUp = 0;
        Library library;
    };

    bool contains (const juce::MemoryBlock& block, const juce::String& text)
    {
        const auto utf8 = text.toUTF8();
        const auto* begin = static_cast<const char*> (block.getData());
        const auto* end = begin + block.getSize();
        const auto* bytes = utf8.getAddress();
        return std::search (begin, end, bytes, bytes + std::strlen (bytes)) != end;
    }
}

TEST_CASE ("Paths on the stick are ones FAT32 and the players take", "[pioneer][export]")
{
    CHECK (StickExport::devicePathFor ("Artist", "Album", "Title.MP3") == "/Contents/Artist/Album/Title.mp3");
    CHECK (StickExport::devicePathFor ({}, {}, "a.wav") == "/Contents/UnknownArtist/UnknownAlbum/a.wav");
    CHECK (StickExport::devicePathFor ("AC/DC", "What? \"Yes\": no|", "x.mp3") == "/Contents/AC_DC/What_ _Yes__ no_/x.mp3");
    CHECK (StickExport::devicePathFor ("Mr.", "Album ", "x.mp3") == "/Contents/Mr_/Album/x.mp3");

    const auto longName = juce::String::repeatedString ("abcdefghij", 8);
    CHECK (StickExport::devicePathFor (longName, "A", "x.mp3") == "/Contents/" + longName.substring (0, 48) + "/A/x.mp3");
}

TEST_CASE ("A slash in a playlist's name makes folders", "[pioneer][export]")
{
    CHECK (StickExport::playlistPath ("Techno / Peak time") == juce::StringArray ({ "Techno", "Peak time" }));
    CHECK (StickExport::playlistPath ("Sets/2026/March") == juce::StringArray ({ "Sets", "2026", "March" }));
    CHECK (StickExport::playlistPath ("Plain") == juce::StringArray ({ "Plain" }));
    CHECK (StickExport::playlistPath (" / ") == juce::StringArray ({ "/" }));
}

TEST_CASE ("Track colours become rekordbox's", "[pioneer][export]")
{
    CHECK (StickExport::colourIdFor (0) == 0);
    CHECK (StickExport::colourIdFor (0xfff06ab0) == 1);     // pink
    CHECK (StickExport::colourIdFor (0xffe0433e) == 2);     // red
    CHECK (StickExport::colourIdFor (0xfff08a24) == 3);     // orange
    CHECK (StickExport::colourIdFor (0xffe8c832) == 4);     // yellow
    CHECK (StickExport::colourIdFor (0xff4cb85c) == 5);     // green
    CHECK (StickExport::colourIdFor (0xff35c2f0) == 6);     // aqua
    CHECK (StickExport::colourIdFor (0xff3f6fe0) == 7);     // blue
    CHECK (StickExport::colourIdFor (0xff8f55d8) == 8);     // purple
    CHECK (StickExport::colourIdFor (0xff0000ff) == 7);     // imported, nearest
    CHECK (StickExport::colourIdFor (0xff808080) == 0);     // grey has no hue
}

TEST_CASE ("A library goes onto a stick, and again", "[pioneer][export]")
{
    Fixture fixture;

    const auto first = fixture.exportAll();
    INFO (first.error << " " << first.problems.joinIntoString ("; "));
    REQUIRE (first.ok);
    CHECK (first.tracks == 3);
    CHECK (first.converted == 2);            // the FLAC and the 96 kHz WAV
    CHECK (first.playlists == 2);
    CHECK (first.problems.isEmpty());

    const auto files = fixture.filesOnStick();
    CHECK (files.contains ("Contents/Artist One/Album_ One/plain.wav"));
    CHECK (files.contains ("Contents/Artist Two/UnknownAlbum/hi-res.wav"));
    CHECK (files.contains ("Contents/UnknownArtist/UnknownAlbum/lossless.wav"));
    CHECK (files.contains ("PIONEER/rekordbox/export.pdb"));
    CHECK (files.contains ("PIONEER/opendj-export.json"));

    int analysis = 0;

    for (const auto& f : files)
        analysis += f.startsWith ("PIONEER/USBANLZ/") ? 1 : 0;

    CHECK (analysis == 9);

    // One picture for the three, as rekordbox keeps it: 80 and 240 pixels square.
    CHECK (files.contains ("PIONEER/Artwork/00001/a1.jpg"));
    CHECK (files.contains ("PIONEER/Artwork/00001/a1_m.jpg"));
    CHECK_FALSE (files.contains ("PIONEER/Artwork/00001/a2.jpg"));

    const std::vector<std::pair<juce::String, int>> sizes { { "a1.jpg", 80 }, { "a1_m.jpg", 240 } };

    for (const auto& [name, side] : sizes)
    {
        const auto picture = juce::ImageFileFormat::loadFrom (fixture.stick.getChildFile ("PIONEER/Artwork/00001").getChildFile (name));
        CHECK (picture.getWidth() == side);
        CHECK (picture.getHeight() == side);
    }

    // What the folders are called comes from the path, as on a player.
    const auto folder = analysisFolderFor ("/Contents/Artist One/Album_ One/plain.wav");
    CHECK (files.contains ("PIONEER/USBANLZ/" + folder + "/ANLZ0000.DAT"));

    // The converted copy is plain 48 kHz PCM.
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (
            new juce::FileInputStream (fixture.stick.getChildFile ("Contents/Artist Two/UnknownAlbum/hi-res.wav")), true));
        REQUIRE (reader != nullptr);
        CHECK (reader->sampleRate == 48000.0);
        CHECK (reader->bitsPerSample == 24);
    }

    // The copy that needed nothing is the same file.
    CHECK (fixture.stick.getChildFile ("Contents/Artist One/Album_ One/plain.wav").hasIdenticalContentTo (fixture.plain));

    juce::MemoryBlock pdb;
    REQUIRE (fixture.stick.getChildFile ("PIONEER/rekordbox/export.pdb").loadFileAsData (pdb));
    CHECK (pdb.getSize() % 4096 == 0);
    CHECK (contains (pdb, "/Contents/Artist One/Album_ One/plain.wav"));
    CHECK (contains (pdb, "Peak time"));
    CHECK (contains (pdb, "Techno"));
    CHECK (contains (pdb, "A comment"));
    CHECK (contains (pdb, "/PIONEER/Artwork/00001/a1.jpg"));

    // Again, with nothing changed: nothing is written but the library itself.
    const auto plainCopy = fixture.stick.getChildFile ("Contents/Artist One/Album_ One/plain.wav");
    const auto before = plainCopy.getLastModificationTime();
    juce::Thread::sleep (1100);

    const auto second = fixture.exportAll();
    REQUIRE (second.ok);
    CHECK (second.reused == 3);
    CHECK (second.tracks == 3);
    CHECK (fixture.filesOnStick() == files);
    CHECK (plainCopy.getLastModificationTime() == before);

    // For the newer players the FLAC and the 96 kHz WAV go as they are, and
    // the FLAC's WAV goes.
    const auto newer = fixture.exportAll (Players::newer);
    REQUIRE (newer.ok);
    CHECK (newer.converted == 0);
    CHECK (newer.reused == 1);
    const auto now = fixture.filesOnStick();
    CHECK (now.contains ("Contents/UnknownArtist/UnknownAlbum/lossless.flac"));
    CHECK_FALSE (now.contains ("Contents/UnknownArtist/UnknownAlbum/lossless.wav"));
    CHECK (fixture.stick.getChildFile ("Contents/Artist Two/UnknownAlbum/hi-res.wav").hasIdenticalContentTo (fixture.hiRes));
}

TEST_CASE ("Only chosen playlists go, and what is not OpenDJ's stays", "[pioneer][export]")
{
    Fixture fixture;
    REQUIRE (fixture.exportAll().ok);

    // Somebody's own file on the stick, where a track would go.
    const auto theirs = fixture.stick.getChildFile ("notes.txt");
    REQUIRE (theirs.replaceWithText ("mine"));

    ExportOptions options;
    options.stick = fixture.stick;
    options.wholeLibrary = false;
    options.playlists = { fixture.warmUp };
    ExportProgress progress;
    const auto result = StickExport::run (fixture.library, options, progress);
    REQUIRE (result.ok);
    CHECK (result.tracks == 1);
    CHECK (result.playlists == 1);

    const auto files = fixture.filesOnStick();
    CHECK (files.contains ("Contents/UnknownArtist/UnknownAlbum/lossless.wav"));
    CHECK_FALSE (files.contains ("Contents/Artist One/Album_ One/plain.wav"));
    CHECK_FALSE (fixture.stick.getChildFile ("Contents/Artist One").exists());
    CHECK (theirs.existsAsFile());
}

TEST_CASE ("A file in the way is not overwritten", "[pioneer][export]")
{
    Fixture fixture;
    const auto inTheWay = fixture.stick.getChildFile ("Contents/Artist One/Album_ One/plain.wav");
    REQUIRE (inTheWay.getParentDirectory().createDirectory());
    REQUIRE (inTheWay.replaceWithText ("somebody else's"));

    REQUIRE (fixture.exportAll().ok);
    CHECK (inTheWay.loadFileAsString() == "somebody else's");
    CHECK (fixture.stick.getChildFile ("Contents/Artist One/Album_ One/plain (2).wav").existsAsFile());
}

TEST_CASE ("A stick rekordbox exported to is refused", "[pioneer][export]")
{
    Fixture fixture;

    const auto pdb = fixture.stick.getChildFile ("PIONEER/rekordbox/export.pdb");
    REQUIRE (pdb.getParentDirectory().createDirectory());
    REQUIRE (pdb.replaceWithText ("rekordbox's"));

    CHECK (StickExport::refusalFor (fixture.stick).contains ("rekordbox library"));
    const auto refused = fixture.exportAll();
    CHECK_FALSE (refused.ok);
    CHECK (pdb.loadFileAsString() == "rekordbox's");

    // Ours, until rekordbox writes over it.
    REQUIRE (pdb.deleteFile());
    REQUIRE (fixture.exportAll().ok);
    CHECK (StickExport::refusalFor (fixture.stick).isEmpty());

    juce::MemoryBlock data;
    REQUIRE (pdb.loadFileAsData (data));
    static_cast<char*> (data.getData())[100] ^= 1;
    REQUIRE (pdb.replaceWithData (data.getData(), data.getSize()));
    CHECK (StickExport::refusalFor (fixture.stick).contains ("since OpenDJ"));
}

TEST_CASE ("A stopped export leaves a stick that works", "[pioneer][export]")
{
    Fixture fixture;

    ExportOptions options;
    options.stick = fixture.stick;
    ExportProgress progress;
    progress.stop = true;
    const auto result = StickExport::run (fixture.library, options, progress);
    CHECK_FALSE (result.ok);
    CHECK (result.error.startsWith ("Stopped"));
    CHECK (result.tracks == 0);

    // The library and the list of what is OpenDJ's are there, so the next
    // export picks up from it.
    CHECK (fixture.stick.getChildFile ("PIONEER/rekordbox/export.pdb").existsAsFile());
    CHECK (StickExport::refusalFor (fixture.stick).isEmpty());
    CHECK_FALSE (fixture.stick.getChildFile ("Contents").exists());
    CHECK_FALSE (fixture.stick.getChildFile ("PIONEER/USBANLZ").exists());
    CHECK (fixture.exportAll().ok);
}

/** Exports the fixture's library to the stick or folder OPENDJ_PIONEER_STICK
    names, such as a FAT32 disk image, for reading back with other tools by
    hand. */
TEST_CASE ("Write a stick for comparison", "[.pioneer-stick]")
{
    const auto out = juce::SystemStats::getEnvironmentVariable ("OPENDJ_PIONEER_STICK", {});

    if (out.isEmpty())
        SKIP ("OPENDJ_PIONEER_STICK is not set");

    Fixture fixture;
    fixture.stick = juce::File (out);
    REQUIRE (fixture.stick.createDirectory());

    const auto result = fixture.exportAll();
    INFO (result.error << " " << result.warnings.joinIntoString ("; "));
    REQUIRE (result.ok);

    // No "._" files beside OpenDJ's own, which a Mac leaves on FAT32.
    for (const auto& f : fixture.stick.findChildFiles (juce::File::findFilesAndDirectories, true, "._*"))
        FAIL_CHECK (f.getFullPathName());
}
