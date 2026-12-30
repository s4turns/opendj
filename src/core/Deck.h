/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include "analysis/AnalysisCache.h"
#include "analysis/Stems.h"
#include "analysis/TrackAnalysis.h"
#include "analysis/TapTempo.h"
#include "core/PlatterMotion.h"
#include "core/ResidentAudio.h"
#include "core/StemEffect.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace RubberBand { class RubberBandStretcher; }

namespace opendj
{

/** One playback deck.

    Tracks are decoded to memory in full when they load. That costs roughly
    10 MB per stereo minute, which is a price worth paying: it means the audio
    thread does random access reads at a fractional position with no disk, no
    read-ahead buffer and no lock, which is exactly what instant hot cues and
    jog wheel scratching need.

    The audio thread only ever reads an atomic pointer to a finished Track.
    Loading builds the replacement on a background thread and publishes it with
    one store; the displaced track is retired and freed later by cleanUp(), once
    the audio thread has demonstrably moved past it.
*/
class Deck
{
public:
    Deck (int deckIndex, juce::AudioFormatManager& formatManagerToUse);
    ~Deck();

    int getIndex() const noexcept { return index; }

    //==========================================================================
    // Message thread
    //==========================================================================

    /** Decodes a file and swaps it in. Returns false if it could not be read,
        leaving whatever was loaded before untouched. Pass what the library
        already knows to skip the tempo pass and use the tagged title. */
    bool loadFile (const juce::File& file, const KnownTrack* known = nullptr);

    void unload();

    /** Frees tracks the audio thread has finished with. Call periodically from
        a timer on the message thread. */
    void cleanUp();

    /** The file of the track on the deck. Only on the message thread, which is
        where retired tracks are freed; anywhere else, ask holdsFile(). */
    juce::File getLoadedFile() const;

    /** Whether this file is the one on the deck. Safe from any thread. */
    bool holdsFile (const juce::File& file) const;

    juce::String getTrackTitle() const;

    /** Why the last loadFile() returned false, in words a user can act on.
        Written by whichever thread did the loading and read by the interface
        afterwards, so it takes a lock; it is never touched by the audio thread. */
    juce::String getLastLoadError() const;

    /** Waveform peaks and the beat grid for the loaded track, or null when
        nothing is loaded. Safe to call from the interface: the returned object
        is immutable and keeps itself alive for as long as the caller holds it. */
    std::shared_ptr<const TrackAnalysis> getAnalysis() const;

    //==========================================================================
    // Transport, callable from any thread
    //==========================================================================

    void play();
    void pause();
    void togglePlay();

    /** Press and release of the cue button, following the familiar behaviour:
        while stopped, pressing sets the cue point and previews from it, and
        releasing jumps back and stops. While playing, pressing returns to the
        cue point and stops there. */
    void cuePressed();
    void cueReleased();

    void seekToSeconds (double seconds);
    void seekToFraction (double proportion);

    /** Moves the playhead a whole number of beats, forward for positive and
        back for negative, so the deck stays in phase with whatever it was
        synced to. A running loop moves with it, so the jump is not undone by
        the loop pulling the playhead back. Returns false when the track has
        no beat grid. */
    bool beatJump (double beats);

    /** With quantize on, the cue point, a newly set hot cue and the ends of
        a manual loop land on the nearest beat rather than wherever the
        finger was. Needs a beat grid; without one nothing is snapped. */
    //==========================================================================
    // Beat grid editing. Message or MIDI thread; never the audio thread.
    //==========================================================================

    /** The slowest and fastest tempo a grid can be given by hand. */
    static constexpr double minimumGridBpm = 40.0;
    static constexpr double maximumGridBpm = 300.0;

    /** Replaces the loaded track's beat grid. The first beat is kept within
        the first bar, which keeps which beat of the bar is the downbeat.
        Returns false with nothing loaded or a tempo out of range. Fires
        onBeatGridChanged so the grid can be kept with the track. */
    bool setBeatGrid (double bpm, double firstBeatSeconds);

    /** Changes the tempo by `deltaBpm`, keeping the beat nearest the playhead
        where it is, so the part of the grid being looked at does not slide
        away. The rest of the grid stretches from there. */
    bool adjustGridBpm (double deltaBpm);

