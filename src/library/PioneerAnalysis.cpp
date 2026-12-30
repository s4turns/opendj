/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "library/PioneerAnalysis.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace opendj::pioneer
{

// The ANLZ format follows Deep Symmetry's analysis (djl-analysis.deepsymmetry.org)
// and the files rekordbox writes, as published with rekordcrate's and pyrekordbox's
// tests and in cdj-media's notes. Every integer is big-endian, unlike export.pdb.

juce::String analysisFolderFor (const juce::String& devicePath)
{
    // A rolling hash over the path's UTF-16 code units, reduced modulo
    // 200003, and seven of its bits for the first folder. Published from
    // interoperability research in December 2025 and confirmed on an XDJ-XZ
    // and a CDJ-2000NXS, which chose these folders for themselves.
    juce::uint32 hash = 0;

    for (auto p = devicePath.toUTF16(); ! p.isEmpty(); ++p)
    {
        // Through the raw code units, so characters outside the basic plane
        // hash as the two surrogates rekordbox sees.
        const auto unit = (juce::uint32) (juce::uint16) *p.getAddress();
        hash = hash * 0x5bc9u + unit;
        hash = hash * 0x93b5u + unit;
    }

    hash %= 200003u;

    const auto first = (hash & 0x01)
                     | ((hash >> 1) & 0x02)
                     | ((hash >> 4) & 0x04)
                     | ((hash >> 4) & 0x08)
                     | ((hash >> 5) & 0x10)
                     | ((hash >> 8) & 0x20)
                     | ((hash >> 10) & 0x40);

    return "P" + juce::String::toHexString ((int) first).toUpperCase().paddedLeft ('0', 3)
         + "/" + juce::String::toHexString ((juce::int64) hash).toUpperCase().paddedLeft ('0', 8);
}

//==============================================================================
int Envelope::entriesFor (juce::int64 frames, double sampleRate)
{
    if (frames <= 0 || sampleRate <= 0.0)
        return 0;

    // ceil (frames * 150 / rate), which is exactly the length of rekordbox's
    // detail waveforms.
    return (int) std::ceil ((double) frames * entriesPerSecond / sampleRate - 1.0e-9);
}

void Envelope::delayBy (int entries)
{
    if (entries <= 0)
        return;

    for (auto* values : { &peak, &low, &mid, &high })
        values->insert (values->begin(), (size_t) entries, 0.0f);
}

void Envelope::resize (int entries)
{
    for (auto* values : { &peak, &low, &mid, &high })
        values->resize ((size_t) juce::jmax (0, entries), 0.0f);
}

//==============================================================================
EnvelopeBuilder::EnvelopeBuilder (double rate)
    : sampleRate (rate)
{
    // Measured, not summed back, so no allpass to keep the bands in phase.
    const juce::dsp::ProcessSpec spec { sampleRate, 8192, 1 };
    lowSplit.prepare (spec);
    highSplit.prepare (spec);
    lowSplit.setCutoffFrequency (200.0f);
    highSplit.setCutoffFrequency (2500.0f);
    entryEnds = 0;
    closeEntry();       // works out where the first entry ends
    envelope = {};
}

void EnvelopeBuilder::closeEntry()
{
    if (samplesSeen > 0 || ! envelope.peak.empty())
    {
        envelope.peak.push_back (juce::jmin (1.0f, peak));
        envelope.low.push_back (juce::jmin (1.0f, low));
        envelope.mid.push_back (juce::jmin (1.0f, mid));
        envelope.high.push_back (juce::jmin (1.0f, high));
    }

    peak = low = mid = high = 0.0f;

    // Entry n covers the samples whose time falls in [n / 150, (n + 1) / 150).
    const auto next = (juce::int64) envelope.peak.size() + 1;
    entryEnds = (juce::int64) std::ceil ((double) next * sampleRate / Envelope::entriesPerSecond - 1.0e-9);
}

void EnvelopeBuilder::add (const juce::AudioBuffer<float>& block, int numSamples)
{
    if (numSamples <= 0)
        return;

    for (auto* buffer : { &mono, &lows, &rest, &mids, &highs })
        if (buffer->getNumSamples() < numSamples)
            buffer->setSize (1, numSamples, false, false, true);

    // rekordbox draws the mono sum, not the louder channel.
    const auto channels = juce::jmax (1, block.getNumChannels());
    auto* sum = mono.getWritePointer (0);
    juce::FloatVectorOperations::clear (sum, numSamples);

    for (int ch = 0; ch < block.getNumChannels(); ++ch)
        juce::FloatVectorOperations::addWithMultiply (sum, block.getReadPointer (ch), 1.0f / (float) channels, numSamples);

    auto* l = lows.getWritePointer (0);
    auto* r = rest.getWritePointer (0);
    auto* m = mids.getWritePointer (0);
    auto* h = highs.getWritePointer (0);

    for (int i = 0; i < numSamples; ++i)
    {
        lowSplit.processSample (0, sum[i], l[i], r[i]);
        highSplit.processSample (0, r[i], m[i], h[i]);
    }

    for (int i = 0; i < numSamples; ++i)
    {
        if (samplesSeen >= entryEnds)
            closeEntry();

        peak = juce::jmax (peak, std::abs (sum[i]));
        low = juce::jmax (low, std::abs (l[i]));
        mid = juce::jmax (mid, std::abs (m[i]));
        high = juce::jmax (high, std::abs (h[i]));
        ++samplesSeen;
    }
}

Envelope EnvelopeBuilder::finish()
{
    if (samplesSeen > 0)
        closeEntry();

    auto result = std::move (envelope);
    result.resize (Envelope::entriesFor (samplesSeen, sampleRate));
    return result;
}

//==============================================================================
std::vector<Beat> constantGrid (double bpm, double firstDownbeatSeconds, double lengthSeconds)
{
    std::vector<Beat> beats;

    if (bpm <= 0.0 || ! std::isfinite (bpm) || ! std::isfinite (firstDownbeatSeconds) || lengthSeconds <= 0.0)
        return beats;

    const auto period = 60.0 / bpm;
    const auto tempo = juce::roundToInt (bpm * 100.0);

    // The first beat at or after the start, counted from the downbeat; it may
    // lie before it, which makes it the end of a bar.
    auto k = (juce::int64) std::ceil (-firstDownbeatSeconds / period - 1.0e-9);

    for (;; ++k)
    {
        const auto t = firstDownbeatSeconds + (double) k * period;

        if (t >= lengthSeconds)
            break;

        if (t < 0.0)
            continue;

        Beat beat;
        beat.beatInBar = (int) (((k % 4) + 4) % 4) + 1;
        beat.tempoHundredths = tempo;
        beat.milliseconds = (juce::uint32) juce::roundToInt (t * 1000.0);
        beats.push_back (beat);
    }

    return beats;
}

//==============================================================================
namespace
{
    /** rekordbox's hot cue palette, by colour code, as Deep Symmetry's beat-link
        and rekordcrate list it. Code 0 is no colour, green on older players. */
    constexpr std::array<juce::uint32, 63> hotCuePalette
    {
        0x000000, 0x305aff, 0x5073ff, 0x508cff, 0x50a0ff, 0x50b4ff, 0x50b0f2, 0x50aee8,
        0x45acdb, 0x00e0ff, 0x19daf0, 0x32d2e6, 0x21b4b9, 0x20aaa0, 0x1fa392, 0x19a08c,
        0x14a584, 0x14aa7d, 0x10b176, 0x30d26e, 0x37de5a, 0x3ceb50, 0x28e214, 0x7dc13d,
        0x8cc832, 0x9bd723, 0xa5e116, 0xa5dc0a, 0xaad208, 0xb4c805, 0xb4be04, 0xbab404,
        0xc3af04, 0xe1aa00, 0xffa000, 0xff9600, 0xff8c00, 0xff7500, 0xe0641b, 0xe0461e,
        0xe0301e, 0xe02823, 0xe62828, 0xff376f, 0xff2d6f, 0xff127b, 0xf51e8c, 0xeb2da0,
        0xe637b4, 0xde44cf, 0xde448d, 0xe630b4, 0xe619dc, 0xe600ff, 0xdc00ff, 0xcc00ff,
        0xb432ff, 0xb93cff, 0xc542ff, 0xaa5aff, 0xaa72ff, 0x8272ff, 0x6473ff
    };
}

Cue withNearestColour (Cue cue, juce::uint8 red, juce::uint8 green, juce::uint8 blue)
{
    auto best = 1;
    auto bestDistance = std::numeric_limits<int>::max();

    for (int code = 1; code < (int) hotCuePalette.size(); ++code)
    {
        const auto c = hotCuePalette[(size_t) code];
        const auto dr = (int) ((c >> 16) & 0xff) - red;
        const auto dg = (int) ((c >> 8) & 0xff) - green;
        const auto db = (int) (c & 0xff) - blue;
        const auto distance = dr * dr + dg * dg + db * db;

        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = code;
        }
    }

    const auto chosen = hotCuePalette[(size_t) best];
    cue.colourCode = best;
    cue.red = (juce::uint8) ((chosen >> 16) & 0xff);
    cue.green = (juce::uint8) ((chosen >> 8) & 0xff);
    cue.blue = (juce::uint8) (chosen & 0xff);
    return cue;
}

