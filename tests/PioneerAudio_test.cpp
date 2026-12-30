/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "library/PioneerAudio.h"

#include <cmath>
#include <cstring>
#include <memory>

using namespace opendj;
using namespace opendj::pioneer;
using Catch::Matchers::WithinAbs;

namespace
{
    struct TempFolder
    {
        juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getNonexistentChildFile ("opendj-pioneer-audio", {});
        TempFolder()  { folder.createDirectory(); }
        ~TempFolder() { folder.deleteRecursively(); }
    };

    /** A WAV of two tones, the first heard and the second above what the new
        rate can carry. */
    juce::File writeTones (const juce::File& file, double rate, int bits, double seconds,
                           double heard, double tooHigh)
    {
        juce::AudioBuffer<float> audio (2, (int) (rate * seconds));

        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const auto t = i / rate;
            const auto v = 0.4 * std::sin (2.0 * juce::MathConstants<double>::pi * heard * t)
                         + 0.4 * std::sin (2.0 * juce::MathConstants<double>::pi * tooHigh * t);
            audio.setSample (0, i, (float) v);
            audio.setSample (1, i, (float) v);
        }

        std::unique_ptr<juce::OutputStream> stream (new juce::FileOutputStream (file));
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (rate)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (bits));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        return file;
    }

    /** The level of one frequency in a signal, by correlation. */
    double levelAt (const juce::AudioBuffer<float>& audio, double rate, double frequency, int from, int to)
    {
        double re = 0, im = 0;

        for (int i = from; i < to; ++i)
        {
            const auto phase = 2.0 * juce::MathConstants<double>::pi * frequency * i / rate;
            re += audio.getSample (0, i) * std::cos (phase);
            im += audio.getSample (0, i) * std::sin (phase);
        }

        return 2.0 * std::sqrt (re * re + im * im) / (to - from);
    }

    /** An MPEG-1 layer III frame header at 128 kbps, 44.1 kHz, stereo: 417 bytes a frame. */
    void appendFrame (juce::MemoryOutputStream& out, const juce::MemoryBlock& body = {})
    {
        juce::MemoryBlock frame (417, true);
        auto* b = static_cast<juce::uint8*> (frame.getData());
        b[0] = 0xff; b[1] = 0xfb; b[2] = 0x90; b[3] = 0x00;

        if (body.getSize() > 0)
            std::memcpy (b + 36, body.getData(), juce::jmin ((size_t) 417 - 36, body.getSize()));

        out.write (frame.getData(), frame.getSize());
    }

    /** An "Info" header frame, as encoders write first, with an encoder's name
        and delay where LAME puts them. */
    juce::MemoryBlock infoTag (const char* encoder, int delay)
    {
        juce::MemoryBlock tag (8 + 112 + 36, true);
        auto* b = static_cast<juce::uint8*> (tag.getData());
        std::memcpy (b, "Info", 4);
        b[7] = 0x0f;                                    // frames, bytes, TOC and quality

        auto* ext = b + 8 + 112;
        std::memcpy (ext, encoder, 4);
        ext[21] = (juce::uint8) (delay >> 4);
        ext[22] = (juce::uint8) ((delay & 0x0f) << 4);
        return tag;
    }

    juce::File writeMp3 (const juce::File& file, const char* encoder, int delay, bool withId3 = true)
    {
        juce::MemoryOutputStream out;

        if (withId3)
        {
            // An ID3v2.4 tag of 300 bytes, its size in seven-bit bytes.
            const juce::uint8 id3[10] { 'I', 'D', '3', 4, 0, 0, 0, 0, 2, 44 };
            out.write (id3, 10);
            juce::MemoryBlock padding (300, true);
            out.write (padding.getData(), padding.getSize());
        }

        if (encoder != nullptr)
            appendFrame (out, infoTag (encoder, delay));

        for (int i = 0; i < 4; ++i)
            appendFrame (out);

        REQUIRE (file.replaceWithData (out.getData(), out.getDataSize()));
        return file;
    }

    AudioFacts facts (AudioFacts::Kind kind, double rate, int bits, bool plain = true, bool floatingPoint = false)
    {
        AudioFacts f;
        f.kind = kind;
        f.sampleRate = rate;
        f.bitsPerSample = bits;
        f.plainPcmHeader = plain;
        f.floatingPoint = floatingPoint;
        return f;
    }
}