    /** Multiplies the tempo, for a track detected at half or double speed.
        The beat nearest the playhead stays put. */
    bool scaleGridBpm (double factor);

    /** Slides the whole grid later (positive) or earlier, in seconds. */
    bool shiftGrid (double seconds);

    /** Makes the playhead a downbeat, the first beat of a bar, keeping the
        tempo. A track with no grid yet needs a tempo first. */
    bool setDownbeatHere();

    /** One tap of tap tempo at `nowSeconds` on a steady clock. Once there are
        enough taps the tempo is set from them, around the playhead as
        adjustGridBpm does, and refined with every further tap. Works on a
        track with no grid too, starting one at the playhead. Returns the
        tapped tempo, or 0 while there are too few taps. */
    double tapTempo (double nowSeconds);

    /** Puts back the grid the track had when it was loaded. */
    bool revertBeatGrid();

    /** Whether the grid has been changed since the track was loaded. */
    bool isBeatGridEdited() const;

    /** Called with the loaded file and the new grid after an edit, from
        whichever thread made it. Set once, before the deck is used. */
    std::function<void (const juce::File&, double bpm, double firstBeatSeconds)> onBeatGridChanged;

    void setQuantize (bool shouldQuantize) { quantize.store (shouldQuantize, std::memory_order_relaxed); }
    void toggleQuantize() { setQuantize (! isQuantizeEnabled()); }
    bool isQuantizeEnabled() const noexcept { return quantize.load (std::memory_order_relaxed); }

    /** 1.0 plays at the recorded speed. Pitch follows tempo unless key lock is on. */
    /** Ignored while a control record has the deck, since the record sets it. */
    void setTempoRatio (double ratio);

    /** Whether a control record moves this deck. Whoever renders it must then
        pass the record's motion to processBlock. Play, with the record not
        moving, plays on at the record's last tempo, and Pause stops that; while
        the record moves, it alone says whether the deck plays. */
    void setRecordControlled (bool shouldBe) noexcept { recordControlled.store (shouldBe, std::memory_order_relaxed); }
    bool isRecordControlled() const noexcept { return recordControlled.load (std::memory_order_relaxed); }
    double getTempoRatio() const noexcept { return tempoRatio.load (std::memory_order_relaxed); }

    /** A touch on the speed that is nobody's tempo: what keeps a deck in step
        with a clock that is not the sound card's. 1 is none, and it goes no
        further than 2% either way. Not shown anywhere, and not counted in the
        tempo. */
    void setRateTrim (double trim) { rateTrim.store (juce::jlimit (0.98, 1.02, trim), std::memory_order_relaxed); }
    double getRateTrim() const noexcept { return rateTrim.load (std::memory_order_relaxed); }

    /** With key lock on, a tempo change goes through a time stretcher and the
        pitch stays where the record put it. It is bypassed while a hand is on
        the platter: a stretcher cannot follow a scratch, and nobody expects a
        scratch to be in key. */
    void setKeyLock (bool shouldLock);
    void toggleKeyLock();
    bool isKeyLockEnabled() const noexcept { return keyLock.load (std::memory_order_relaxed); }

    /** Moves the pitch by whole semitones through the same stretcher key lock
        uses, leaving the tempo alone. Added to whatever the tempo fader is doing
        to the pitch, which is nothing with key lock on. Goes back to zero when a
        track loads, as the tempo does. */
    static constexpr int maximumKeyShift = 12;
    void setKeyShift (int semitones);
    int getKeyShift() const noexcept { return keyShift.load (std::memory_order_relaxed); }

    /** The key the deck is playing in now: the track's own, moved by the key
        shift and, with key lock off, by however far the tempo has taken it to
        the nearest semitone. Invalid when the track's key is not known. */
    MusicalKey getEffectiveKey() const;

    void setTrim (float linearGain);
    float getTrim() const noexcept { return trimGain.load (std::memory_order_relaxed); }

    /** Levels each track by its measured loudness. A gain of its own rather than
        a move of the trim, which stays the DJ's: a controller's knob sends where
        it physically is, and would otherwise take this straight back off. */
    void setAutoGainEnabled (bool shouldLevel);
    bool isAutoGainEnabled() const noexcept { return autoGainEnabled.load (std::memory_order_relaxed); }

