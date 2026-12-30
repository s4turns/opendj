/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/PioneerAudio.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace opendj::pioneer
{

namespace
{
    constexpr int blockSize = 1 << 16;

    juce::uint32 big32 (const juce::uint8* b) noexcept
    {
        return ((juce::uint32) b[0] << 24) | ((juce::uint32) b[1] << 16) | ((juce::uint32) b[2] << 8) | b[3];
    }

    juce::uint32 little32 (const juce::uint8* b) noexcept
    {
        return ((juce::uint32) b[3] << 24) | ((juce::uint32) b[2] << 16) | ((juce::uint32) b[1] << 8) | b[0];
    }

    /** The format tag of a WAV file's fmt chunk: 1 for PCM, 3 for float,
        0xfffe for the extensible header some older players refuse. */
    int wavFormatTag (const juce::File& file)
    {
        juce::FileInputStream in (file);
        juce::uint8 header[12];

        if (! in.openedOk() || in.read (header, 12) != 12
            || std::memcmp (header, "RIFF", 4) != 0 || std::memcmp (header + 8, "WAVE", 4) != 0)
            return -1;

        while (! in.isExhausted())
        {
            juce::uint8 chunk[8];

            if (in.read (chunk, 8) != 8)
                return -1;

            const auto size = (juce::int64) little32 (chunk + 4);

            if (std::memcmp (chunk, "fmt ", 4) == 0)
            {
                juce::uint8 tag[2];
                return in.read (tag, 2) == 2 ? (tag[0] | (tag[1] << 8)) : -1;
            }

            if (! in.setPosition (in.getPosition() + size + (size & 1)))
                return -1;
        }

        return -1;
    }

    bool isAifc (const juce::File& file)
    {
        juce::FileInputStream in (file);
        juce::uint8 header[12];
        return in.openedOk() && in.read (header, 12) == 12 && std::memcmp (header + 8, "AIFC", 4) == 0;
    }

    /** The codec of the first sample description in an MP4 file, "mp4a" for
        AAC and "alac" for Apple Lossless: the boxes are walked from the top,
        skipping the audio itself wherever in the file it is. */
    juce::String mp4Codec (juce::InputStream& in, juce::int64 end, int depth = 0)
    {
        while (in.getPosition() + 8 <= end && depth < 8)
        {
            const auto start = in.getPosition();
            juce::uint8 header[8];

            if (in.read (header, 8) != 8)
                return {};

            auto size = (juce::int64) big32 (header);
            const juce::String type ((const char*) header + 4, 4);

            if (size == 1)
            {
                juce::uint8 large[8];

                if (in.read (large, 8) != 8)
                    return {};

                size = ((juce::int64) big32 (large) << 32) | big32 (large + 4);
            }
            else if (size == 0)
            {
                size = end - start;
            }

            if (size < 8 || start + size > end)
                return {};

            if (type == "moov" || type == "trak" || type == "mdia" || type == "minf" || type == "stbl")
            {
                if (auto codec = mp4Codec (in, start + size, depth + 1); codec.isNotEmpty())
                    return codec;
            }
            else if (type == "stsd")
            {
                // A version and flags, a count, then the first entry's size and type.
                juce::uint8 entry[16];

                if (in.read (entry, 16) == 16)
                    return juce::String ((const char*) entry + 12, 4);

                return {};
            }

            if (! in.setPosition (start + size))
                return {};
        }

        return {};
    }

    /** A rate the stick can carry, from one it cannot: a whole fraction of it
        if there is one, which is a clean decimation, otherwise the highest the
        players take. */
    double rateWithin (double rate, double highest)
    {
        if (rate <= highest)
            return rate;

        for (const auto usual : { 96000.0, 88200.0, 48000.0, 44100.0 })
        {
            if (usual > highest)
                continue;

            const auto ratio = rate / usual;

            if (std::abs (ratio - std::round (ratio)) < 1.0e-9)
                return usual;
        }

        return highest;
    }
}

AudioFacts factsOf (const juce::File& file, const juce::AudioFormatReader& reader)
{
    AudioFacts facts;
    facts.sampleRate = reader.sampleRate;
    facts.bitsPerSample = (int) reader.bitsPerSample;
    facts.floatingPoint = reader.usesFloatingPointData;
    facts.frames = reader.lengthInSamples;

    const auto extension = file.getFileExtension().toLowerCase();

    if (extension == ".mp3")
        facts.kind = AudioFacts::Kind::mp3;
    else if (extension == ".flac")
        facts.kind = AudioFacts::Kind::flac;
    else if (extension == ".wav")
    {
        facts.kind = AudioFacts::Kind::wav;
        facts.plainPcmHeader = wavFormatTag (file) == 1;
    }
    else if (extension == ".aif" || extension == ".aiff" || extension == ".aifc")
    {
        facts.kind = AudioFacts::Kind::aiff;
        facts.plainPcmHeader = ! isAifc (file);
    }
    else if (extension == ".m4a" || extension == ".mp4" || extension == ".aac")
    {
        juce::FileInputStream in (file);
        const auto codec = in.openedOk() ? mp4Codec (in, in.getTotalLength()) : juce::String();
        facts.kind = codec == "alac" ? AudioFacts::Kind::alac
                   : codec == "mp4a" || extension == ".aac" ? AudioFacts::Kind::aac
                   : AudioFacts::Kind::other;
    }

    return facts;
}

AudioPlan planFor (const juce::File& file, const AudioFacts& facts, Players players)
{
    juce::ignoreUnused (file);

    const auto highest = players == Players::newer ? 96000.0 : 48000.0;
    const auto rateFits = facts.sampleRate > 0.0 && facts.sampleRate <= highest;
    const auto depthFits = ! facts.floatingPoint && (facts.bitsPerSample == 16 || facts.bitsPerSample == 24);

    AudioPlan plan;
    plan.sampleRate = facts.sampleRate;
    plan.bitsPerSample = facts.bitsPerSample;

    const auto copyAs = [&] (FileType type, const juce::String& extension)
    {
        plan.convert = false;
        plan.fileType = type;
        plan.extension = extension;
        return plan;
    };

    using Kind = AudioFacts::Kind;

    switch (facts.kind)
    {
        case Kind::mp3:
            return copyAs (FileType::mp3, ".mp3");

        case Kind::aac:
            if (facts.sampleRate <= 48000.0)
                return copyAs (FileType::m4a, file.getFileExtension().toLowerCase());

            plan.reason = "AAC above 48 kHz";
            break;

        case Kind::alac:
            if (players == Players::newer && rateFits && facts.bitsPerSample <= 24)
                return copyAs (FileType::m4a, file.getFileExtension().toLowerCase());

            plan.reason = players == Players::newer ? "ALAC above 96 kHz" : "ALAC";
            break;

        case Kind::flac:
            if (players == Players::newer && rateFits && depthFits)
                return copyAs (FileType::flac, ".flac");

            plan.reason = players == Players::newer ? "FLAC above 96 kHz or 24 bits" : "FLAC";
            break;

        case Kind::wav:
        case Kind::aiff:
        {
            const auto isWav = facts.kind == Kind::wav;

            if (rateFits && depthFits && facts.plainPcmHeader)
                return copyAs (isWav ? FileType::wav : FileType::aiff, file.getFileExtension().toLowerCase());

            plan.reason = ! facts.plainPcmHeader ? (isWav ? "WAV with an extensible header" : "compressed AIFF")
                        : facts.floatingPoint ? "floating-point samples"
                        : ! depthFits ? juce::String (facts.bitsPerSample) + "-bit samples"
                        : juce::String (facts.sampleRate / 1000.0, 1) + " kHz";
            break;
        }

        case Kind::other:
        default:
            plan.reason = file.getFileExtension().toUpperCase().trimCharactersAtStart (".") + ", which players do not read";
            break;
    }

    plan.convert = true;
    plan.fileType = FileType::wav;
    plan.extension = ".wav";
    plan.sampleRate = rateWithin (facts.sampleRate, highest);
    plan.bitsPerSample = facts.floatingPoint || facts.bitsPerSample > 16 ? 24 : 16;

    // Lossy sources hold nothing that 16 bits would lose.
    if (facts.kind == Kind::other || facts.kind == Kind::aac)
        plan.bitsPerSample = 16;

    return plan;
}

//==============================================================================
Mp3Header readMp3Header (const juce::File& file)
{
    Mp3Header result;
    juce::FileInputStream in (file);

    if (! in.openedOk())
        return result;

    // Past any ID3v2 tags; some files carry more than one.
    juce::int64 audioStart = 0;

    for (;;)
    {
        juce::uint8 id3[10];

        if (! in.setPosition (audioStart) || in.read (id3, 10) != 10 || std::memcmp (id3, "ID3", 3) != 0)
            break;

        const auto size = ((juce::int64) (id3[6] & 0x7f) << 21) | ((id3[7] & 0x7f) << 14) | ((id3[8] & 0x7f) << 7) | (id3[9] & 0x7f);
        audioStart += 10 + size + ((id3[5] & 0x10) != 0 ? 10 : 0);
    }

    constexpr int searchBytes = 64 * 1024;
    constexpr int headerFrameBytes = 4 * 1024;

    juce::MemoryBlock head;

    if (! in.setPosition (audioStart))
        return result;

    in.readIntoMemoryBlock (head, searchBytes + headerFrameBytes);
    const auto* bytes = static_cast<const juce::uint8*> (head.getData());
    const auto length = (int) head.getSize();

    struct Frame { bool mpeg1 = true; bool mono = false; int sampleRate = 0; int length = 0; };

    const auto parse = [&] (int at, Frame& frame)
    {
        if (at + 4 > length)
            return false;

        const auto* b = bytes + at;

        if (b[0] != 0xff || (b[1] & 0xe0) != 0xe0)
            return false;

        const auto version = (b[1] >> 3) & 3;
        const auto layer = (b[1] >> 1) & 3;
        const auto bitrateIndex = b[2] >> 4;
        const auto rateIndex = (b[2] >> 2) & 3;

        if (layer != 1 || version == 1 || bitrateIndex == 0 || bitrateIndex == 15 || rateIndex == 3)
            return false;

        static constexpr int mpeg1Kbps[15] { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 };
        static constexpr int mpeg2Kbps[15] { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 };
        static constexpr int baseRates[3] { 44100, 48000, 32000 };

        frame.mpeg1 = version == 3;
        frame.mono = (b[3] >> 6) == 3;
        frame.sampleRate = baseRates[rateIndex] / (version == 3 ? 1 : version == 2 ? 2 : 4);
        const auto kbps = frame.mpeg1 ? mpeg1Kbps[bitrateIndex] : mpeg2Kbps[bitrateIndex];
        frame.length = (frame.mpeg1 ? 144 : 72) * kbps * 1000 / frame.sampleRate + ((b[2] >> 1) & 1);
        return frame.length > 4;
    };

    // The first frame is a header followed by another, so a stray sync pattern
    // in what is left of a tag is not taken for audio.
    for (int at = 0; at < juce::jmin (length, searchBytes); ++at)
    {
        Frame frame, next;

        if (! parse (at, frame) || ! parse (at + frame.length, next) || next.sampleRate != frame.sampleRate)
            continue;

        result.sampleRate = frame.sampleRate;
        result.samplesPerFrame = frame.mpeg1 ? 1152 : 576;

        const auto sideInfoEnd = 4 + (frame.mpeg1 ? (frame.mono ? 17 : 32) : (frame.mono ? 9 : 17));
        const auto tagAt = at + sideInfoEnd;

        if (tagAt + 8 > length
            || (std::memcmp (bytes + tagAt, "Xing", 4) != 0 && std::memcmp (bytes + tagAt, "Info", 4) != 0))
            return result;          // the first frame is audio

        // The optional fields the flags say are there, then the encoder's own
        // extension, which names it and gives its delay in twelve bits.
        const auto flags = big32 (bytes + tagAt + 4);
        auto extension = tagAt + 8;

        if (flags & 1) extension += 4;
        if (flags & 2) extension += 4;
        if (flags & 4) extension += 100;
        if (flags & 8) extension += 4;

        result.encoder = Mp3Header::Encoder::other;

        if (extension + 24 <= length)
        {
            const auto* ext = bytes + extension;
            const auto delay = (ext[21] << 4) | (ext[22] >> 4);

            if (std::memcmp (ext, "LAME", 4) == 0)
            {
                result.encoder = Mp3Header::Encoder::lame;
                result.encoderDelay = delay;
            }
            else if (std::memcmp (ext, "Lavf", 4) == 0 || std::memcmp (ext, "Lavc", 4) == 0)
            {
                result.encoder = Mp3Header::Encoder::ffmpeg;
                result.encoderDelay = delay;
            }
        }

        return result;
    }

    return result;
}

double playerDelaySeconds (const juce::File& file, const juce::String& decoderName)
{
    if (! file.hasFileExtension ("mp3"))
        return 0.0;

    const auto header = readMp3Header (file);
    constexpr int decoderDelay = 529;   // every MP3 decoder's filterbank latency

    using Encoder = Mp3Header::Encoder;

    // Where the player is, from the gapless timeline.
    const auto player = header.encoder == Encoder::lame ? decoderDelay + header.encoderDelay + header.samplesPerFrame
                      : header.encoder == Encoder::ffmpeg ? decoderDelay + header.encoderDelay
                      : header.encoder == Encoder::other ? header.samplesPerFrame
                      : 0;

    // Where OpenDJ's decoder is. CoreAudio drops both delays, as measured; JUCE's
    // own decoder keeps them, and like CoreAudio it skips the header frame.
    const auto gapless = decoderName.containsIgnoreCase ("CoreAudio");
    const auto ours = gapless ? 0
                    : header.encoder == Encoder::lame || header.encoder == Encoder::ffmpeg ? decoderDelay + header.encoderDelay
                    : 0;

    return juce::jmax (0, player - ours) / (double) juce::jmax (1, header.sampleRate);
}

//==============================================================================
namespace
{
    /** Takes a stream down to a lower rate: a steep elliptic low-pass below the
        new Nyquist frequency, then every nth sample when the rates divide, or
        an interpolator when they do not. A block at a time, keeping its state. */
    class Downsampler
    {
    public:
        Downsampler (double from, double to, int channels)
            : ratio (from / to)
        {
            // Flat to 20 kHz at 44.1, and 100 dB down by the new Nyquist
            // frequency. JUCE centres the transition on the frequency given.
            const auto passband = 0.4535 * to;
            const auto stopband = 0.5 * to;
            const auto coefficients = juce::dsp::FilterDesign<float>::designIIRLowpassHighOrderEllipticMethod (
                (float) (0.5 * (passband + stopband)), from, (float) ((stopband - passband) / from), -0.05f, -100.0f);

            filters.resize ((size_t) channels);

            for (auto& chain : filters)
                for (auto* c : coefficients)
                    chain.push_back (juce::dsp::IIR::Filter<float> (c));

            whole = std::abs (ratio - std::round (ratio)) < 1.0e-9 ? (int) std::round (ratio) : 0;
            interpolators.resize ((size_t) channels);
            pending.resize ((size_t) channels);
        }

        /** Takes in samples and appends what comes out to `out`, from `outAt`. */
        int process (juce::AudioBuffer<float>& in, int numIn, juce::AudioBuffer<float>& out)
        {
            const auto channels = (int) filters.size();

            for (int ch = 0; ch < channels; ++ch)
            {
                auto* samples = in.getWritePointer (ch);

                for (auto& filter : filters[(size_t) ch])
                    for (int i = 0; i < numIn; ++i)
                        samples[i] = filter.processSample (samples[i]);
            }

            if (whole > 0)
            {
                const auto made = (numIn - phase + whole - 1) / whole;
                out.setSize (channels, juce::jmax (1, made), false, false, true);

                for (int ch = 0; ch < channels; ++ch)
                {
                    const auto* source = in.getReadPointer (ch);
                    auto* target = out.getWritePointer (ch);

                    for (int i = phase, o = 0; i < numIn; i += whole, ++o)
                        target[o] = source[i];
                }

                phase = (phase + made * whole) - numIn;
                return juce::jmax (0, made);
            }

            // An interpolator works from what is left over from the last block
            // and this one, and keeps what it did not reach.
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto* source = in.getReadPointer (ch);
                pending[(size_t) ch].insert (pending[(size_t) ch].end(), source, source + numIn);
            }

            const auto available = (int) pending[0].size();
            const auto made = juce::jmax (0, (int) std::floor ((available - 8) / ratio));
            out.setSize (channels, juce::jmax (1, made), false, false, true);
            int used = 0;

            for (int ch = 0; ch < channels; ++ch)
            {
                used = interpolators[(size_t) ch].process (ratio, pending[(size_t) ch].data(), out.getWritePointer (ch), made);
                pending[(size_t) ch].erase (pending[(size_t) ch].begin(), pending[(size_t) ch].begin() + used);
            }

            return made;
        }

    private:
        double ratio;
        int whole = 0, phase = 0;
        std::vector<std::vector<juce::dsp::IIR::Filter<float>>> filters;
        std::vector<juce::LagrangeInterpolator> interpolators;
        std::vector<std::vector<float>> pending;
    };
}

