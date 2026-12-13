/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "library/CoverArt.h"
#include "library/LibraryScanner.h"
#include "library/TagContainers.h"
#include "library/TagReader.h"
#include "library/TagWriter.h"

#include <cstring>

#if ! JUCE_WINDOWS
 #include <sys/stat.h>
 #include <unistd.h>
#endif

using namespace opendj;
using Catch::Matchers::WithinAbs;

namespace
{
    juce::String utf8 (const char* text) { return juce::String::fromUTF8 (text); }

    juce::MemoryBlock fileBytes (const juce::File& file)
    {
        juce::MemoryBlock data;
        REQUIRE (file.loadFileAsData (data));
        return data;
    }

    juce::MemoryBlock tailOf (const juce::MemoryBlock& data, size_t start)
    {
        REQUIRE (start <= data.getSize());
        return juce::MemoryBlock (static_cast<const char*> (data.getData()) + start, data.getSize() - start);
    }

    /** Something to stand for the audio, with every byte in it. */
    juce::MemoryBlock noise (size_t size)
    {
        juce::MemoryBlock data (size);
        juce::Random random (4);
        random.fillBitsRandomly (data.getData(), size);

        auto* bytes = static_cast<unsigned char*> (data.getData());
        bytes[0] = 0xff;    // an MP3 frame, as far as a header goes
        bytes[1] = 0xfb;
        bytes[2] = 0x90;
        bytes[3] = 0x00;
        return data;
    }

    juce::MemoryBlock png()
    {
        juce::Image image (juce::Image::RGB, 8, 4, true);
        image.clear (image.getBounds(), juce::Colours::red);

        juce::MemoryOutputStream out;
        juce::PNGImageFormat format;
        REQUIRE (format.writeImageToStream (image, out));
        return out.getMemoryBlock();
    }

    struct Folder
    {
        Folder()
            : folder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("opendj-tags-test-" + juce::String (juce::Random::getSystemRandom().nextInt64())))
        {
            REQUIRE (folder.createDirectory());
        }

        ~Folder() { folder.deleteRecursively(); }

        juce::File file (const juce::String& name) const { return folder.getChildFile (name); }

        juce::File write (const juce::String& name, std::initializer_list<juce::MemoryBlock> parts) const
        {
            juce::MemoryBlock all;

            for (const auto& part : parts)
                all.append (part.getData(), part.getSize());

            REQUIRE (file (name).replaceWithData (all.getData(), all.getSize()));
            return file (name);
        }

        /** Nothing but music may be left lying about. */
        int numFiles() const { return folder.getNumberOfChildFiles (juce::File::findFiles); }

        juce::File folder;
    };

    /** Writes tags the way the library does, without a library. */
    juce::Result edit (const juce::File& file, const TagEdit& change)
    {
        const auto working = TagWriter::workingFileFor (file);
        auto result = TagWriter::prepare (file, change, working);

        if (result.wasOk() && ! working.replaceFileIn (file))
            result = juce::Result::fail ("replace");

        working.deleteFile();
        return result;
    }

    TrackTags tagsOf (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        return TagReader::read (formats, file);
    }

    Id3Tag id3Of (const juce::File& file)
    {
        juce::FileInputStream in (file);
        const auto tag = Id3Tag::read (in);
        REQUIRE (tag.has_value());
        REQUIRE (tag->complete);
        return *tag;
    }

    juce::MemoryBlock ownFrame()
    {
        // What another application put there, with bytes that look like things
        // they are not.
        const unsigned char data[] = { 0, 'a', '/', 'b', 0, 0, 'X', 0, 0xff, 0x00, 0xff, 0xe0, 'I', 'D', '3', 0 };
        return juce::MemoryBlock (data, sizeof (data));
    }

    Id3Tag ordinaryTag (int major)
    {
        Id3Tag tag;
        tag.major = major;
        tag.setText ("TIT2", "Old title");
        tag.setText ("TPE1", utf8 ("\xc3\x85ke"));
        tag.setText ("TBPM", "128");
        tag.frames.push_back ({ "GEOB", 0, ownFrame() });
        tag.frames.push_back ({ "PRIV", 0x4000, ownFrame() });
        return tag;
    }

    juce::File writeFlac (const Folder& folder, const juce::String& name)
    {
        juce::AudioBuffer<float> audio (2, 44100);

        for (int i = 0; i < audio.getNumSamples(); ++i)
            for (int channel = 0; channel < 2; ++channel)
                audio.setSample (channel, i, 0.5f * std::sin ((float) i * 0.05f * (float) (channel + 1)));

        const auto file = folder.file (name);
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        const auto writer = flac.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (44100.0)
                                                                                           .withNumChannels (2)
                                                                                           .withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        return file;
    }

    juce::AudioBuffer<float> decodeFlac (const juce::File& file)
    {
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::AudioFormatReader> reader (flac.createReaderFor (file.createInputStream().release(), true));
        REQUIRE (reader != nullptr);

        juce::AudioBuffer<float> audio (2, (int) reader->lengthInSamples);
        REQUIRE (reader->read (&audio, 0, audio.getNumSamples(), 0, true, true));
        return audio;
    }
}