    /** What the loaded track would be given, whether the level is on or not. */
    float getTrackAutoGain() const noexcept { return trackAutoGain.load (std::memory_order_relaxed); }

    /** What is being applied now: the above with auto gain on, otherwise 1. */
    float getAutoGain() const noexcept { return isAutoGainEnabled() ? getTrackAutoGain() : 1.0f; }

    //==========================================================================
    // Stems
    //==========================================================================

    /** Hands the deck a separated copy of the track it is already playing.
        Ignored if it does not match what is loaded, so a separation that
        finishes after the deck moved on is discarded rather than played. */
    void setSeparation (std::shared_ptr<const SeparatedTrack> separation, const juce::File& forFile);

    bool hasStems() const noexcept { return activeSeparation.load (std::memory_order_acquire) != nullptr; }

    /** The stems themselves, for reading off the audio thread: automix looks
        at the vocals to keep two singers apart. Null when there are none. */
    std::shared_ptr<const SeparatedTrack> getSeparation() const;

    /** 1 is the stem as recorded, 0 removes it. Takes effect on the next block,
        smoothed, so a pad does not click. */
    void setStemGain (Stem stem, float gain);
    float getStemGain (Stem stem) const;

    /** The stem pads, from any thread. A press with no stems, or of a pad that
        does not exist, does nothing: it does not start a separation, which is
        minutes of work nobody asked for. Only one pad plays at a time, and a
        new one replaces the last. They multiply with the knobs and leave them
        where they are, so getStemGain() does not see them.

        Toggling latches a pad until it is pressed again. Holding wins over a
        latched pad for as long as it is down and letting go returns to it. A
        track loading clears both. */
    void toggleStemPad (int slot);
    void holdStemPad (int slot, bool down);

    /** The pad playing now, or -1 with none on or no stems to apply one to. */
    int getStemPad() const noexcept;

    /** One effect on one stem, from any thread. Switching on with no stems does
        nothing, like a pad. Off stops feeding it and lets what is in it ring out.
        A track loading switches it off and clears it, and leaves the choices
        below as they were, since those are how the DJ likes it. */
    void setStemFxEnabled (bool shouldBeOn);
    void toggleStemFx();
    bool isStemFxEnabled() const noexcept;

    void setStemFxTarget (Stem stem);
    Stem getStemFxTarget() const noexcept { return static_cast<Stem> (stemFxTarget.load (std::memory_order_relaxed)); }

    void setStemFxType (StemEffect::Type type);
    StemEffect::Type getStemFxType() const noexcept { return stemFxType.load (std::memory_order_relaxed); }

    /** An index into StemEffect::beatDivisions. One past the end does nothing. */
    void setStemFxBeats (int division);
    int getStemFxBeats() const noexcept { return stemFxDivision.load (std::memory_order_relaxed); }

    /** 0 to 1: how much of the echo or reverb, and how far the low pass closes. */
    void setStemFxAmount (float amount);
    float getStemFxAmount() const noexcept { return stemFxAmount.load (std::memory_order_relaxed); }

    /** One beat of the loaded track at its recorded speed, kept up to date by the
        engine, which can read the grid. The audio thread cannot. */
    void setStemFxBeatSeconds (double seconds);
    double getStemFxBeatSeconds() const noexcept { return stemFxBeatSeconds.load (std::memory_order_relaxed); }

    //==========================================================================
    // Hot cues
    //==========================================================================

    static constexpr int numHotCues = opendj::numHotCues;

    /** Sets the hot cue to the current position if it is empty, or jumps to it
        if it is not. This is the one-button behaviour pads want. */
    void hotCuePressed (int slot);
    void clearHotCue (int slot);
    double getHotCueSeconds (int slot) const;
    bool hasHotCue (int slot) const;
    HotCues getHotCues() const;

    /** Called with the loaded file and every pad after one is set or cleared,
        from whichever thread pressed it, so the cues can be kept. Set once,
        before the deck is used. */
    std::function<void (const juce::File&, const HotCues&)> onHotCuesChanged;

    //==========================================================================
    // Loops
    //==========================================================================

    /** Sets the start of a loop at the playhead, leaving the end alone. */
    void setLoopIn();

    /** Sets the end at the playhead and starts looping, which is what pressing
        loop out on any piece of DJ gear does. */
    void setLoopOut();