//==============================================================================
namespace waveforms
{
    namespace
    {
        /** The entries a column of a preview covers: [j n / columns, (j + 1) n / columns). */
        template <typename Function>
        void forEachColumn (int numEntries, int columns, Function&& column)
        {
            for (int j = 0; j < columns; ++j)
            {
                const auto from = (int) ((juce::int64) j * numEntries / columns);
                const auto to = (int) ((juce::int64) (j + 1) * numEntries / columns);
                column (j, from, to);
            }
        }

        float rms (const std::vector<float>& values, int from, int to)
        {
            if (to <= from)
                return 0.0f;

            double sum = 0.0;

            for (int i = from; i < to; ++i)
                sum += (double) values[(size_t) i] * values[(size_t) i];

            return (float) std::sqrt (sum / (to - from));
        }

        float maximum (const std::vector<float>& values, int from, int to)
        {
            auto m = 0.0f;

            for (int i = from; i < to; ++i)
                m = juce::jmax (m, values[(size_t) i]);

            return m;
        }

        double decibels (float value)
        {
            return 20.0 * std::log10 ((double) value);
        }

        int scaled (float value, int top)
        {
            return juce::jlimit (0, top, juce::roundToInt (value * (float) top));
        }

        /** How tall an entry stands in the blue and colour detail waveforms.
            Calibrated by cdj-media against rekordbox's own waveforms of the
            same audio, 92 tracks: within one step of rekordbox's in 97% of
            entries. */
        int detailHeight (float peak)
        {
            return juce::jlimit (0, 31, juce::roundToInt (33.0 * std::pow ((double) peak, 2.1)));
        }