TEST_CASE ("editing an MP3 changes what was edited and nothing else", "[tags][writer]")
{
    for (const auto major : { 3, 4 })
    {
        INFO ("ID3v2." << major);
        Folder folder;
        const auto audio = noise (50000);
        const auto before = ordinaryTag (major);
        const auto file = folder.write ("a.mp3", { before.toBytes (100), audio });

        TagEdit change;
        change.title = utf8 ("Sn\xc3\xb6 \xe6\x9d\xb1\xe4\xba\xac");    // Latin-1 and not
        change.genre = "Techno";
        change.comment = "peak time";
        REQUIRE (edit (file, change).wasOk());

        const auto tags = tagsOf (file);
        REQUIRE (tags.title == *change.title);
        REQUIRE (tags.artist == utf8 ("\xc3\x85ke"));
        REQUIRE (tags.genre == "Techno");
        REQUIRE (tags.comment == "peak time");
        REQUIRE_THAT (tags.bpm, WithinAbs (128.0, 1.0e-9));

        const auto after = id3Of (file);
        REQUIRE (after.major == major);
        REQUIRE (tailOf (fileBytes (file), (size_t) after.length) == audio);

        // The frames nobody here understands, to the byte, flags and all.
        for (size_t i = 0; i < before.frames.size(); ++i)
        {
            REQUIRE (after.frames[i].id == before.frames[i].id);
            REQUIRE (after.frames[i].flags == before.frames[i].flags);

            if (i != 0)
                REQUIRE (after.frames[i].body == before.frames[i].body);
        }

        REQUIRE (folder.numFiles() == 1);
    }
}

TEST_CASE ("an edit can be undone by another", "[tags][writer]")
{
    Folder folder;
    const auto file = folder.write ("a.mp3", { ordinaryTag (3).toBytes (0), noise (5000) });

    TagEdit change;
    change.title = "New";
    change.comment = "something";
    REQUIRE (edit (file, change).wasOk());

    TagEdit back;
    back.title = "Old title";
    back.comment = juce::String();
    REQUIRE (edit (file, back).wasOk());

    const auto tag = id3Of (file);
    REQUIRE (tag.frames.size() == ordinaryTag (3).frames.size());
    REQUIRE (tagsOf (file).title == "Old title");
    REQUIRE (tagsOf (file).comment.isEmpty());
}

TEST_CASE ("a comment is told from the notes other software keeps as comments", "[tags][writer]")
{
    Folder folder;
    Id3Tag tag;
    const char normalisation[] = "\0engiTunNORM\0 00000A2B";
    const juce::MemoryBlock own (normalisation, sizeof (normalisation) - 1);
    tag.frames.push_back ({ "COMM", 0, own });
    const auto file = folder.write ("a.mp3", { tag.toBytes (0), noise (5000) });

    REQUIRE (tagsOf (file).comment.isEmpty());

    TagEdit change;
    change.comment = utf8 ("\xe6\x9d\xb1");
    REQUIRE (edit (file, change).wasOk());
    REQUIRE (tagsOf (file).comment == *change.comment);

    change.comment = "again";
    REQUIRE (edit (file, change).wasOk());
    REQUIRE (tagsOf (file).comment == "again");

    const auto after = id3Of (file);
    REQUIRE (after.frames.size() == 2);
    REQUIRE (after.frames[0].body == own);
}