TEST_CASE ("What every player plays is copied as it is", "[pioneer][audio]")
{
    using Kind = AudioFacts::Kind;

    CHECK_FALSE (planFor (juce::File ("/m/a.mp3"), facts (Kind::mp3, 44100, 16), Players::any).convert);
    CHECK_FALSE (planFor (juce::File ("/m/a.m4a"), facts (Kind::aac, 44100, 16), Players::any).convert);
    CHECK_FALSE (planFor (juce::File ("/m/a.wav"), facts (Kind::wav, 48000, 24), Players::any).convert);
    CHECK_FALSE (planFor (juce::File ("/m/a.aiff"), facts (Kind::aiff, 44100, 16), Players::any).convert);

    const auto mp3 = planFor (juce::File ("/m/a.mp3"), facts (Kind::mp3, 44100, 16), Players::any);
    CHECK (mp3.fileType == FileType::mp3);
    CHECK (mp3.extension == ".mp3");
}

TEST_CASE ("What the players chosen cannot play is converted", "[pioneer][audio]")
{
    using Kind = AudioFacts::Kind;

    // FLAC and ALAC: only for the newer players.
    const auto flac = planFor (juce::File ("/m/a.flac"), facts (Kind::flac, 44100, 16), Players::any);
    CHECK (flac.convert);
    CHECK (flac.fileType == FileType::wav);
    CHECK (flac.bitsPerSample == 16);
    CHECK_FALSE (planFor (juce::File ("/m/a.flac"), facts (Kind::flac, 96000, 24), Players::newer).convert);
    CHECK (planFor (juce::File ("/m/a.m4a"), facts (Kind::alac, 44100, 16), Players::any).convert);
    CHECK_FALSE (planFor (juce::File ("/m/a.m4a"), facts (Kind::alac, 44100, 16), Players::newer).convert);

    // Rates above what the players take come down to one they do, a whole
    // fraction of the original where there is one.
    const auto hiRes = planFor (juce::File ("/m/a.wav"), facts (Kind::wav, 96000, 24), Players::any);
    CHECK (hiRes.convert);
    CHECK (hiRes.sampleRate == 48000.0);
    CHECK (hiRes.bitsPerSample == 24);
    CHECK (planFor (juce::File ("/m/a.wav"), facts (Kind::wav, 88200, 24), Players::any).sampleRate == 44100.0);
    CHECK (planFor (juce::File ("/m/a.wav"), facts (Kind::wav, 176400, 24), Players::newer).sampleRate == 88200.0);
    CHECK (planFor (juce::File ("/m/a.flac"), facts (Kind::flac, 192000, 24), Players::newer).sampleRate == 96000.0);
    CHECK (planFor (juce::File ("/m/a.wav"), facts (Kind::wav, 64000, 16), Players::any).sampleRate == 48000.0);

    // Headers and samples older players refuse.
    CHECK (planFor (juce::File ("/m/a.wav"), facts (Kind::wav, 44100, 16, false), Players::newer).convert);
    CHECK (planFor (juce::File ("/m/a.aif"), facts (Kind::aiff, 44100, 16, false), Players::newer).convert);
    const auto floats = planFor (juce::File ("/m/a.wav"), facts (Kind::wav, 44100, 32, true, true), Players::newer);
    CHECK (floats.convert);
    CHECK (floats.bitsPerSample == 24);

    // Formats no player reads.
    const auto ogg = planFor (juce::File ("/m/a.ogg"), facts (Kind::other, 44100, 16), Players::newer);
    CHECK (ogg.convert);
    CHECK (ogg.extension == ".wav");
    CHECK (ogg.reason.contains ("OGG"));
}

TEST_CASE ("MP3 header frames say who encoded them", "[pioneer][audio]")
{
    TempFolder temp;

    const auto lame = readMp3Header (writeMp3 (temp.folder.getChildFile ("lame.mp3"), "LAME", 576));
    CHECK (lame.encoder == Mp3Header::Encoder::lame);
    CHECK (lame.encoderDelay == 576);
    CHECK (lame.samplesPerFrame == 1152);
    CHECK (lame.sampleRate == 44100);

    const auto ffmpeg = readMp3Header (writeMp3 (temp.folder.getChildFile ("ff.mp3"), "Lavf", 1105));
    CHECK (ffmpeg.encoder == Mp3Header::Encoder::ffmpeg);
    CHECK (ffmpeg.encoderDelay == 1105);

    CHECK (readMp3Header (writeMp3 (temp.folder.getChildFile ("other.mp3"), "XXXX", 0)).encoder == Mp3Header::Encoder::other);
    CHECK (readMp3Header (writeMp3 (temp.folder.getChildFile ("none.mp3"), nullptr, 0, false)).encoder == Mp3Header::Encoder::none);
}

