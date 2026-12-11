/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "library/SeratoImport.h"
#include "library/TagContainers.h"

#include <cstring>

using Catch::Matchers::WithinAbs;

namespace
{
    juce::MemoryBlock utf16 (const juce::String& text)
    {
        juce::MemoryOutputStream out;

        for (auto* unit = text.toUTF16().getAddress(); *unit != 0; ++unit)
            out.writeShortBigEndian ((short) *unit);

        return out.getMemoryBlock();
    }

    juce::MemoryBlock field (const char* name, const juce::MemoryBlock& contents)
    {
        juce::MemoryOutputStream out;
        out.write (name, 4);
        out.writeIntBigEndian ((int) contents.getSize());
        out.write (contents.getData(), contents.getSize());
        return out.getMemoryBlock();
    }

    juce::MemoryBlock together (std::initializer_list<juce::MemoryBlock> parts)
    {
        juce::MemoryBlock all;

        for (const auto& part : parts)
            all.append (part.getData(), part.getSize());

        return all;
    }

    juce::MemoryBlock bigEndian (juce::uint32 value)
    {
        juce::MemoryOutputStream out;
        out.writeIntBigEndian ((int) value);
        return out.getMemoryBlock();
    }

    juce::MemoryBlock bigEndian (float value)
    {
        juce::uint32 bits = 0;
        std::memcpy (&bits, &value, sizeof (bits));
        return bigEndian (bits);
    }

    juce::MemoryBlock marker (const char* name, const juce::MemoryBlock& contents)
    {
        juce::MemoryOutputStream out;
        out.write (name, std::strlen (name) + 1);
        out.writeIntBigEndian ((int) contents.getSize());
        out.write (contents.getData(), contents.getSize());
        return out.getMemoryBlock();
    }

    juce::MemoryBlock cue (int slot, int milliseconds, const juce::String& name)
    {
        juce::MemoryOutputStream out;
        out.writeByte (0);
        out.writeByte ((char) slot);
        out.writeIntBigEndian (milliseconds);
        const char colour[] = { 0, (char) 0xcc, 0, 0, 0, 0 };
        out.write (colour, sizeof (colour));
        out.write (name.toRawUTF8(), name.getNumBytesAsUTF8() + 1);
        return out.getMemoryBlock();
    }

    /** As Serato writes it: lines of 72, no padding, and noughts after. */
    juce::MemoryBlock markers2 (std::initializer_list<juce::MemoryBlock> entries)
    {
        juce::MemoryOutputStream inner;
        inner.writeByte (1);
        inner.writeByte (1);

        for (const auto& entry : entries)
            inner.write (entry.getData(), entry.getSize());

        inner.writeByte (0);

        const auto text = juce::Base64::toBase64 (inner.getData(), inner.getDataSize()).trimCharactersAtEnd ("=");

        juce::MemoryOutputStream out;
        out.writeByte (1);
        out.writeByte (1);

        for (int i = 0; i < text.length(); i += 72)
        {
            if (i > 0)
                out.writeByte ('\n');

            out << text.substring (i, i + 72);
        }

        out.writeRepeatedByte (0, 100);
        return out.getMemoryBlock();
    }

    juce::MemoryBlock grid (std::initializer_list<juce::MemoryBlock> markers)
    {
        const char version[] = { 1, 0 };
        auto all = together ({ juce::MemoryBlock (version, 2), bigEndian ((juce::uint32) markers.size()) });

        for (const auto& one : markers)
            all.append (one.getData(), one.getSize());

        all.append ("\0", 1);
        return all;
    }

    juce::MemoryBlock object (const char* name, const juce::MemoryBlock& contents)
    {
        juce::MemoryOutputStream out;
        out.writeByte (0);
        out.write ("application/octet-stream", 25);
        out.writeByte (0);
        out.write (name, std::strlen (name) + 1);
        out.write (contents.getData(), contents.getSize());
        return out.getMemoryBlock();
    }