TEST_CASE ("an MP3 with no tag is given one, and an old one at the end is kept in step", "[tags][writer]")
{
    Folder folder;
    const auto audio = noise (5000);

    juce::MemoryBlock old (128, true);
    old.copyFrom ("TAGOld title", 0, 12);
    old.copyFrom ("Old artist", 33, 10);

    const auto file = folder.write ("a.mp3", { audio, old });

    TagEdit change;
    change.title = "New";
    REQUIRE (edit (file, change).wasOk());

    const auto tags = tagsOf (file);
    REQUIRE (tags.title == "New");
    REQUIRE (tags.artist == "Old artist");

    // Other players would not look at the end for it any more.
    const auto tag = id3Of (file);
    REQUIRE (tag.frames.size() == 2);
    REQUIRE (tag.frames[1].id == "TPE1");

    const auto data = tailOf (fileBytes (file), (size_t) tag.length);
    REQUIRE (data.getSize() == audio.getSize() + 128);
    REQUIRE (std::memcmp (data.getData(), audio.getData(), audio.getSize()) == 0);
    REQUIRE (tailOf (data, audio.getSize() + 3).toString().startsWith ("New"));
}

TEST_CASE ("a tag that is unsynchronised or has an extended header is followed", "[tags][writer]")
{
    Folder folder;
    const auto audio = noise (5000);

    // By hand: unsynchronised, an extended header, a title, and padding.
    juce::MemoryOutputStream body;
    body.writeIntBigEndian (6);
    body.writeRepeatedByte (0, 6);
    body.write ("TIT2", 4);
    body.writeIntBigEndian (4);
    body.writeShort (0);
    const unsigned char title[] = { 0, 0xff, 0x00, 'A', 'b' };   // a y with dots, then "Ab"
    body.write (title, sizeof (title));
    body.writeRepeatedByte (0, 20);

    juce::MemoryOutputStream tag;
    const unsigned char header[] = { 'I', 'D', '3', 3, 0, 0xc0, 0, 0, 0, (unsigned char) body.getDataSize() };
    tag.write (header, sizeof (header));
    tag.write (body.getData(), body.getDataSize());

    const auto file = folder.write ("a.mp3", { tag.getMemoryBlock(), audio });

    TagEdit change;
    change.artist = "Somebody";
    REQUIRE (edit (file, change).wasOk());
    REQUIRE (tagsOf (file).title == utf8 ("\xc3\xbf" "Ab"));
    REQUIRE (tagsOf (file).artist == "Somebody");
    REQUIRE (tailOf (fileBytes (file), (size_t) id3Of (file).length) == audio);
}

TEST_CASE ("a file that cannot be followed is left exactly as it was", "[tags][writer]")
{
    Folder folder;
    const auto audio = noise (3000);

    auto old = ordinaryTag (3).toBytes (0);
    static_cast<char*> (old.getData())[3] = 2;                      // ID3v2.2

    auto overrun = ordinaryTag (3).toBytes (0);
    static_cast<unsigned char*> (overrun.getData())[14] = 0x7f;     // a frame bigger than the tag

    auto lost = ordinaryTag (3).toBytes (10);
    static_cast<char*> (lost.getData())[lost.getSize() - 3] = 'x';  // something in the padding

    auto wrongSizes = ordinaryTag (4).toBytes (0);
    static_cast<unsigned char*> (wrongSizes.getData())[17] = 0x80;  // a size 2.4 does not have

    const juce::MemoryBlock cutShort (ordinaryTag (3).toBytes (0).getData(), 30);

    for (const auto& header : { old, overrun, lost, wrongSizes })
    {
        const auto file = folder.write ("a.mp3", { header, audio });
        const auto before = fileBytes (file);

        TagEdit change;
        change.title = "New";
        REQUIRE (edit (file, change).failed());
        REQUIRE (fileBytes (file) == before);
        REQUIRE (folder.numFiles() == 1);
    }

    TagEdit change;
    change.title = "New";
    REQUIRE (edit (folder.write ("a.mp3", { cutShort }), change).failed());
    REQUIRE (edit (folder.write ("a.flac", { audio }), change).failed());
    REQUIRE (edit (folder.write ("a.wav", { audio }), change).failed());
    REQUIRE (edit (folder.file ("not there.mp3"), change).failed());

    change.cover = juce::MemoryBlock ("not a picture", 13);
    REQUIRE (edit (folder.write ("b.mp3", { audio }), change).failed());
}

