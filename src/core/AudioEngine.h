/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "analysis/AnalysisCache.h"
#include "analysis/StemQueue.h"
#include "analysis/StemSeparator.h"
#include "core/BeatPosition.h"
#include "core/Deck.h"
#include "core/LinkSession.h"
#include "core/MicInput.h"
#include "core/TimecodeInput.h"
#include "core/Mixer.h"
#include "core/AppCapture.h"
#include "core/DeviceEndpoint.h"
#include "core/ResidentAudio.h"
#include "core/OutputRouter.h"
#include "core/WiredDelayLine.h"
#include "core/Sampler.h"
#include "core/RealtimeStats.h"
#include "core/SetRecorder.h"
#include "light/LightController.h"
#include "stream/Broadcaster.h"
#include "stream/RtmpBroadcaster.h"
#include "visual/Visualizer.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>

namespace opendj
{

/** Owns the audio device, the decks and the mixer, and does the per-block work.

    Output routing follows the convention every DJ interface uses: master on the
    first output pair, headphone cue on the second. A controller with a built in
    interface, such as the Roland DJ-202, presents exactly those four channels.
    On a plain two channel device the cue bus has nowhere to go and is dropped.
*/
class AudioEngine final : private juce::AudioIODeviceCallback,
                          private juce::Timer
{
public:
    static constexpr int numDecks = Mixer::numChannels;

    /** Tests say which stem models count, so that a stand-in separator is what
        runs on a machine that has real ones installed. */
    explicit AudioEngine (StemSeparator::Models stemModels = StemSeparator::Models::useInstalled);
    ~AudioEngine() override;

    /** Opens an output device and starts the engine. Returns an error string,
        empty on success.

        A DJ controller almost always carries its own audio interface, and it is
        the one the music has to come out of: playing into the machine's default
        output means no headphone cue at all, and a jog wheel felt through the
        desktop's latency feels broken however good the MIDI is. Names to look
        for are passed in, and the default device is the fallback rather than
        the first choice. */
    juce::String initialise (const juce::StringArray& preferredDeviceNames = {},
                             const juce::XmlElement* savedDeviceState = nullptr);

    /** The open device as XML, to be handed back to initialise next time.
        Returns null before a device is open. */
    std::unique_ptr<juce::XmlElement> getDeviceState();

    /** How much a device type is worth reaching for, lower being better.

        Public because it is the one rule in the device search worth pinning
        down in a test: a build that quietly started preferring DirectSound
        again would sound broken and nothing would fail. */
    static int preferenceForDeviceType (const juce::String& typeName);

    /** Takes the device away before anything else is torn down.

        The destructor does this too, but by then the decks, the mixer and the
        sampler are minutes from being freed and the device thread is still
        calling into them. Shutting down explicitly, first, is the only ordering
        that is actually guaranteed. Safe to call twice. */
    void stop();

    /** How much of the decks' audio, tracks and stems together, is locked in
        memory around their playheads just now. */
    size_t getResidentAudioBytes() const noexcept { return residentAudioBytes.load (std::memory_order_relaxed); }

    /** The device that was opened, and why. For the status bar and the log. */
    juce::String getDeviceChoiceReason() const { return deviceChoiceReason; }

    juce::AudioDeviceManager& getDeviceManager() noexcept { return deviceManager; }

    /** How long each audio callback takes, for measuring (#48). Off until
        stats.enabled is set; the device's own xrun count is
        getDeviceManager().getXRunCount(). */
    AudioCallbackStats& getCallbackStats() noexcept { return callbackStats; }
    juce::AudioFormatManager& getFormatManager() noexcept { return formatManager; }

    Deck& getDeck (int deckIndex) noexcept { return *decks[(size_t) deckIndex]; }
    Mixer& getMixer() noexcept { return mixer; }

    /** Eight slots of short sounds, mixed in after the mixer. They join the
        master rather than a channel because a sample is dropped on top of the
        mix, not faded into it. */
    Sampler& getSampler() noexcept { return sampler; }

    /** A microphone from the device's inputs, laid over the mix after the
        sampler, with talkover and a choice of whether the speakers hear it. */
    MicInput& getMic() noexcept { return mic; }

    /** A stereo line from the device's inputs, such as browser or system
        audio through a loopback device, laid over the mix before the mic so
        talkover ducks it along with the music. */
    MicInput& getAux() noexcept { return aux; }

    /** The turntable that can drive each deck from a control record. The deck
        follows it while Deck::isRecordControlled says so, and then its pair of
        inputs is no longer heard through the mic or the aux: a control record
        is a loud tone. */
    TimecodeInput& getTimecode (int deckIndex) noexcept
    {
        return timecode[(size_t) juce::jlimit (0, numDecks - 1, deckIndex)];
    }

    /** The most device inputs the engine reads: four pairs, enough for a mic
        and a line on any interface, and a fixed size so the audio thread
        never has to grow a buffer. */
    static constexpr int maxInputChannels = 8;

    /** Reads a file into a sampler slot on a background thread. The callback
        runs on the message thread, with an empty string on success and the
        reason on failure. */
    void loadSampleAsync (int slot, const juce::File& file,
                          std::function<void (juce::String)> onComplete = {});

    /** Records a sample from a deck into a sampler slot: the loop if the deck
        is looping, otherwise `beats` beats from the beat at or behind the
        playhead. Taken from the track itself rather than the deck's output,
        so it is exact to the sample, free of the EQ and effects, and lands on
        the grid. Written as a WAV into `folder` so it survives a restart, and
        given the track's tempo so it can be synced. Message thread; the
        callback runs on the message thread with an empty string on success. */
    void captureSampleAsync (int slot, int deckIndex, double beats, const juce::File& folder,
                             std::function<void (juce::String)> onComplete = {});

    /** The tempo the music is at now: the lowest playing deck with a beat
        grid, at its pitch. 0 when none is. What synced samples follow. */
    double getMasterTempo() const;

    /** Where captured samples are written unless told otherwise. */
    static juce::File defaultSampleFolder();

    /** Decodes and analyses a file on a background thread, then swaps it onto
        the deck. Decoding a long track and finding its beat grid takes a second
        or two, which is far too long to spend on the message thread. The
        callback runs on the message thread. */
    void loadTrackAsync (int deckIndex, const juce::File& file,
                         std::function<void (bool)> onComplete = {});

    /** Somewhere to ask whether a file was analysed before, and to report the
        result when it was not. Optional; without one every load runs the full
        analysis. The cache must outlive the engine or be cleared with null. */
    void setAnalysisCache (AnalysisCache* cache) noexcept
    {
        analysisCache.store (cache, std::memory_order_release);
    }

    /** The installed cache, for the interface to read and write track metadata
        such as hot cue names. Null when none is installed. */
    AnalysisCache* getAnalysisCache() const noexcept
    {
        return analysisCache.load (std::memory_order_acquire);
    }

    /** Separates the track on a deck into its four parts, in the background,
        and hands them to the deck when they are ready. It runs ahead of anything
        being prepared. Told false on the message thread if there is nothing to
        separate, no separator, or it failed. Told nothing if the request was
        given up: the deck had another track by its turn, or the engine stopped.

        `byHand` is a person pressing the button, which tries again a track that
        failed earlier this session. Automix asks without it, so that it cannot
        spend minutes again on a track that will not separate. */
    void separateDeckAsync (int deckIndex, std::function<void (bool)> onComplete = {}, bool byHand = false);

    /** True from a deck asking for its track's stems until they arrive, and while
        its track happens to be the one being prepared. */
    bool isDeckSeparating (int deckIndex) const;

    /** How far along a separation is, from 0 to 1. */
    float getSeparationProgress (int deckIndex) const;

    /** Separates tracks ahead of time, so that when one is loaded its stems are
        there at once. Only while no deck is playing, and keeping nothing in
        memory, unless the track turns out to be on a deck that has none. Files
        that are not there are left out. */
    void prepareStems (const std::vector<juce::File>& tracks);

    /** Forgets the tracks being prepared. What a deck asked for carries on. */
    void cancelStemPreparation();

    bool isPreparingStems() const { return stemQueue.isPreparing(); }

    StemQueue::Progress getStemQueueProgress() const { return stemQueue.getProgress(); }

    StemSeparator& getStemSeparator() noexcept { return stemSeparator; }

    /** Matches one deck's tempo and beat phase to another. Returns false when
        either deck has no usable beat grid, which is the honest answer for
        material the analyser could not read.

        Tempos are matched at the nearest half, whole or double time, since
        beat detection often lands an octave out. With `maxStretch` above
        zero, a match needing more than that fraction of stretch is refused
        and nothing is changed; the auto crossfader uses it, so it never
        plays a track far from its own speed to make a mix work. */
    bool syncDeck (int followerIndex, int leaderIndex, double maxStretch = 0.0);

    /** The deck a sync should follow, or -1 when there is nothing to follow.

        With two decks this was never a question. With four it is the whole of
        the feature: the answer is the deck that is playing, has a grid, and is
        nearest, which is what somebody pressing sync means by "the other one". */
    int findSyncLeader (int followerIndex) const;

    /** The tempo and beat shared with other applications through Ableton Link.

        While it is on, the deck the room hears and the session are kept at one
        tempo, whichever of the two it was that moved. Alone in the session, the
        session's beat is laid on the deck's, so that whoever joins lands on it.
        With others in it theirs is left be, and the decks are kept on it
        instead, by running them a shade fast or slow. */
    LinkSession& getLink() noexcept { return link; }

    /** Matches a deck to the Link session: its tempo, and if it is playing, its
        beat. False with nobody else in the session or no beat grid, and with
        `maxStretch`, when the match would stretch it further than that. */
    bool syncDeckToLink (int deckIndex, double maxStretch = 0.0);

    /** Keeps the decks and the Link session together. The engine's timer calls
        it, ten times a second. Message thread. */
    void updateLink();

    /** How far a first track will be stretched to start at the tempo of a
        session it finds others in. Further than this, it starts at its own. */
    static constexpr double mostLinkStretch = 0.16;

    /** Levels every deck's track by its measured loudness, or stops doing so. */
    void setAutoGainEnabled (bool shouldLevel);
    bool isAutoGainEnabled() const noexcept { return decks[0]->isAutoGainEnabled(); }

    /** Shifts one deck the shortest way to the key another is playing in, or to
        its relative, which has the same notes. Leaves the tempo alone, and
        replaces any shift the deck already had. Returns false when either key is
        not known, and changes nothing. */
    bool matchDeckKey (int followerIndex, int leaderIndex);

    /** The deck's analysed tempo scaled by its tempo fader, or 0 with no grid. */
    double getEffectiveBpm (int deckIndex) const;

    /** The deck whose tempo the master effects follow, or -1 with none.

        The one the room is hearing: playing, with a grid, and loudest by its
        fader and the crossfader. Whoever is playing into the mix is who a
        master echo is meant to lock to, not whichever deck was touched last. */
    int findMasterTempoDeck() const;

    /** Where that deck is on its grid, or will be so many seconds from now as
        it is going. From atomics only, for any thread. */
    BeatPosition getBeatPosition (double secondsAhead = 0.0) const;

    /** What the room is hearing, for the visuals to name: the loudest playing
        deck by its fader and the crossfader, with or without a beat grid.
        Empty when nothing is playing. */
    juce::String getNowPlayingTitle() const;

    /** The deck `getNowPlayingTitle` names, or -1. */
    int findNowPlayingDeck() const { return findLoudestPlayingDeck (false); }

    /** How much of a deck reaches the room: its fader times its side of the
        crossfader, 0 to 1, whether or not it is playing. */
    float getDeckAudibility (int deckIndex) const;

    /** What the visuals need of a deck, from atomics only, so the render
        thread can ask thirty times a second. */
    struct DeckStatus
    {
        bool loaded = false;
        bool playing = false;
        float audibility = 0.0f;
        double positionSeconds = 0.0;
    };

    DeckStatus getDeckStatus (int deckIndex) const;

    /** The deck most recently loaded that is waiting its turn while another
        is on air: loaded, not playing, and not the one the room hears. -1
        when nothing is on air or nothing is waiting. */
    int findNextUpDeck() const;

    /** Title of `findNextUpDeck`, or empty. */
    juce::String getComingUpTitle() const;

    bool isDeckLoading (int deckIndex) const noexcept
    {
        return juce::isPositiveAndBelow (deckIndex, numDecks)
            && loading[(size_t) deckIndex].load (std::memory_order_relaxed);
    }

    /** Where the master and cue busses go. Changing it takes effect on the
        next block; the audio thread reads it once per block and nothing is
        reopened, so this is safe to call while playing. */
    void setOutputMode (OutputMode mode) noexcept
    {
        outputMode.store (mode, std::memory_order_relaxed);
    }

    OutputMode getOutputMode() const noexcept
    {
        return outputMode.load (std::memory_order_relaxed);
    }

    /** How many outputs the open device is actually using, or 0 with none. */
    int getNumOutputChannels() const noexcept
    {
        return deviceOutputChannels.load (std::memory_order_relaxed);
    }

    /** How many inputs the open device is actually using, or 0 with none. The
        mic has nothing to hear until one is chosen in Audio setup. */
    int getNumInputChannels() const noexcept
    {
        return deviceInputChannels.load (std::memory_order_relaxed);
    }

    /** True when the cue bus can be heard: four outputs on separate pairs, or
        two on a split, or headphones on a device of their own that is playing. */
    bool hasCueOutput() const noexcept
    {
        switch (getHeadphonesPlace())
        {
            case DevicePlace::masterDevice: return cueIsAudible (getOutputMode(), getNumOutputChannels());
            case DevicePlace::ownDevice:    return headphonesOut.getState() == DeviceEndpoint::State::running;
            case DevicePlace::none:         break;
        }

        return false;
    }

    //==========================================================================
    // A device for each role (#66).

    using DevicePlace = opendj::DevicePlace;

    /** The headphones: on the engine's device they follow the output mode,
        outputs 3 and 4 or the split. On their own device those outputs of the
        engine's device stay silent, and a split is not made, since the master
        no longer has anything to share its pair with. The device is opened
        here, on the message thread; the error says why it could not be. */
    juce::String setHeadphonesPlace (DevicePlace place, const DeviceEndpoint::Choice& device = {});
    DevicePlace getHeadphonesPlace() const noexcept { return headphonesPlace.load (std::memory_order_relaxed); }
    DeviceEndpoint& getHeadphonesEndpoint() noexcept { return headphonesOut; }

    /** The booth: a copy of the master, with its own level and delay, for
        the monitor next to the DJ. On the engine's device it takes the pair
        starting at `firstChannel`, from the third output on; a pair the
        headphones are using stays theirs. */
    juce::String setBoothPlace (DevicePlace place, int firstChannel = 2, const DeviceEndpoint::Choice& device = {});
    DevicePlace getBoothPlace() const noexcept { return boothPlace.load (std::memory_order_relaxed); }
    int getBoothFirstChannel() const noexcept { return boothFirstChannel.load (std::memory_order_relaxed); }
    DeviceEndpoint& getBoothEndpoint() noexcept { return boothOut; }

    /** The booth's level, as a gain from 0 to 1 against the master. */
    void setBoothLevel (float gain) noexcept { boothLevel.store (juce::jlimit (0.0f, 1.0f, gain), std::memory_order_relaxed); }
    float getBoothLevel() const noexcept { return boothLevel.load (std::memory_order_relaxed); }

    /** How much later the booth and the headphones play, up to maxOutputDelay
        seconds: to line the booth up with the main speakers' sound arriving
        from across the room, or headphones on a faster device with the master. */
    static constexpr double maxOutputDelay = 0.050;
    void setBoothDelay (double seconds) noexcept { boothDelaySeconds.store (juce::jlimit (0.0, maxOutputDelay, seconds), std::memory_order_relaxed); }
    double getBoothDelay() const noexcept { return boothDelaySeconds.load (std::memory_order_relaxed); }
    void setHeadphonesDelay (double seconds) noexcept { headphonesDelaySeconds.store (juce::jlimit (0.0, maxOutputDelay, seconds), std::memory_order_relaxed); }
    double getHeadphonesDelay() const noexcept { return headphonesDelaySeconds.load (std::memory_order_relaxed); }

    /** The mic and the aux: on the engine's device they read its inputs as
        before, by the pair each has chosen; on a device of their own they read
        the pair chosen on that device, through a DeviceEndpoint; placed
        nowhere they hear nothing. */
    juce::String setMicPlace (DevicePlace place, const DeviceEndpoint::Choice& device = {});
    DevicePlace getMicPlace() const noexcept { return micPlace.load (std::memory_order_relaxed); }
    DeviceEndpoint& getMicEndpoint() noexcept { return micIn; }
    const DeviceEndpoint& getMicEndpoint() const noexcept { return micIn; }

    juce::String setAuxPlace (DevicePlace place, const DeviceEndpoint::Choice& device = {});
    DevicePlace getAuxPlace() const noexcept { return auxPlace.load (std::memory_order_relaxed); }
    DeviceEndpoint& getAuxEndpoint() noexcept { return auxIn; }
    const DeviceEndpoint& getAuxEndpoint() const noexcept { return auxIn; }

    /** How the endpoints open a device. The engine's own looks the name up
        among the device manager's types; tests hand in a device of their own. */
    void setDeviceOpener (DeviceEndpoint::Opener opener);

    /** Looks after the endpoints: notices one that has gone and reopens one
        that has come back. The engine's timer calls this; so can a test. */
    void checkEndpoints (double nowSeconds);

    //==========================================================================
    // Driving the engine directly. The device callback is one caller of these
    // and not a privileged one: an offline render, a test, or some future
    // plugin wrapper is another. Keeping the per block work behind a private
    // callback is what let four decks ship with two of them silent, because
    // nothing outside a running sound card could reach it.
    //==========================================================================

    /** Sizes every buffer and prepares the decks, the mixer and the sampler. */
    void prepareToPlay (double sampleRate, int blockSize);

    /** Renders one block of the whole engine into the given device outputs,
        with the device's inputs for the mic when there are any. Realtime safe:
        allocates nothing, locks nothing, opens nothing. */
    void renderNextBlock (float* const* outputs, int numOutputChannels, int numSamples,
                          const float* const* inputs = nullptr, int numInputChannels = 0);

    /** A one line summary of the open device, for the status bar. */
    juce::String getDeviceDescription() const;

    /** How many beats one echo repeat lasts on a deck. The mixer is told the
        length in seconds; this is where that is worked out, because the tempo
        lives on the deck and the mixer has no idea decks exist. A deck with no
        beat grid falls back to half a second, which is a musical guess rather
        than a silent failure. */
    void setEchoBeats (int deckIndex, double beats);
    double getEchoBeats (int deckIndex) const noexcept
    {
        return juce::isPositiveAndBelow (deckIndex, numDecks)
            ? echoBeats[(size_t) deckIndex].load (std::memory_order_relaxed)
            : 1.0;
    }

    /** Records the master output, exactly what the room hears, including the
        crossfader and the master gain. */
    SetRecorder& getRecorder() noexcept { return recorder; }

    /** Sends that same master output to a broadcast server. */
    Broadcaster& getBroadcaster() noexcept { return broadcaster; }

    /** Sends that same master output to an RTMP target, such as YouTube or
        Twitch, through an ffmpeg subprocess. */
    RtmpBroadcaster& getRtmpBroadcaster() noexcept { return rtmpBroadcaster; }

    /** Draws MilkDrop visuals from that same master output. Its frames go
        to the RTMP broadcast by themselves, wired up here once, so a
        broadcast started with live video gets them without the interface
        having to know either end. */
    Visualizer& getVisualizer() noexcept { return visualizer; }

    /** Lights: DMX from here, and beats and buttons to lighting software. */
    LightController& getLights() noexcept { return lights; }

    /** Starts recording at the open device's sample rate, in the format the
        settings ask for. Returns the file, or an invalid file with `error`
        filled in. */
    juce::File startRecording (const RecordingSettings& settings, juce::String& error);

private:
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                           int numInputChannels,
                                           float* const* outputChannelData,
                                           int numOutputChannels,
                                           int numSamples,
                                           const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

    void timerCallback() override;

    juce::AudioDeviceManager deviceManager;
    juce::AudioFormatManager formatManager;

    std::array<std::unique_ptr<Deck>, numDecks> decks;
    Mixer mixer;

    // Keeps what each deck can reach soon in memory, four times a second (#59).
    // After the decks, so it is gone before they are.
    void keepDeckAudioResident();
    PeriodicThread residencyKeeper { "Deck audio residency", 250, [this] { keepDeckAudioResident(); } };
    std::atomic<size_t> residentAudioBytes { 0 };

    juce::ThreadPool loaderPool { juce::ThreadPoolOptions{}.withNumberOfThreads (numDecks) };
    std::array<std::atomic<bool>, numDecks> loading {};
    std::atomic<AnalysisCache*> analysisCache { nullptr };

    StemSeparator stemSeparator;

    // After the decks and the separator, which it reaches until it is shut down.
    StemQueue stemQueue;

    StemQueue::Config makeStemQueueConfig();
    void giveStemsToDecks (const juce::File& track);

    std::array<juce::AudioBuffer<float>, numDecks> deckBuffers, previewBuffers;
    juce::AudioBuffer<float> masterBuffer;
    juce::AudioBuffer<float> cueBuffer;

    // The mix to record and broadcast when the mic or aux is kept out of the
    // speakers, and the device's inputs, copied before the outputs are cleared.
    juce::AudioBuffer<float> recordingBuffer;
    juce::AudioBuffer<float> inputBuffer;

    // The booth's copy of the master, and the two delays (#66).
    juce::AudioBuffer<float> boothBuffer;
    WiredDelayLine<juce::dsp::DelayLineInterpolationTypes::None> boothDelay, headphonesDelay;
    juce::SmoothedValue<float> boothGain;

    /** Delays a stereo bus in place by `seconds`, rounded to a sample. */
    static void delayInPlace (WiredDelayLine<juce::dsp::DelayLineInterpolationTypes::None>& line,
                              juce::AudioBuffer<float>& bus, int numSamples, double seconds, double sampleRate) noexcept;

    DeviceEndpoint::Opener makeDeviceOpener();
    DeviceEndpoint headphonesOut { DeviceEndpoint::Direction::output, makeDeviceOpener() };
    DeviceEndpoint boothOut { DeviceEndpoint::Direction::output, makeDeviceOpener() };
    DeviceEndpoint micIn { DeviceEndpoint::Direction::input, makeDeviceOpener() };
    DeviceEndpoint auxIn { DeviceEndpoint::Direction::input, makeDeviceOpener() };
    std::atomic<DevicePlace> micPlace { DevicePlace::masterDevice }, auxPlace { DevicePlace::masterDevice };

    // What the mic and the aux heard on devices of their own, this block.
    juce::AudioBuffer<float> micDeviceBuffer, auxDeviceBuffer;
    std::atomic<DevicePlace> headphonesPlace { DevicePlace::masterDevice };
    std::atomic<DevicePlace> boothPlace { DevicePlace::none };
    std::atomic<int> boothFirstChannel { 2 };
    std::atomic<float> boothLevel { 1.0f };
    std::atomic<double> boothDelaySeconds { 0.0 }, headphonesDelaySeconds { 0.0 };

    std::atomic<int> deviceOutputChannels { 0 };
    std::atomic<int> deviceInputChannels { 0 };
    std::atomic<OutputMode> outputMode { OutputMode::separatePairs };
    juce::String deviceChoiceReason;

    Sampler sampler;
    MicInput mic;
    MicInput aux { MicInput::Source::stereo };
    std::array<TimecodeInput, (size_t) numDecks> timecode;
    SetRecorder recorder;
    Broadcaster broadcaster;
    RtmpBroadcaster rtmpBroadcaster;
    Visualizer visualizer;

    LinkSession link;
    LightController lights { [this] (double ahead) { return getBeatPosition (ahead); } };

    /** What the audio thread needs to say where a deck is against the Link
        session, and what it says. It cannot read an analysis for itself. */
    struct LinkDeck
    {
        std::atomic<double> beatSeconds { 0.0 };        // 0 with no grid
        std::atomic<double> firstBeatSeconds { 0.0 };
        std::atomic<double> sessionBeats { 1.0 };       // of the session's, to one of the deck's
        std::atomic<double> ahead { 0.0 };              // answered: beats ahead of the session
        std::atomic<bool> startOver { true };           // the answer so far means nothing any more
    };

    std::array<LinkDeck, numDecks> linkDecks;

    /** Fills in the questions, and the audio thread the answers. */
    void describeDecksToLink (double sessionTempo);
    void measureAgainstLink (int numSamples) noexcept;

    // As they were at the last look, to tell which of the two has moved.
    int linkLeader = -1;
    double linkSessionTempo = 0.0;
    double linkDeckTempo = 0.0;

    double preparedSampleRate = 44100.0;
    std::atomic<int> preparedBlockSize { 0 };
    AudioCallbackStats callbackStats;
    std::atomic<double> outputLatencySeconds { 0.0 };
    int timerTicks = 0;

    std::array<std::atomic<double>, numDecks> echoBeats {};

    /** Pushes each deck's beat length into the mixer's echo. Cheap, and done on
        the timer rather than per block: a tempo fader does not move fast enough
        for a fiftieth of a second to matter. */
    void updateEchoTimes();

    /** The playing deck the room hears most, or -1. */
    int findLoudestPlayingDeck (bool requireBeatGrid) const;

    /** Asks the open device for a buffer size a DJ can play on, if it is
        sitting on something far larger. Some backends open at a quarter of a
        second, which is unusable however good everything above it is. */
    void tightenBufferSize();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};

} // namespace opendj