bool envelopeOf (juce::AudioFormatReader& reader, EnvelopeBuilder& envelope, const std::atomic<bool>& stop)
{
    juce::AudioBuffer<float> block ((int) juce::jmax (1u, reader.numChannels), blockSize);

    for (juce::int64 start = 0; start < reader.lengthInSamples; start += blockSize)
    {
        if (stop.load (std::memory_order_relaxed))
            return false;

        const auto count = (int) juce::jmin ((juce::int64) blockSize, reader.lengthInSamples - start);

        if (! reader.read (&block, 0, count, start, true, true))
            return false;

        envelope.add (block, count);
    }

    return true;
}

bool convertTo (const juce::File& target, juce::AudioFormatReader& reader, const AudioPlan& plan,
                EnvelopeBuilder& envelope, juce::int64& framesWritten, const std::atomic<bool>& stop)
{
    framesWritten = 0;
    const auto channels = juce::jlimit (1, 2, (int) reader.numChannels);

    std::unique_ptr<juce::AudioFormatWriter> writer;

    {
        target.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (new juce::FileOutputStream (target));

        if (! static_cast<juce::FileOutputStream*> (stream.get())->openedOk())
            return false;

        const auto options = juce::AudioFormatWriterOptions{}
                                 .withSampleRate (plan.sampleRate)
                                 .withNumChannels (channels)
                                 .withBitsPerSample (plan.bitsPerSample);

        juce::WavAudioFormat wav;
        writer = wav.createWriterFor (stream, options);

        if (writer == nullptr)
            return false;
    }

    std::unique_ptr<Downsampler> downsampler;

    if (std::abs (plan.sampleRate - reader.sampleRate) > 0.5)
        downsampler = std::make_unique<Downsampler> (reader.sampleRate, plan.sampleRate, channels);

    juce::AudioBuffer<float> block (juce::jmax (channels, (int) reader.numChannels), blockSize);
    juce::AudioBuffer<float> resampled;

    const auto fail = [&]
    {
        writer.reset();
        target.deleteFile();
        return false;
    };

    for (juce::int64 start = 0; start < reader.lengthInSamples; start += blockSize)
    {
        if (stop.load (std::memory_order_relaxed))
            return fail();

        const auto count = (int) juce::jmin ((juce::int64) blockSize, reader.lengthInSamples - start);

        if (! reader.read (&block, 0, count, start, true, true))
            return fail();

        envelope.add (block, count);

        juce::AudioBuffer<float> stereo (block.getArrayOfWritePointers(), channels, count);

        if (downsampler != nullptr)
        {
            const auto made = downsampler->process (stereo, count, resampled);

            if (made > 0 && ! writer->writeFromAudioSampleBuffer (resampled, 0, made))
                return fail();

            framesWritten += made;
        }
        else
        {
            if (! writer->writeFromAudioSampleBuffer (stereo, 0, count))
                return fail();

            framesWritten += count;
        }
    }

    writer.reset();     // the header is finished when the writer goes
    return true;
}

} // namespace opendj::pioneer