        /** Previews with fewer entries than columns repeat the column before. */
        template <typename Encode>
        std::vector<juce::uint8> preview (const Envelope& e, int columns, int bytesPerColumn, Encode&& encode)
        {
            std::vector<juce::uint8> out ((size_t) (columns * bytesPerColumn), 0);
            auto havePrevious = false;

            forEachColumn (e.size(), columns, [&] (int j, int from, int to)
            {
                auto* column = out.data() + (size_t) (j * bytesPerColumn);

                if (to <= from)
                {
                    if (havePrevious)
                        std::copy (column - bytesPerColumn, column, column);

                    return;
                }

                encode (column, from, to);
                havePrevious = true;
            });

            return out;
        }
    }

    std::vector<juce::uint8> blueDetail (const Envelope& e)
    {
        std::vector<juce::uint8> out ((size_t) e.size());

        for (int i = 0; i < e.size(); ++i)
        {
            const auto lo = e.low[(size_t) i], mi = e.mid[(size_t) i], hi = e.high[(size_t) i];
            const auto bands = lo + mi + hi;

            // Whiter where the treble is: the share of the mids and highs.
            // Silence is 0xe0, as rekordbox writes it.
            const auto whiteness = bands <= 0.0f
                                     ? 7
                                     : juce::jlimit (0, 7, juce::roundToInt (10.0 * (mi + hi) / bands - 2.25));

            out[(size_t) i] = (juce::uint8) ((whiteness << 5) | detailHeight (e.peak[(size_t) i]));
        }

        return out;
    }