TEST_CASE ("editing a FLAC leaves its audio as it was", "[tags][writer]")
{
    Folder folder;
    const auto file = writeFlac (folder, "a.flac");
    const auto before = decodeFlac (file);

    // As Serato leaves one: something to be kept, and a name in small letters.
    {
        juce::FileInputStream in (file);
        auto metadata = FlacMetadata::read (in);
        REQUIRE (metadata.has_value());
        VorbisComments comments;
        comments.vendor = "somebody's encoder";
        comments.lines = { "title=Old", "SERATO_MARKERS_V2=abc=", "Artist=" + utf8 ("\xc3\x85ke") };
        metadata->setComments (comments);

        const auto audio = tailOf (fileBytes (file), (size_t) metadata->length);
        folder.write ("a.flac", { metadata->toBytes (10), audio });
    }

    REQUIRE (tagsOf (file).title == "Old");
    REQUIRE (tagsOf (file).artist == utf8 ("\xc3\x85ke"));

    TagEdit change;
    change.title = utf8 ("Sn\xc3\xb6 \xe6\x9d\xb1\xe4\xba\xac");
    change.key = "8A";
    change.comment = "peak time";
    change.cover = png();
    REQUIRE (edit (file, change).wasOk());

    const auto tags = tagsOf (file);
    REQUIRE (tags.title == *change.title);
    REQUIRE (tags.artist == utf8 ("\xc3\x85ke"));
    REQUIRE (tags.key == "8A");
    REQUIRE (tags.comment == "peak time");
    REQUIRE (CoverArt::find (file) == png());

    juce::FileInputStream in (file);
    const auto comments = FlacMetadata::read (in)->getComments();
    REQUIRE (comments.vendor == "somebody's encoder");
    REQUIRE (comments.lines.contains ("SERATO_MARKERS_V2=abc="));
    REQUIRE_FALSE (comments.lines.contains ("title=Old"));

    const auto after = decodeFlac (file);
    REQUIRE (after.getNumSamples() == before.getNumSamples());

    for (int channel = 0; channel < 2; ++channel)
        REQUIRE (std::memcmp (after.getReadPointer (channel), before.getReadPointer (channel),
                              sizeof (float) * (size_t) before.getNumSamples()) == 0);
}

TEST_CASE ("a cover is put in, found, replaced and taken out", "[tags][writer][cover]")
{
    Folder folder;
    const auto mp3 = folder.write ("a.mp3", { ordinaryTag (3).toBytes (0), noise (3000) });
    const auto flac = writeFlac (folder, "a.flac");

    for (const auto& file : { mp3, flac })
    {
        REQUIRE (CoverArt::find (file).isEmpty());

        TagEdit change;
        change.cover = png();
        REQUIRE (edit (file, change).wasOk());
        REQUIRE (edit (file, change).wasOk());   // and does not pile up
        REQUIRE (CoverArt::find (file) == png());

        const auto image = CoverArt::load (file, 4);
        REQUIRE (image.getWidth() == 4);
        REQUIRE (image.getHeight() == 2);

        change.cover = juce::MemoryBlock();
        REQUIRE (edit (file, change).wasOk());
        REQUIRE (CoverArt::find (file).isEmpty());
    }

    // With none of its own, the one in the folder.
    const auto picture = png();
    REQUIRE (folder.file ("cover.png").replaceWithData (picture.getData(), picture.getSize()));
    REQUIRE (CoverArt::find (mp3) == picture);
    REQUIRE_FALSE (CoverArt::decode (juce::MemoryBlock ("not a picture", 13), 100).isValid());
}

#if ! JUCE_WINDOWS
TEST_CASE ("a file keeps its permissions, and one that may not be changed is not", "[tags][writer]")
{
    Folder folder;
    const auto file = folder.write ("a.mp3", { noise (3000) });
    const auto path = file.getFullPathName();

    TagEdit change;
    change.title = "New";

    REQUIRE (::chmod (path.toRawUTF8(), 0640) == 0);
    REQUIRE (edit (file, change).wasOk());

    struct stat status;
    REQUIRE (::stat (path.toRawUTF8(), &status) == 0);
    REQUIRE ((status.st_mode & 07777) == 0640);

    if (::geteuid() != 0)
    {
        REQUIRE (::chmod (path.toRawUTF8(), 0440) == 0);
        change.title = "Newer";
        REQUIRE (edit (file, change).failed());
        REQUIRE (tagsOf (file).title == "New");
    }
}
#endif