    /** A loop of a given number of beats starting from the beat at or behind
        the playhead, so it lands in time rather than wherever the finger did.
        Returns false when the track has no beat grid to snap to, because an
        auto loop without one is just a guess. */
    bool setLoopBeats (double beats);

    /** Halving and doubling keep the start where it is, so a loop can be closed
        in on a bar without it wandering off the beat. */
    void halveLoop();
    void doubleLoop();

    /** Sticky: a length that is already looping is turned off, and any other
        length replaces the loop rather than stopping it. The button that
        started a loop is the one that stops it, which is how every loop
        section on every piece of DJ gear behaves. Returns true if a loop is
        running afterwards. */
    bool toggleLoopBeats (double beats);

    void setLoopEnabled (bool shouldLoop);
    void toggleLoop();
    void clearLoop();

    /** Jumps back to the start of the last loop and starts it again. */
    void reloop();

    bool hasLoop() const noexcept;
    bool isLoopEnabled() const noexcept { return loopEnabled.load (std::memory_order_relaxed); }
    double getLoopStartSeconds() const noexcept { return loopStartSeconds.load (std::memory_order_relaxed); }
    double getLoopEndSeconds() const noexcept   { return loopEndSeconds.load (std::memory_order_relaxed); }

    /** The length in beats of the last automatic loop, or 0 for one set by hand. */
    double getLoopBeats() const noexcept { return loopBeats.load (std::memory_order_relaxed); }

    /** A momentary loop. While it is held the deck repeats, and underneath the
        track keeps running, so letting go drops you where you would have been
        rather than where the loop left you. That is the whole difference
        between a roll and a loop, and it is why a roll can be used mid-phrase
        without losing the mix. */
    bool beginLoopRoll (double beats);
    void endLoopRoll();

    /** A loop of a given number of beats from a given point, rather than from
        the beat behind the playhead: cue loop starts one on a hot cue, and the
        slicer's loop is the window of beats it is cutting up. Leaves the
        playhead alone. False without a beat grid to measure the beats by. */
    bool setLoopFrom (double startSeconds, double beats);

    /** A roll somewhere else in the track: repeats `beats` from
        `loopStartSeconds` with the playhead put at `jumpToSeconds`, while the
        track runs on underneath exactly as it does under any roll, and
        endLoopRoll() lands on it. Called again while the roll is held, it moves
        the roll and keeps the track running underneath, so a run of slicer
        pads lands where the first one would have. Only on a playing deck,
        since a stopped one has no music running underneath to come back to. */
    bool beginSliceRoll (double loopStartSeconds, double beats, double jumpToSeconds);

    /** Where the window of `beatsPerWindow` beats around a time starts, the
        windows counted from the grid's downbeat so they fall on bars and
        phrases. Negative without a beat grid. */
    double getSliceWindowStart (double seconds, int beatsPerWindow) const;

    /** Where the track is on its own timeline: under a roll or slip, where it
        would have been, which is what the slicer cuts from. */
    double getTimelineSeconds() const noexcept;
    bool isLoopRolling() const noexcept { return rollActive.load (std::memory_order_relaxed); }

    //==========================================================================
    // Slip
    //==========================================================================

    /** Slip mode applies a roll's behaviour to everything else that takes the
        deck off the timeline: a hand on the platter, or a loop left running.
        The music carries on underneath, and letting go drops the playhead where
        it would have been rather than where the hand left it.

        That is what makes scratching over a running mix possible. Without it,
        every scratch costs you the phrase. */
    void setSlipEnabled (bool shouldSlip);
    void toggleSlip();
    bool isSlipEnabled() const noexcept { return slipEnabled.load (std::memory_order_relaxed); }

    /** Where the track would be if nothing had taken it off the timeline, in
        seconds, or a negative number when it is on the timeline. For drawing
        the ghost playhead. */
    double getSlipPositionSeconds() const noexcept { return slipPositionSeconds.load (std::memory_order_relaxed); }

    //==========================================================================
    // Brake, backspin, reverse and censor
    //==========================================================================

    static constexpr double brakeSeconds = 1.0;
    static constexpr double backspinSeconds = 1.5;
    static constexpr double backspinSpeed = 4.0;    ///< how fast it starts, against the tempo