    std::vector<juce::uint8> bluePreview (const Envelope& e)
    {
        // The overviews follow the low band's loudness over the column, not
        // the peaks: again cdj-media's fit to rekordbox's.
        return preview (e, 400, 1, [&] (juce::uint8* column, int from, int to)
        {
            const auto lowRms = rms (e.low, from, to);
            const auto height = lowRms <= 0.0f ? 2 : juce::jlimit (2, 31, juce::roundToInt (1.25 * decibels (lowRms) + 29.5));

            int whiteness;

            if (height < 5)
                whiteness = 5;
            else if (height < 11)
                whiteness = 4;
            else
            {
                double lo = 0, mi = 0, hi = 0;

                for (int i = from; i < to; ++i)
                {
                    lo += e.low[(size_t) i];
                    mi += e.mid[(size_t) i];
                    hi += e.high[(size_t) i];
                }

                const auto share = lo + mi + hi > 0.0 ? hi / (lo + mi + hi) : 0.0;
                whiteness = share < 0.08 ? 0 : share < 0.17 ? 2 : 3;
            }

            column[0] = (juce::uint8) ((whiteness << 5) | height);
        });
    }

    std::vector<juce::uint8> tinyPreview (const Envelope& e)
    {
        return preview (e, 100, 1, [&] (juce::uint8* column, int from, int to)
        {
            const auto lowRms = rms (e.low, from, to);
            column[0] = (juce::uint8) (lowRms <= 0.0f ? 1 : juce::jlimit (1, 15, juce::roundToInt (0.5 * decibels (lowRms) + 17.5)));
        });
    }

    std::vector<juce::uint8> colourDetail (const Envelope& e)
    {
        // Two bytes an entry: three bits each of red, green and blue, then
        // five of height. The colour is the balance of the bands, the lows
        // red, the mids green and the highs blue, scaled so the strongest is
        // full; the height is the blue waveform's.
        std::vector<juce::uint8> out ((size_t) e.size() * 2);

        for (int i = 0; i < e.size(); ++i)
        {
            const auto lo = e.low[(size_t) i], mi = e.mid[(size_t) i], hi = e.high[(size_t) i];
            const auto strongest = juce::jmax (lo, mi, hi);
            int r = 0, g = 0, b = 0;

            if (strongest > 0.0f)
            {
                r = scaled (lo / strongest, 7);
                g = scaled (mi / strongest, 7);
                b = scaled (hi / strongest, 7);
            }

            const auto word = (r << 13) | (g << 10) | (b << 7) | (detailHeight (e.peak[(size_t) i]) << 2);
            out[(size_t) i * 2] = (juce::uint8) (word >> 8);
            out[(size_t) i * 2 + 1] = (juce::uint8) (word & 0xff);
        }

        return out;
    }

