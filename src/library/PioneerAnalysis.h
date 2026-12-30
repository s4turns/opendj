/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <vector>

namespace opendj::pioneer
{

/** The folder a player looks in for a track's analysis, from the track's path
    on the stick: "P051/0001D603" for "/Contents/ARTISTTEST1/ALBUMTEST1/TITLETEST1.mp3".

    Players work this out for themselves and ignore the path the database gives,
    so a file anywhere else is never found and the player analyses the track
    itself. The hash was worked out from rekordbox and from players' own writes. */
juce::String analysisFolderFor (const juce::String& devicePath);

/** The waveform of a track as the files want it: 150 entries a second, each
    the peak of the mono sum and of its low, mid and high bands, from 0 to 1. */
struct Envelope
{
    static constexpr int entriesPerSecond = 150;

    std::vector<float> peak, low, mid, high;

    int size() const noexcept { return (int) peak.size(); }

    /** How many entries a track this long has, as rekordbox counts them. */
    static int entriesFor (juce::int64 frames, double sampleRate);

    /** Silence at the start, for a track a player starts later than we do. */
    void delayBy (int entries);

    /** Cuts or pads the end to this many entries. */
    void resize (int entries);
};

/** Builds an Envelope a block at a time, so a track is never held in memory
    whole. The bands split at 200 Hz and 2.5 kHz, where the waveforms these
    mappings were calibrated against split them. */
class EnvelopeBuilder
{
public:
    explicit EnvelopeBuilder (double sampleRate);

    /** Any number of channels; they are summed to mono. */
    void add (const juce::AudioBuffer<float>& block, int numSamples);

    Envelope finish();

private:
    void closeEntry();

    double sampleRate;
    juce::int64 samplesSeen = 0;
    juce::int64 entryEnds = 0;
    float peak = 0, low = 0, mid = 0, high = 0;
    Envelope envelope;

    juce::dsp::LinkwitzRileyFilter<float> lowSplit, highSplit;
    juce::AudioBuffer<float> mono, lows, rest, mids, highs;
};

/** One beat of a grid. */
struct Beat
{
    int beatInBar = 1;              ///< 1 to 4, 1 being the downbeat
    int tempoHundredths = 0;
    juce::uint32 milliseconds = 0;
};

/** A grid of one tempo: from the first beat at or after the start of the
    track to its end, numbered so that the given downbeat is a 1. */
std::vector<Beat> constantGrid (double bpm, double firstDownbeatSeconds, double lengthSeconds);

/** A hot cue as the players want it. */
struct Cue
{
    int hotCue = 1;                 ///< 1 is A
    double seconds = 0.0;
    juce::String name;
    int colourCode = 0;             ///< an index into rekordbox's hot cue palette
    juce::uint8 red = 0, green = 0, blue = 0;
};

/** The colour in rekordbox's hot cue palette nearest to this one, and that
    palette colour, for a cue's LEDs. */
Cue withNearestColour (Cue cue, juce::uint8 red, juce::uint8 green, juce::uint8 blue);

/** A track's three analysis files, ANLZ0000.DAT, .EXT and .2EX. The .DAT is
    what every player reads: the grid, the cues and a blue waveform. The .EXT
    adds the large scrolling waveforms, in blue and in colour, and the cues
    with names and colours; the .2EX has the three-band waveforms of the
    CDJ-3000. */
struct AnalysisFiles
{
    juce::MemoryBlock dat, ext, twoEx;
};

AnalysisFiles makeAnalysisFiles (const juce::String& devicePath, const Envelope& envelope,
                                 const std::vector<Beat>& beats, const std::vector<Cue>& hotCues);

/** The waveforms the files carry, worked out from an envelope. Public so they
    can be tested without taking files apart. */
namespace waveforms
{
    std::vector<juce::uint8> blueDetail (const Envelope&);       ///< PWV3, one byte an entry
    std::vector<juce::uint8> bluePreview (const Envelope&);      ///< PWAV, 400 columns
    std::vector<juce::uint8> tinyPreview (const Envelope&);      ///< PWV2, 100 columns
    std::vector<juce::uint8> colourDetail (const Envelope&);     ///< PWV5, two bytes an entry
    std::vector<juce::uint8> colourPreview (const Envelope&);    ///< PWV4, 1200 columns of six
    std::vector<juce::uint8> threeBandDetail (const Envelope&);  ///< PWV7, three bytes an entry
    std::vector<juce::uint8> threeBandPreview (const Envelope&); ///< PWV6, 1200 columns of three
}

} // namespace opendj::pioneer
