/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "library/PioneerAnalysis.h"
#include "library/PioneerDatabase.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>

namespace opendj::pioneer
{

/** Which players a stick has to work on, which decides what is copied as it
    is and what is converted first. */
enum class Players
{
    /** Every player that reads a rekordbox USB library, back to the CDJ-2000:
        MP3, AAC, WAV and AIFF, to 48 kHz. FLAC and ALAC are converted. */
    any,

    /** CDJ-3000, CDJ-2000NXS2 and CDJ-TOUR1: FLAC and ALAC too, to 96 kHz. */
    newer
};

/** What the file is, as far as a player cares. */
struct AudioFacts
{
    enum class Kind { mp3, aac, alac, flac, wav, aiff, other };

    Kind kind = Kind::other;
    double sampleRate = 0.0;
    int bitsPerSample = 0;
    bool floatingPoint = false;
    bool plainPcmHeader = true;     ///< WAV with no extensible header, AIFF that is not AIFC
    juce::int64 frames = 0;
};

/** Reads what a file is from its header and the reader that opened it. */
AudioFacts factsOf (const juce::File& file, const juce::AudioFormatReader& reader);

/** What to put on the stick for one track. */
struct AudioPlan
{
    bool convert = false;
    juce::String reason;            ///< why it is converted, for the summary
    double sampleRate = 0.0;        ///< what the stick's file will have
    int bitsPerSample = 16;
    FileType fileType = FileType::mp3;
    juce::String extension;         ///< ".mp3", or ".wav" for a conversion
};

AudioPlan planFor (const juce::File& file, const AudioFacts& facts, Players players);

/** How much later than OpenDJ a player starts this file, in seconds.

    Pioneer players drop none of an MP3 encoder's delay, and play a header frame
    as a frame of silence. Measured on an XDJ-XZ by the Sustain project, against
    the gapless timeline: LAME files start 529 samples, their encoder delay and a
    frame later; FFmpeg files 529 and their encoder delay later; other files
    with a header frame a frame later. OpenDJ's own timeline depends on the
    decoder: CoreAudio, on a Mac, is gapless; JUCE's decoder, elsewhere, keeps
    the delays but skips the header frame. Anything that is not an MP3 lines up. */
double playerDelaySeconds (const juce::File& file, const juce::String& decoderName);

/** The part of playerDelaySeconds that reads the file: who wrote its header
    frame, and what that says about delay. */
struct Mp3Header
{
    enum class Encoder { none, lame, ffmpeg, other };

    Encoder encoder = Encoder::none;
    int encoderDelay = 0;           ///< samples, from a LAME-style tag
    int samplesPerFrame = 1152;
    int sampleRate = 44100;
};

Mp3Header readMp3Header (const juce::File& file);

/** Writes a converted copy as a plain PCM WAV, resampled if the plan says so,
    and builds the track's envelope from the same pass. Returns false if the
    reading or writing failed, or if stop was set. */
bool convertTo (const juce::File& target, juce::AudioFormatReader& reader, const AudioPlan& plan,
                EnvelopeBuilder& envelope, juce::int64& framesWritten, const std::atomic<bool>& stop);

/** Builds a track's envelope without writing anything. */
bool envelopeOf (juce::AudioFormatReader& reader, EnvelopeBuilder& envelope, const std::atomic<bool>& stop);

} // namespace opendj::pioneer