    std::vector<juce::uint8> colourPreview (const Envelope& e)
    {
        // Six bytes a column. What players draw is the last three, the lows,
        // mids and highs, coloured by their balance and as tall as the
        // tallest; the first three are taken as the column's loudness and
        // peak, in the ranges rekordbox's own files show.
        return preview (e, 1200, 6, [&] (juce::uint8* column, int from, int to)
        {
            const auto loud = rms (e.peak, from, to);
            column[0] = (juce::uint8) scaled (loud, 127);
            column[1] = (juce::uint8) scaled (maximum (e.peak, from, to), 255);
            column[2] = (juce::uint8) scaled (loud, 127);
            column[3] = (juce::uint8) scaled (rms (e.low, from, to), 127);
            column[4] = (juce::uint8) scaled (rms (e.mid, from, to), 127);
            column[5] = (juce::uint8) scaled (rms (e.high, from, to), 127);
        });
    }

    std::vector<juce::uint8> threeBandDetail (const Envelope& e)
    {
        // Three bytes an entry: mids, highs, lows, in that order.
        std::vector<juce::uint8> out ((size_t) e.size() * 3);

        for (int i = 0; i < e.size(); ++i)
        {
            out[(size_t) i * 3] = (juce::uint8) scaled (e.mid[(size_t) i], 127);
            out[(size_t) i * 3 + 1] = (juce::uint8) scaled (e.high[(size_t) i], 127);
            out[(size_t) i * 3 + 2] = (juce::uint8) scaled (e.low[(size_t) i], 127);
        }

        return out;
    }

    std::vector<juce::uint8> threeBandPreview (const Envelope& e)
    {
        return preview (e, 1200, 3, [&] (juce::uint8* column, int from, int to)
        {
            column[0] = (juce::uint8) scaled (rms (e.mid, from, to), 48);
            column[1] = (juce::uint8) scaled (rms (e.high, from, to), 48);
            column[2] = (juce::uint8) scaled (rms (e.low, from, to), 48);
        });
    }
}

//==============================================================================
namespace
{
    /** Big-endian writes, for a tag at a time. */
    struct Tag
    {
        std::vector<juce::uint8> bytes;

        void u8 (int v)             { bytes.push_back ((juce::uint8) v); }
        void u16 (int v)            { u8 ((v >> 8) & 0xff); u8 (v & 0xff); }
        void u32 (juce::uint32 v)   { u16 ((int) (v >> 16)); u16 ((int) (v & 0xffff)); }
        void append (const std::vector<juce::uint8>& more) { bytes.insert (bytes.end(), more.begin(), more.end()); }
        void zeros (size_t n)       { bytes.insert (bytes.end(), n, 0); }

        /** A tag's own header: its name, the header's length and the whole length. */
        static Tag start (const char* name, int headerLength)
        {
            Tag tag;
            for (int i = 0; i < 4; ++i)
                tag.u8 (name[i]);
            tag.u32 ((juce::uint32) headerLength);
            tag.u32 (0);                // the tag's length, filled in when done
            return tag;
        }

        std::vector<juce::uint8> finish()
        {
            const auto length = (juce::uint32) bytes.size();
            for (int i = 0; i < 4; ++i)
                bytes[8 + (size_t) i] = (juce::uint8) (length >> (24 - 8 * i));
            return std::move (bytes);
        }
    };

    std::vector<juce::uint8> pathTag (const juce::String& devicePath)
    {
        // UTF-16, big-endian here, with its terminator counted in the length.
        std::vector<juce::uint8> text;

        for (auto p = devicePath.toUTF16(); ! p.isEmpty(); ++p)
        {
            const auto unit = (juce::uint16) *p.getAddress();
            text.push_back ((juce::uint8) (unit >> 8));
            text.push_back ((juce::uint8) (unit & 0xff));
        }

        text.push_back (0);
        text.push_back (0);

        auto tag = Tag::start ("PPTH", 16);
        tag.u32 ((juce::uint32) text.size());
        tag.append (text);
        return tag.finish();
    }

    std::vector<juce::uint8> seekIndexTag()
    {
        // The seek index for variable bitrate files. Its layout is not known;
        // rekordbox leaves it empty for everything but MP3, and players have
        // accepted it empty.
        auto tag = Tag::start ("PVBR", 16);
        tag.u32 (0);
        tag.zeros (1604);
        return tag.finish();
    }