    /** The platter's power cut: the deck slows to a stop over brakeSeconds and
        the pitch falls with it. Only a playing deck can be braked. With slip on
        the music runs on underneath, and the deck drops back in on time instead
        of stopping. */
    void brake();

    /** A hand flinging the record backwards: it starts backspinSpeed times as
        fast the wrong way and dies away over backspinSeconds. Slip treats it
        as it treats a brake. */
    void backspin();

    /** True while a brake or a backspin is running. Pressing play ends one and
        puts the deck back at its tempo; a hand on the platter or a pause ends
        one too. */
    bool isSpinningDown() const noexcept { return spinActive.load (std::memory_order_relaxed); }

    /** Plays backwards at the tempo until turned off. Running off the front of
        the track stops the deck and turns this off. With slip on the music
        carries on forwards underneath, and turning it off lands there. */
    void setReverse (bool shouldReverse);
    void toggleReverse();
    bool isReverseEnabled() const noexcept { return reverseEnabled.load (std::memory_order_relaxed); }

    /** The button radio DJs use for a word that cannot go out: backwards for as
        long as it is held, always with the music running on underneath, so
        letting go lands exactly where the track would have been. */
    void setCensor (bool shouldCensor);
    bool isCensorHeld() const noexcept { return censorHeld.load (std::memory_order_relaxed); }

    //==========================================================================
    // Preview
    //==========================================================================

    /** Plays another part of the track in the headphones, with the deck itself
        carrying on as it was: a second playhead that only the cue bus hears. It
        runs at the deck's tempo, forwards, through loops and past hot cues as
        though they were not there. Key lock and the stems are the deck's alone,
        so the preview moves in pitch with the fader and is always the full mix.

        With quantize on it starts on the beat, and against a playing deck in
        step with it, so it can be listened to over whatever the deck is synced
        to. Ends by itself at the end of the track or when another is loaded.
        Callable from any thread. */
    void startPreview (double seconds);

    /** The same from wherever this track was last previewed, or far enough ahead
        of the playhead to be worth hearing if it has not been. */
    void startPreview();

    void stopPreview();
    void togglePreview();

    /** Moves a running preview by a number of beats, forward for positive. It
        keeps its place in the beat. Half a second stands in for a beat on a
        track with no grid. */
    void jumpPreview (double beats);

    bool isPreviewing() const noexcept { return previewWanted.load (std::memory_order_acquire); }

    /** Where the preview is, or a negative number when there is none. */
    double getPreviewSeconds() const noexcept { return isPreviewing() ? previewSeconds.load (std::memory_order_relaxed) : -1.0; }

    /** How far ahead of the playhead a first preview of a track starts. */
    static constexpr double previewAheadBeats = 32.0;

    //==========================================================================
    // Jog wheel
    //==========================================================================

    /** A hand on the platter. While touched the wheel drives playback outright:
        the transport rate comes from the ticks, so the track stops when the hand
        stops and runs backwards when the hand does. */
    void setJogTouched (bool touched);
    bool isJogTouched() const noexcept { return jogTouched.load (std::memory_order_relaxed); }

    /** Relative movement since the last call, in controller ticks. Positive is
        forwards. Accumulates until the audio thread consumes it. */
    void addJogTicks (double ticks);

    /** How many ticks the controller reports for one full turn of the platter.
        The DJ-202 reports 512. */
    void setJogTicksPerRevolution (int ticks);

    //==========================================================================
    // State for the UI
    //==========================================================================

    bool isLoaded() const noexcept  { return activeTrack.load (std::memory_order_acquire) != nullptr; }
    bool isPlaying() const noexcept { return playing.load (std::memory_order_relaxed); }

    /** Locks in memory the audio this deck can reach soon, the track's and the
        stems', and lets go of what it can no longer reach (#59). Called every
        so often from a thread of its own, never the audio thread. Returns how
        many bytes are locked. */
    size_t keepAudioResident();

    /** Which load this deck's track came from, counted across all decks, so
        the most recently loaded deck has the highest number. Zero before
        anything has been loaded. */
    juce::uint64 getLoadSerial() const noexcept { return loadSerial.load (std::memory_order_relaxed); }
    double getPositionSeconds() const noexcept { return positionSeconds.load (std::memory_order_relaxed); }
    double getLengthSeconds() const noexcept   { return lengthSeconds.load (std::memory_order_relaxed); }
    double getCueSeconds() const noexcept      { return cuePointSeconds.load (std::memory_order_relaxed); }