    /** A library with its music beside it, which is what it looks like on a
        disk that is not the one the system is on. */
    struct Fixture
    {
        Fixture()
        {
            folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("opendj-serato-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            serato = folder.getChildFile ("_Serato_");
            REQUIRE (serato.getChildFile ("Subcrates").createDirectory());
            REQUIRE (folder.getChildFile ("Music").createDirectory());

            yeah = folder.getChildFile ("Music/" + juce::String::fromUTF8 ("\xc3\x85ke - Yeah.mp3"));
            plain = folder.getChildFile ("Music/plain.wav");

            opendj::Id3Tag tag;
            tag.setText ("TIT2", "From the file");
            tag.frames.push_back ({ "GEOB", 0, object ("Serato Analysis", bigEndian (1u)) });
            tag.frames.push_back ({ "GEOB", 0, object ("Serato Markers2", markers2 ({
                marker ("COLOR", bigEndian (0x00993333u)),
                marker ("CUE", cue (0, 64012, "drop")),
                marker ("CUE", cue (3, 96000, juce::String::fromUTF8 ("sn\xc3\xb6"))),
                marker ("CUE", cue (9, 1000, "past the last pad")),
                marker ("LOOP", bigEndian (0u)),
                marker ("BPMLOCK", juce::MemoryBlock ("\0", 1)) })) });
            tag.frames.push_back ({ "GEOB", 0, object ("Serato BeatGrid", grid ({ together ({ bigEndian (2.5f), bigEndian (128.0f) }) })) });

            const auto bytes = tag.toBytes (0);
            REQUIRE (yeah.replaceWithData (bytes.getData(), bytes.getSize()));
            REQUIRE (plain.replaceWithText ("not really audio"));

            const auto pathOf = [this] (const juce::File& file)
            {
                return utf16 (file.getRelativePathFrom (folder).replaceCharacter ('\\', '/'));
            };

            const auto database = together ({
                field ("vrsn", utf16 ("2.0/Serato Scratch LIVE Database")),
                field ("otrk", together ({ field ("ttyp", utf16 ("mp3")), field ("pfil", pathOf (yeah)),
                                           field ("tsng", utf16 ("Yeah")), field ("tart", utf16 (juce::String::fromUTF8 ("\xc3\x85ke"))),
                                           field ("talb", utf16 ("Oi")), field ("tgen", utf16 ("Electro")),
                                           field ("tkey", utf16 ("Am")), field ("tcom", utf16 ("peak time")),
                                           field ("tlen", utf16 ("05:12.50")), field ("bmis", juce::MemoryBlock ("\0", 1)) })),
                field ("otrk", together ({ field ("pfil", pathOf (plain)), field ("ulbl", bigEndian (0x00ffffffu)) })),
                field ("otrk", field ("tsng", utf16 ("No path"))),
                field ("otrk", field ("pfil", utf16 ("Music/gone.mp3"))) });

            REQUIRE (serato.getChildFile ("database V2").replaceWithData (database.getData(), database.getSize()));

            const auto crate = together ({ field ("vrsn", utf16 ("1.0/Serato ScratchLive Crate")),
                                           field ("otrk", field ("ptrk", pathOf (plain))),
                                           field ("otrk", field ("ptrk", pathOf (yeah))) });
            REQUIRE (serato.getChildFile ("Subcrates/Techno%%Peak.crate").replaceWithData (crate.getData(), crate.getSize()));
            REQUIRE (serato.getChildFile ("Subcrates/Techno.crate").replaceWithText ({}));
        }

        ~Fixture() { folder.deleteRecursively(); }

        juce::File folder, serato, yeah, plain;
    };
}

TEST_CASE ("a Serato library is read into tracks and crates", "[library][serato]")
{
    Fixture fixture;

    // Given the folder itself, or the one it is in.
    REQUIRE (opendj::SeratoImport::read (fixture.folder).tracks.size() == 3);
    const auto collection = opendj::SeratoImport::read (fixture.serato);

    REQUIRE (collection.error.isEmpty());
    REQUIRE (collection.tracks.size() == 3);

    const auto& yeah = collection.tracks[0];
    REQUIRE (yeah.file == fixture.yeah);
    REQUIRE (yeah.title == "Yeah");
    REQUIRE (yeah.artist == juce::String::fromUTF8 ("\xc3\x85ke"));
    REQUIRE (yeah.album == "Oi");
    REQUIRE (yeah.genre == "Electro");
    REQUIRE (yeah.key == "Am");
    REQUIRE (yeah.comment == "peak time");
    REQUIRE_THAT (yeah.durationSeconds, WithinAbs (312.5, 1.0e-9));
    REQUIRE (yeah.colour == 0xff32cccdu);       // as it is shown, not as it is stored

    REQUIRE_THAT (yeah.hotCues[0], WithinAbs (64.012, 1.0e-9));
    REQUIRE (yeah.hotCueNames[0] == "drop");
    REQUIRE_THAT (yeah.hotCues[3], WithinAbs (96.0, 1.0e-9));
    REQUIRE (yeah.hotCueNames[3] == juce::String::fromUTF8 ("sn\xc3\xb6"));

    for (const auto slot : { 1, 2, 4, 5, 6, 7 })
        REQUIRE (yeah.hotCues[(size_t) slot] < 0.0);

    // A downbeat at 2.5 s, and bars of 1.875.
    REQUIRE (yeah.hasGrid);
    REQUIRE_THAT (yeah.bpm, WithinAbs (128.0, 1.0e-6));
    REQUIRE_THAT (yeah.firstBeatSeconds, WithinAbs (0.625, 1.0e-6));

    const auto& plain = collection.tracks[1];
    REQUIRE (plain.file == fixture.plain);
    REQUIRE (plain.colour == 0);                // white is for none
    REQUIRE_FALSE (plain.hasGrid);

    REQUIRE (collection.playlists.size() == 1);
    REQUIRE (collection.playlists[0].name == "Techno / Peak");
    REQUIRE (collection.playlists[0].files == std::vector<juce::File> { fixture.plain, fixture.yeah });

    opendj::Library library;
    REQUIRE (library.open (fixture.folder.getChildFile ("library.sqlite")).wasOk());
    const auto summary = opendj::importCollection (library, collection);
    REQUIRE (summary.tracksImported == 2);
    REQUIRE (summary.tracksMissing == 1);
    REQUIRE (summary.gridsImported == 1);
    REQUIRE (summary.hotCuesImported == 2);
    library.close();
}

TEST_CASE ("a Serato grid is taken when it has one tempo throughout", "[library][serato]")
{
    const auto read = [] (const juce::MemoryBlock& block)
    {
        opendj::ImportedTrack track;
        opendj::SeratoImport::readBeatGrid (block, track);
        return track;
    };

    // Sixteen beats in 7.5 s is 128.
    const auto steady = read (grid ({ together ({ bigEndian (0.5f), bigEndian (16u) }), together ({ bigEndian (8.0f), bigEndian (128.0f) }) }));
    REQUIRE (steady.hasGrid);
    REQUIRE_THAT (steady.firstBeatSeconds, WithinAbs (0.5, 1.0e-6));

    REQUIRE_FALSE (read (grid ({ together ({ bigEndian (0.5f), bigEndian (16u) }), together ({ bigEndian (8.0f), bigEndian (124.0f) }) })).hasGrid);

    // And nothing is made of nonsense.
    REQUIRE_FALSE (read ({}).hasGrid);
    REQUIRE_FALSE (read (grid ({})).hasGrid);
    REQUIRE_FALSE (read (grid ({ together ({ bigEndian (0.5f), bigEndian (0.0f) }) })).hasGrid);
    REQUIRE_FALSE (read (grid ({ together ({ bigEndian (0x7fc00000u), bigEndian (128.0f) }) })).hasGrid);

    const char version[] = { 1, 0 };
    REQUIRE_FALSE (read (together ({ juce::MemoryBlock (version, 2), bigEndian (0xffffffffu), bigEndian (0.5f), bigEndian (128.0f) })).hasGrid);
}

TEST_CASE ("a FLAC carries Serato's cues in its comments", "[library][serato]")
{
    const auto heading = [] (const char* name, const juce::MemoryBlock& contents)
    {
        // What an MP3 has, but for the byte that says how the text is written.
        const auto whole = object (name, contents);
        const auto text = juce::Base64::toBase64 (static_cast<const char*> (whole.getData()) + 1, whole.getSize() - 1);
        return text.trimCharactersAtEnd ("=");
    };

    opendj::FlacMetadata metadata;
    metadata.blocks.push_back ({ opendj::FlacMetadata::streamInfo, juce::MemoryBlock (34, true) });

    opendj::VorbisComments comments;
    comments.set ("SERATO_MARKERS_V2", heading ("Serato Markers2", markers2 ({ marker ("CUE", cue (2, 1500, "in")) })));
    comments.set ("SERATO_BEATGRID", heading ("Serato BeatGrid", grid ({ together ({ bigEndian (0.25f), bigEndian (120.0f) }) })));
    metadata.setComments (comments);

    const juce::TemporaryFile file (".flac");
    const auto bytes = metadata.toBytes (0);
    REQUIRE (file.getFile().replaceWithData (bytes.getData(), bytes.getSize()));

    opendj::ImportedTrack track;
    opendj::SeratoImport::readMarkers (file.getFile(), track);
    REQUIRE_THAT (track.hotCues[2], WithinAbs (1.5, 1.0e-9));
    REQUIRE (track.hotCueNames[2] == "in");
    REQUIRE (track.hasGrid);
    REQUIRE_THAT (track.bpm, WithinAbs (120.0, 1.0e-6));
}

TEST_CASE ("a folder with no Serato library in it says so, and a broken one does no harm", "[library][serato]")
{
    Fixture fixture;
    REQUIRE (opendj::SeratoImport::read (fixture.folder.getChildFile ("Music")).error.isNotEmpty());

    // Cut off anywhere at all.
    juce::MemoryBlock database;
    const auto file = fixture.serato.getChildFile ("database V2");
    REQUIRE (file.loadFileAsData (database));

    for (size_t size = 0; size < database.getSize(); size += 7)
    {
        REQUIRE (file.replaceWithData (database.getData(), size));
        REQUIRE (opendj::SeratoImport::read (fixture.serato).tracks.size() <= 3);
    }

    const auto whole = markers2 ({ marker ("CUE", cue (0, 64012, "drop")), marker ("CUE", cue (3, 96000, "more")) });

    for (size_t size = 0; size < whole.getSize(); ++size)
    {
        opendj::ImportedTrack track;
        opendj::SeratoImport::readMarkers2 (juce::MemoryBlock (whole.getData(), size), track);
        opendj::SeratoImport::readBeatGrid (juce::MemoryBlock (whole.getData(), size), track);
    }
}