TEST_CASE ("Players start an MP3 where Sustain measured it", "[pioneer][audio]")
{
    TempFolder temp;
    const auto lame = writeMp3 (temp.folder.getChildFile ("lame.mp3"), "LAME", 576);
    const auto ffmpeg = writeMp3 (temp.folder.getChildFile ("ff.mp3"), "Lavf", 1105);
    const auto other = writeMp3 (temp.folder.getChildFile ("other.mp3"), "XXXX", 0);
    const auto plain = writeMp3 (temp.folder.getChildFile ("none.mp3"), nullptr, 0);

    // Decoded gaplessly, as CoreAudio does.
    const juce::String coreAudio ("CoreAudio supported file");
    CHECK_THAT (playerDelaySeconds (lame, coreAudio), WithinAbs ((529 + 576 + 1152) / 44100.0, 1.0e-9));
    CHECK_THAT (playerDelaySeconds (ffmpeg, coreAudio), WithinAbs ((529 + 1105) / 44100.0, 1.0e-9));
    CHECK_THAT (playerDelaySeconds (other, coreAudio), WithinAbs (1152 / 44100.0, 1.0e-9));
    CHECK (playerDelaySeconds (plain, coreAudio) == 0.0);

    // Decoded by JUCE, which keeps the delays.
    const juce::String juceMp3 ("MP3 file");
    CHECK_THAT (playerDelaySeconds (lame, juceMp3), WithinAbs (1152 / 44100.0, 1.0e-9));
    CHECK (playerDelaySeconds (ffmpeg, juceMp3) == 0.0);
    CHECK_THAT (playerDelaySeconds (other, juceMp3), WithinAbs (1152 / 44100.0, 1.0e-9));

    CHECK (playerDelaySeconds (juce::File ("/m/track.flac"), coreAudio) == 0.0);
}

TEST_CASE ("WAV headers are told apart", "[pioneer][audio]")
{
    TempFolder temp;
    const auto file = writeTones (temp.folder.getChildFile ("plain.wav"), 44100, 16, 0.1, 1000, 2000);

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (file), true));
    REQUIRE (reader != nullptr);

    const auto f = factsOf (file, *reader);
    CHECK (f.kind == AudioFacts::Kind::wav);
    CHECK (f.plainPcmHeader);
    CHECK (f.bitsPerSample == 16);
    CHECK_FALSE (planFor (file, f, Players::any).convert);
}

TEST_CASE ("Conversion to a lower rate keeps what is heard and drops the rest", "[pioneer][audio]")
{
    TempFolder temp;

    // Two seconds at 96 kHz down to 48, by halves, and at 64 down to 48, by
    // interpolation: a 1 kHz tone stays, one at 30 kHz goes.
    for (const auto rate : { 96000.0, 64000.0 })
    {
        const auto source = writeTones (temp.folder.getChildFile ("hi.wav"), rate, 24, 2.0, 1000.0, 30000.0);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (source), true));
        REQUIRE (reader != nullptr);

        const auto plan = planFor (source, factsOf (source, *reader), Players::any);
        REQUIRE (plan.convert);
        REQUIRE (plan.sampleRate == 48000.0);

        const auto target = temp.folder.getChildFile ("out.wav");
        EnvelopeBuilder envelope (reader->sampleRate);
        std::atomic<bool> stop { false };
        juce::int64 frames = 0;
        REQUIRE (convertTo (target, *reader, plan, envelope, frames, stop));
        CHECK (std::abs (frames - 96000) < 16);
        CHECK (envelope.finish().size() == 300);

        std::unique_ptr<juce::AudioFormatReader> result (wav.createReaderFor (new juce::FileInputStream (target), true));
        REQUIRE (result != nullptr);
        CHECK (result->sampleRate == 48000.0);
        CHECK (result->bitsPerSample == 24);
        CHECK (result->lengthInSamples == frames);
        CHECK (factsOf (target, *result).plainPcmHeader);

        juce::AudioBuffer<float> audio (2, (int) result->lengthInSamples);
        REQUIRE (result->read (&audio, 0, audio.getNumSamples(), 0, true, true));

        // Away from the start, where the filter settles: the 1 kHz tone at its
        // level, and nothing folded back from 30 kHz, which would land at 18.
        CHECK_THAT (levelAt (audio, 48000.0, 1000.0, 4800, 90000), WithinAbs (0.4, 0.01));
        CHECK (levelAt (audio, 48000.0, 18000.0, 4800, 90000) < 1.0e-4);

        reader.reset();
        result.reset();
        source.deleteFile();
        target.deleteFile();
    }
}

TEST_CASE ("A conversion stops when asked and leaves nothing behind", "[pioneer][audio]")
{
    TempFolder temp;
    const auto source = writeTones (temp.folder.getChildFile ("hi.wav"), 96000.0, 24, 1.0, 1000.0, 30000.0);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (source), true));
    REQUIRE (reader != nullptr);

    const auto target = temp.folder.getChildFile ("out.wav");
    EnvelopeBuilder envelope (reader->sampleRate);
    std::atomic<bool> stop { true };
    juce::int64 frames = 0;
    CHECK_FALSE (convertTo (target, *reader, planFor (source, factsOf (source, *reader), Players::any), envelope, frames, stop));
    CHECK_FALSE (target.exists());
}