    /** Peak level of the last block, for meters. Reading clears the hold. */
    float readAndResetPeak() noexcept;

    //==========================================================================
    // Audio thread
    //==========================================================================

    void prepare (double sampleRate, int blockSize);
    void releaseResources();

    /** Renders this deck into a stereo buffer, replacing its contents.

        With a platter, a control record moves the track instead of the tempo
        fader. Handled, the record is a hand on the platter; left to play, it is
        the music playing, key lock and all, and its speed becomes the tempo. If
        the signal goes while the record is playing, as when the needle is
        lifted, the deck plays on at that tempo until the record is back. */
    void processBlock (juce::AudioBuffer<float>& destination, const PlatterMotion* platter = nullptr);

    /** Renders the preview, replacing the buffer's contents, and returns whether
        there is one. Call after processBlock, for the same block. */
    bool renderPreview (juce::AudioBuffer<float>& destination);

private:
    /** One decoded file. Immutable once published. */
    struct Track
    {
        juce::File file;
        juce::String title;
        juce::AudioBuffer<float> audio;   // always two channels
        double sampleRate = 44100.0;
        juce::uint32 retiredAtBlock = 0;

        // The stretches of `audio` locked in memory, under separationMutex.
        // Unlocked when the track is freed, which is after the audio thread
        // has moved past it.
        ResidentBuffer resident;
    };

    void publish (std::unique_ptr<Track> newTrack);

    const int index;
    juce::AudioFormatManager& formatManager;

    mutable std::mutex loadErrorMutex;
    juce::String lastLoadError;

    std::atomic<juce::uint64> loadSerial { 0 };
    std::atomic<Track*> activeTrack { nullptr };

    // Stems live beside the track rather than inside it: a separation arrives
    // long after the track it belongs to, and swapping it in must not disturb a
    // deck that is already playing.
    //
    // Published the same way a track is, by storing one raw pointer. An
    // atomic<shared_ptr> would be the obvious thing and is exactly wrong here:
    // the standard library implements it with a spin lock, and the audio thread
    // must not wait on one. The owning pointer stays on the message thread and
    // the displaced one is retired until the audio thread has moved past it.
    std::atomic<const SeparatedTrack*> activeSeparation { nullptr };
    std::shared_ptr<const SeparatedTrack> ownedSeparation;
    std::array<ResidentBuffer, numStems> stemResidency;   // ownedSeparation's, under separationMutex
    std::vector<std::pair<std::shared_ptr<const SeparatedTrack>, juce::uint32>> retiredSeparations;

    // A separation arrives on its own worker, a track on the loader and the
    // cleaning up on the timer, and they can all be at this together. It covers
    // both retired lists, and a separation's check that it still belongs to the
    // loaded track along with the swap that acts on the answer, so that stems
    // cannot land on the track that replaced theirs. The audio thread never takes
    // it, and needs nothing it protects.
    mutable std::mutex separationMutex;

    std::array<std::atomic<float>, numStems> stemGains;
    std::array<juce::SmoothedValue<float>, numStems> stemGainRamps;   // audio thread

    std::atomic<int> latchedStemPad { -1 };
    std::atomic<int> heldStemPad { -1 };

    int currentStemPad() const noexcept;

    /** A stem's knob with the pad applied: what the stem should be playing at. */
    float effectiveStemGain (size_t stem, int pad) const noexcept;

    // Stems never quite sum to the mix a real model started from, so moving from
    // one to the other is a step in the waveform, and a held pad crosses it
    // twice. This fades between them: 0 is the mix, 1 is the stems. Key lock
    // reads ahead of the audible head, so it has a fade of its own, moved as it
    // is fed rather than as it is heard.
    juce::SmoothedValue<float> stemPathRamp { 0.0f };   // audio thread
    float feedStemPath = 0.0f;                          // audio thread
    std::array<float, numStems> feedStemGains;          // audio thread

    /** Puts every stem fade where it is heading, with no fade. For when nothing
        is being heard, or what was being heard is gone. Audio thread. */
    void settleStemRamps (const SeparatedTrack* separation) noexcept;