    std::vector<juce::uint8> gridTag (const std::vector<Beat>& beats)
    {
        auto tag = Tag::start ("PQTZ", 24);
        tag.u32 (0);
        tag.u32 (0x00080000);
        tag.u32 ((juce::uint32) beats.size());

        for (const auto& beat : beats)
        {
            tag.u16 (beat.beatInBar);
            tag.u16 (beat.tempoHundredths);
            tag.u32 (beat.milliseconds);
        }

        return tag.finish();
    }

    std::vector<juce::uint8> previewTag (const char* name, const std::vector<juce::uint8>& data)
    {
        auto tag = Tag::start (name, 20);
        tag.u32 ((juce::uint32) data.size());
        tag.u32 (0x00010000);
        tag.append (data);
        return tag.finish();
    }

    std::vector<juce::uint8> detailTag (const char* name, const std::vector<juce::uint8>& data,
                                        int bytesPerEntry, juce::uint32 unknown)
    {
        auto tag = Tag::start (name, 24);
        tag.u32 ((juce::uint32) bytesPerEntry);
        tag.u32 ((juce::uint32) (data.size() / (size_t) bytesPerEntry));
        tag.u32 (unknown);
        tag.append (data);
        return tag.finish();
    }

    constexpr juce::uint32 noLoop = 0xffffffffu;

    juce::uint32 millisecondsOf (double seconds)
    {
        return (juce::uint32) juce::jmax (0, juce::roundToInt (seconds * 1000.0));
    }

    /** The cue list of the first players, hot or memory. */
    std::vector<juce::uint8> cueTag (bool hot, const std::vector<Cue>& cues)
    {
        auto tag = Tag::start ("PCOB", 24);
        tag.u32 (hot ? 1 : 0);
        tag.u16 (0);
        tag.u16 ((int) cues.size());
        tag.u32 (hot || cues.empty() ? 0xffffffffu : (juce::uint32) cues.size() - 1);

        for (size_t i = 0; i < cues.size(); ++i)
        {
            const auto& cue = cues[i];
            tag.append ({ 'P', 'C', 'P', 'T' });
            tag.u32 (0x1c);
            tag.u32 (0x38);
            tag.u32 ((juce::uint32) (hot ? cue.hotCue : 0));
            tag.u32 (0);                        // not an active loop
            tag.u32 (0x00010000);

            // Memory cues are a list linked both ways, 0xffff at the ends; hot
            // cues are not linked.
            if (hot)
            {
                tag.u16 (0xffff);
                tag.u16 (0xffff);
            }
            else
            {
                tag.u16 (i == 0 ? 0xffff : (int) i - 1);
                tag.u16 (i + 1 == cues.size() ? 0xffff : (int) i + 1);
            }

            tag.u8 (1);                         // a point, not a loop
            tag.u8 (0);
            tag.u16 (1000);
            tag.u32 (millisecondsOf (cue.seconds));
            tag.u32 (noLoop);
            tag.zeros (16);
        }

        return tag.finish();
    }