TEST_CASE ("saving tags keeps a track's analysis and its grid", "[tags][writer][library]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    Folder folder, database;
    const auto file = folder.write ("a.mp3", { ordinaryTag (3).toBytes (0), noise (3000) });

    Library library;
    REQUIRE (library.open (database.file ("library.sqlite")).wasOk());
    REQUIRE (library.addFolder (folder.folder));

    TrackRecord record;
    record.file = file;
    record.title = "Old title";
    record.fileSize = file.getSize();
    record.fileModified = file.getLastModificationTime().toMilliseconds();
    record.analysed = true;
    record.bpm = 127.0;
    REQUIRE (library.upsertTrack (record) != 0);
    library.storeBeatGrid (file, 128.0, 0.25);

    auto edited = *library.findTrack (file);
    edited.title = "New";
    TagEdit change;
    change.title = "New";

    REQUIRE (TagWriter::save (library, edited, change, true).wasOk());
    REQUIRE (tagsOf (file).title == "New");
    REQUIRE (folder.numFiles() == 1);

    const auto check = [&]
    {
        const auto saved = library.findTrack (file);
        REQUIRE (saved.has_value());
        REQUIRE (saved->title == "New");
        REQUIRE (saved->analysed);
        REQUIRE_THAT (saved->bpm, WithinAbs (128.0, 1.0e-9));
        REQUIRE_THAT (saved->firstBeatSeconds, WithinAbs (0.25, 1.0e-9));
        REQUIRE_FALSE (saved->tagsEdited);
        REQUIRE (library.lookup (file)->analysed);
    };

    check();

    // Nor does a scan afterwards take it for another recording.
    juce::AudioFormatManager formats;
    LibraryScanner scanner (library);
    scanner.start();

    for (int i = 0; i < 100 && scanner.getProgress().running; ++i)
        juce::Thread::sleep (50);

    scanner.stop();
    check();

    // When the file cannot be replaced, the library does not say it was.
    edited.title = "Newer";
    REQUIRE (library.setTags (edited, [] { return juce::Result::fail ("no"); }).failed());
    check();

    // Nor is anything made of a track that is not there.
    edited.file = folder.file ("other.mp3");
    auto called = false;
    REQUIRE (library.setTags (edited, [&] { called = true; return juce::Result::ok(); }).failed());
    REQUIRE_FALSE (called);
}

TEST_CASE ("tags that cannot go in the file survive a scan", "[tags][writer][library]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    Folder folder, database;
    const auto file = folder.file ("a.wav");

    const auto writeWav = [&] (int samples)
    {
        juce::AudioBuffer<float> audio (1, samples);
        audio.clear();
        file.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        const auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (8000.0)
                                                                                          .withNumChannels (1)
                                                                                          .withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, samples));
    };

    const auto scan = [] (Library& library)
    {
        LibraryScanner scanner (library);
        scanner.start();

        for (int i = 0; i < 200 && (i < 4 || scanner.getProgress().running); ++i)
            juce::Thread::sleep (50);

        scanner.stop();
    };

    writeWav (8000);
    Library library;
    REQUIRE (library.open (database.file ("library.sqlite")).wasOk());
    REQUIRE (library.addFolder (folder.folder));
    scan (library);

    auto edited = library.findTrack (file);
    REQUIRE (edited.has_value());
    edited->title = "Typed in";

    TagEdit change;
    change.title = "Typed in";
    REQUIRE (TagWriter::save (library, *edited, change, true).wasOk());
    REQUIRE (library.findTrack (file)->tagsEdited);

    // Changed by something else, so that it is read again.
    writeWav (16000);
    scan (library);
    REQUIRE (library.findTrack (file)->title == "Typed in");
    REQUIRE_THAT (library.findTrack (file)->durationSeconds, WithinAbs (2.0, 0.01));
}