    // publish() cannot touch the fades or the stem effect, which belong to the
    // audio thread, and a deck started straight after a load may never pass
    // through silence on its way, so this asks for them to be settled at the top
    // of the next block.
    std::atomic<bool> stemSettleAsked { false };

    // Built in prepare() and then the audio thread's alone.
    std::unique_ptr<StemEffect> stemEffect;
    bool stemEffectLive = false;                        // audio thread: running this block

    // Leaving the stretcher, the effect is ahead of the room by what the
    // stretcher had been fed and not yet played. It sits out that many samples,
    // and then fades back up. Audio thread.
    juce::int64 stemEffectHold = 0;
    float stemEffectReturn = 1.0f;
    float stemReturnStep = 1.0f;

    std::atomic<bool> stemFxEnabled { false };
    std::atomic<int> stemFxTarget { static_cast<int> (Stem::vocals) };
    std::atomic<StemEffect::Type> stemFxType { StemEffect::Type::echo };
    std::atomic<int> stemFxDivision { 2 };              // one beat
    std::atomic<float> stemFxAmount { 0.5f };
    std::atomic<double> stemFxBeatSeconds { 0.5 };

    /** Tells the effect what is wanted this block and whether it is to run. */
    void startStemEffect (const SeparatedTrack* separation, bool stretching) noexcept;

    /** Forgets the effect's tail, if it has one. */
    void silenceStemEffect();

    // Apple's libc++ lacks atomic<shared_ptr>. Access this only through the
    // portable shared_ptr atomic free functions, which provide the same safety.
    std::shared_ptr<const TrackAnalysis> analysisData;
    std::unique_ptr<Track> owned;                       // the live track
    std::vector<std::unique_ptr<Track>> retired;        // under separationMutex

    std::atomic<bool> playing { false };
    std::atomic<bool> recordControlled { false };

    // Audio thread: what the control record did in the blocks before this one.
    bool recordFollowed = false;    // it moved the track
    bool recordSteady = false;      // and was playing by itself, with a signal
    bool recordLost = false;        // its signal went while it was playing
    bool recordHandled = false;     // a hand has it: started, stopped or scratched, not just nudged
    double recordStretchRate = 0.0; // the record's rate as the stretcher is given it
    double recordStretchLag = 0.0;  // how far the record is ahead of what the stretcher was fed, in samples
    std::atomic<double> tempoRatio { 1.0 };
    std::atomic<double> rateTrim { 1.0 };
    std::atomic<double> cuePointSeconds { 0.0 };
    std::atomic<double> positionSeconds { 0.0 };
    std::atomic<double> lengthSeconds { 0.0 };
    std::atomic<float> trimGain { 1.0f };
    std::atomic<bool> autoGainEnabled { false };
    std::atomic<float> trackAutoGain { 1.0f };
    juce::SmoothedValue<float> autoGainRamp { 1.0f };   // audio thread, so turning it on mid-track cannot click
    std::atomic<float> peakLevel { 0.0f };
    std::atomic<juce::uint32> blocksProcessed { 0 };

    // Seek requests cross to the audio thread as one atomic; negative means none.
    std::atomic<double> pendingSeekSeconds { -1.0 };
    // Set with a seek that should leave the track running underneath, as a
    // slice roll's jump does, rather than cancel it as a seek by hand does.
    std::atomic<bool> pendingSeekKeepsShadow { false };

    // True while the cue button is previewing, so releasing it stops playback.
    std::atomic<bool> previewingFromCue { false };

    std::array<std::atomic<double>, numHotCues> hotCues;   // negative means unset

    // Loop bounds are worked out on the message thread, where the beat grid can
    // be read, and cross to the audio thread as plain numbers. The audio thread
    // never touches the analysis: reading a shared pointer there would mean
    // taking a reference count, and that is not a realtime operation.
    std::atomic<double> loopStartSeconds { -1.0 };
    std::atomic<double> loopEndSeconds { -1.0 };
    std::atomic<double> loopBeats { 0.0 };                 // 0 when set by hand
    std::atomic<bool> loopEnabled { false };
    std::atomic<bool> rollActive { false };
    std::atomic<bool> slipEnabled { false };