    /** The cue list the nexus 2 players added, with names and colours. */
    std::vector<juce::uint8> extendedCueTag (bool hot, const std::vector<Cue>& cues)
    {
        auto tag = Tag::start ("PCO2", 20);
        tag.u32 (hot ? 1 : 0);
        tag.u16 ((int) cues.size());
        tag.u16 (0);

        for (const auto& cue : cues)
        {
            std::vector<juce::uint8> comment;

            // Kept in a local: the UTF-16 points into the string's own memory.
            const auto name = cue.name.substring (0, 255);

            for (auto p = name.toUTF16(); ! p.isEmpty(); ++p)
            {
                const auto unit = (juce::uint16) *p.getAddress();
                comment.push_back ((juce::uint8) (unit >> 8));
                comment.push_back ((juce::uint8) (unit & 0xff));
            }

            // A comment carries its terminator; no comment is no bytes at all,
            // not an empty string.
            if (! comment.empty())
            {
                comment.push_back (0);
                comment.push_back (0);
            }

            // rekordbox's entries are 88 bytes with no comment: what is known,
            // then 40 bytes nobody has explained.
            const auto length = 0x2c + comment.size() + 4 + 40;

            tag.append ({ 'P', 'C', 'P', '2' });
            tag.u32 (0x10);
            tag.u32 ((juce::uint32) length);
            tag.u32 ((juce::uint32) (hot ? cue.hotCue : 0));
            tag.u8 (1);                         // a point
            tag.u8 (0);
            tag.u16 (1000);
            tag.u32 (millisecondsOf (cue.seconds));
            tag.u32 (noLoop);
            tag.u8 (0);                         // memory cue colour, unused by hot cues
            tag.u8 (1);
            tag.zeros (6);
            tag.u16 (0);                        // loop length, numerator and denominator
            tag.u16 (0);
            tag.u32 ((juce::uint32) comment.size());
            tag.append (comment);
            tag.u8 (cue.colourCode);
            tag.u8 (cue.red);
            tag.u8 (cue.green);
            tag.u8 (cue.blue);
            tag.zeros (40);
        }

        return tag.finish();
    }

    std::vector<juce::uint8> threeBandCalibrationTag()
    {
        // Thresholds of the three bands, said to tell vocals from the rest.
        // Not understood; these are the values of one of rekordbox's files.
        auto tag = Tag::start ("PWVC", 14);
        tag.u16 (0);
        tag.u16 (0x005b);
        tag.u16 (0x008a);
        tag.u16 (0x018c);
        return tag.finish();
    }

    juce::MemoryBlock fileOf (const std::vector<std::vector<juce::uint8>>& tags)
    {
        size_t length = 28;

        for (const auto& tag : tags)
            length += tag.size();

        Tag header;
        header.append ({ 'P', 'M', 'A', 'I' });
        header.u32 (28);
        header.u32 ((juce::uint32) length);
        header.u32 (1);
        header.u32 (0x00010000);
        header.u32 (0x00010000);
        header.u32 (0);

        juce::MemoryBlock file;
        file.append (header.bytes.data(), header.bytes.size());

        for (const auto& tag : tags)
            file.append (tag.data(), tag.size());

        jassert (file.getSize() == length);
        return file;
    }
}

AnalysisFiles makeAnalysisFiles (const juce::String& devicePath, const Envelope& envelope,
                                 const std::vector<Beat>& beats, const std::vector<Cue>& hotCues)
{
    const auto path = pathTag (devicePath);
    const std::vector<Cue> memoryCues;

    AnalysisFiles files;

    files.dat = fileOf ({
        path,
        seekIndexTag(),
        gridTag (beats),
        previewTag ("PWAV", waveforms::bluePreview (envelope)),
        previewTag ("PWV2", waveforms::tinyPreview (envelope)),
        cueTag (true, hotCues),
        cueTag (false, memoryCues)
    });

    files.ext = fileOf ({
        path,
        detailTag ("PWV3", waveforms::blueDetail (envelope), 1, 0x00960000),
        cueTag (true, hotCues),
        cueTag (false, memoryCues),
        extendedCueTag (true, hotCues),
        extendedCueTag (false, memoryCues),
        detailTag ("PWV5", waveforms::colourDetail (envelope), 2, 0x00960305),
        detailTag ("PWV4", waveforms::colourPreview (envelope), 6, 0)
    });

    {
        // The three-band preview has no fourth header word.
        const auto preview = waveforms::threeBandPreview (envelope);
        auto tag = Tag::start ("PWV6", 20);
        tag.u32 (3);
        tag.u32 ((juce::uint32) (preview.size() / 3));
        tag.append (preview);

        files.twoEx = fileOf ({
            path,
            detailTag ("PWV7", waveforms::threeBandDetail (envelope), 3, 0x00960000),
            tag.finish(),
            threeBandCalibrationTag()
        });
    }

    return files;
}

} // namespace opendj::pioneer