    // Where the track would have been if nothing had taken it off the timeline.
    // A roll always uses this; slip mode extends it to scratching and looping.
    double slipPosition = 0.0;                             // audio thread, file samples
    bool slipValid = false;                                // audio thread only
    std::atomic<double> slipPositionSeconds { -1.0 };      // for the interface

    // A brake or backspin is asked for through `spinRequest` and then belongs to
    // the audio thread, which walks the playback rate to zero a sample at a time.
    enum SpinRequest : int { spinNone, spinBrake, spinBackspin, spinCancel };
    std::atomic<int> spinRequest { spinNone };
    std::atomic<bool> spinActive { false };
    std::atomic<bool> reverseEnabled { false };
    std::atomic<bool> censorHeld { false };
    double spinRate = 0.0;                                 // audio thread, file samples per device sample
    double spinRateStep = 0.0;                             // audio thread
    juce::int64 spinSamplesLeft = 0;                       // audio thread
    bool motionSlip = false;                               // audio thread: the shadow head is running for one of these

    /** Wraps a read head back to the loop start when it runs past the end.
        Returns true when it moved. Audio thread only. */
    bool wrapIntoLoop (double& position, double rate, const Track& track) const;

    std::atomic<bool> jogTouched { false };
    std::atomic<double> jogTicks { 0.0 };
    std::atomic<int> jogTicksPerRevolution { 512 };
    double pitchBend = 0.0;                                // audio thread only
    double scratchTarget = 0.0;                            // audio thread, in file samples
    bool scratchTargetValid = false;                       // audio thread only

    // Key lock. The stretcher is built in prepare(), so the audio thread only
    // ever uses it and never allocates it. It is fed from feedPosition, which
    // runs ahead of the audible readPosition by the stretcher's own delay.
    std::atomic<bool> keyLock { false };
    std::atomic<int> keyShift { 0 };
    std::atomic<bool> quantize { false };

    // The grid as loaded, for revert. Written by whichever thread loads.
    std::atomic<double> loadedBpm { 0.0 };
    std::atomic<double> loadedFirstBeatSeconds { 0.0 };

    TapTempo taps;                                         // message or MIDI thread
    std::mutex tapMutex;                                   // the two can both tap

    /** Moves the tempo to `bpm` around the beat nearest the playhead. */
    bool retempoAroundPlayhead (double bpm);

    /** A position snapped to the nearest beat when quantize is on and there
        is a grid, or left alone otherwise. Not for the audio thread. */
    double quantized (double seconds) const;
    std::unique_ptr<RubberBand::RubberBandStretcher> stretcher;
    juce::AudioBuffer<float> stretchInput;                 // one chunk fed to the stretcher
    juce::AudioBuffer<float> stretchDiscard;               // where its warm-up output goes
    double feedPosition = 0.0;                             // audio thread, in file samples
    bool stretchPrimed = false;                            // audio thread only

    void renderStretched (const Track& track, juce::AudioBuffer<float>& destination,
                          double rate, double fileToDevice, double pitchScale,
                          const SeparatedTrack* separation, const float* stemGainTargets,
                          float stemPathTarget);
    void feedStretcher (const Track& track, double fileToDevice,
                        const SeparatedTrack* separation, const float* stemGainTargets,
                        float stemPathTarget);

    // The preview. What is wanted crosses to the audio thread as atomics; a
    // negative seek means none. The beat length is what a seek is lined up by,
    // or 0 for not at all, and is written before the seek it belongs to.
    std::atomic<bool> previewWanted { false };
    std::atomic<double> previewSeekSeconds { -1.0 };
    std::atomic<double> previewAlignSeconds { 0.0 };
    std::atomic<double> previewJumpSeconds { 0.0 };
    std::atomic<double> previewSeconds { -1.0 };
    std::atomic<double> lastPreviewSeconds { -1.0 };    // where the last one on this track began
    const Track* previewTrack = nullptr;                // audio thread, only ever compared
    double previewPosition = 0.0;                       // audio thread, in file samples
    juce::SmoothedValue<float> previewGain { 0.0f };    // audio thread
    double blockStartPosition = 0.0;                    // audio thread: the head as this block began

    double readPosition = 0.0;                          // audio thread, in file samples
    double deviceSampleRate = 44100.0;
    juce::SmoothedValue<float> transportGain { 0.0f };  // ramps to kill play/pause clicks

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Deck)
};

} // namespace opendj
