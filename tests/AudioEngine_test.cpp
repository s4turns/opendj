/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/AudioEngine.h"

#include <array>
#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;
using opendj::AudioEngine;
using opendj::Mixer;
using opendj::OutputMode;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    /** A WAV of a steady tone, loud enough that any gain staging still leaves
        something to measure. Written to a real file because loading a deck is
        the path under test and it takes a file, not a buffer. */
    struct ToneFile
    {
        ToneFile (double seconds = 2.0, double frequency = 440.0)
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();

            const auto numSamples = (int) std::lround (seconds * sampleRate);
            juce::AudioBuffer<float> audio (2, numSamples);

            const auto delta = juce::MathConstants<double>::twoPi * frequency / sampleRate;

            for (int i = 0; i < numSamples; ++i)
            {
                const auto value = (float) std::sin (delta * i) * 0.8f;

                for (int ch = 0; ch < 2; ++ch)
                    audio.setSample (ch, i, value);
            }

            juce::WavAudioFormat wav;
            std::unique_ptr<juce::FileOutputStream> stream (file.getFile().createOutputStream());

            if (stream != nullptr)
                if (std::unique_ptr<juce::AudioFormatWriter> writer (
                        wav.createWriterFor (stream.get(), sampleRate, 2, 24, {}, 0));
                    writer != nullptr)
                {
                    stream.release();   // the writer owns it now
                    writer->writeFromAudioSampleBuffer (audio, 0, numSamples);
                }
        }

        juce::File get() const { return file.getFile(); }

        juce::TemporaryFile file { ".wav" };
    };

    /** An engine with somewhere to render into, and no sound card anywhere. */
    struct Harness
    {
        Harness()
        {
            engine.prepareToPlay (sampleRate, blockSize);

            // Everything off the crossfader, so a measurement is about the deck
            // and not about where the crossfader happens to be sitting.
            auto& mixer = engine.getMixer();
            mixer.setMasterGain (1.0f);

            for (int c = 0; c < Mixer::numChannels; ++c)
            {
                mixer.setChannelFader (c, 1.0f);
                mixer.setChannelCrossfaderAssign (c, Mixer::CrossfaderAssign::thru);
            }

            for (auto& channel : storage)
                channel.assign ((size_t) blockSize, 0.0f);

            for (size_t i = 0; i < storage.size(); ++i)
                outputs[i] = storage[i].data();
        }

        /** Renders enough blocks for the gain ramps to settle, then answers the
            loudest sample on the given output. */
        float render (int outputChannel, int blocks = 24)
        {
            auto peak = 0.0f;

            for (int block = 0; block < blocks; ++block)
            {
                engine.renderNextBlock (outputs.data(), (int) outputs.size(), blockSize);

                peak = 0.0f;

                for (const auto sample : storage[(size_t) outputChannel])
                    peak = juce::jmax (peak, std::abs (sample));
            }

            return peak;
        }

        /** The same, with something on the device's inputs. `input` is written
            to the given input channel before every block, which is what lets a
            test point an input at one of the engine's own output channels. */
        float renderWithInput (int outputChannel, std::vector<float>& input, float level, int blocks = 24)
        {
            auto peak = 0.0f;
            const float* inputs[] = { input.data() };

            for (int block = 0; block < blocks; ++block)
            {
                std::fill (input.begin(), input.end(), level);
                engine.renderNextBlock (outputs.data(), (int) outputs.size(), blockSize, inputs, 1);

                peak = 0.0f;

                for (const auto sample : storage[(size_t) outputChannel])
                    peak = juce::jmax (peak, std::abs (sample));
            }

            return peak;
        }

        void loadAndPlay (int deckIndex, const juce::File& file)
        {
            auto& deck = engine.getDeck (deckIndex);
            REQUIRE (deck.loadFile (file));
            REQUIRE (deck.isLoaded());
            deck.play();
        }

        AudioEngine engine;
        std::array<std::vector<float>, 4> storage;
        std::array<float*, 4> outputs {};
    };

    // The engine builds thread pools and a device manager, which want the JUCE
    // singletons to exist even though no device is ever opened here.
    struct ScopedJuce
    {
        juce::ScopedJuceInitialiser_GUI juce;
    };
}

TEST_CASE ("every deck reaches the master bus", "[engine][decks]")
{
    ScopedJuce scoped;
    ToneFile tone;

    // The one that mattered: decks C and D were rendered into buffers with no
    // channels and no samples, because the callback built two views for four
    // decks. They were silent for as long as four decks existed, and the mixer
    // was handed pointers to nothing, which is where the crash on exit came
    // from. Every deck, every time, is the only assertion that catches it.
    for (int deckIndex = 0; deckIndex < AudioEngine::numDecks; ++deckIndex)
    {
        Harness h;
        h.loadAndPlay (deckIndex, tone.get());

        INFO ("deck " << deckIndex);
        REQUIRE (h.render (0) > 0.1f);
        REQUIRE (h.render (1) > 0.1f);
    }
}

TEST_CASE ("a deck with nothing on it is silent", "[engine][decks]")
{
    ScopedJuce scoped;
    Harness h;

    REQUIRE (h.render (0) == 0.0f);
}

TEST_CASE ("a loaded deck that is not playing is silent", "[engine][decks]")
{
    ScopedJuce scoped;
    ToneFile tone;
    Harness h;

    auto& deck = h.engine.getDeck (2);
    REQUIRE (deck.loadFile (tone.get()));

    REQUIRE (h.render (0) == 0.0f);
}

TEST_CASE ("a preview is heard in the headphones and nowhere else", "[engine][preview]")
{
    ScopedJuce scoped;
    ToneFile tone;

    for (int deckIndex = 0; deckIndex < AudioEngine::numDecks; ++deckIndex)
    {
        INFO ("deck " << deckIndex);

        Harness h;
        auto& deck = h.engine.getDeck (deckIndex);
        REQUIRE (deck.loadFile (tone.get()));
        h.engine.getMixer().setCueGain (1.0f);
        h.engine.getMixer().setCueMix (0.0f);

        // Stopped, so anything in the speakers at all came from the preview.
        deck.startPreview (0.5);
        REQUIRE (h.render (2) > 0.1f);
        REQUIRE (h.render (3) > 0.1f);
        REQUIRE (h.render (0) == 0.0f);
        REQUIRE (h.render (1) == 0.0f);

        deck.stopPreview();
        REQUIRE (h.render (2) == 0.0f);
    }
}

TEST_CASE ("what the room hears is the same to the sample with a preview running", "[engine][preview]")
{
    ScopedJuce scoped;
    ToneFile tone;
    Harness with, without;

    with.loadAndPlay (0, tone.get());
    without.loadAndPlay (0, tone.get());
    with.engine.getDeck (0).startPreview (1.0);

    for (int block = 0; block < 40; ++block)
    {
        with.render (0, 1);
        without.render (0, 1);

        REQUIRE (with.storage[0] == without.storage[0]);
        REQUIRE (with.storage[1] == without.storage[1]);
    }
}

TEST_CASE ("a preview takes the place of the deck's own cue rather than joining it", "[engine][preview]")
{
    ScopedJuce scoped;
    ToneFile tone;
    Harness h;

    h.loadAndPlay (0, tone.get());
    auto& mixer = h.engine.getMixer();
    mixer.setCueGain (0.2f);
    mixer.setCueMix (0.0f);
    mixer.setChannelCue (0, true);

    const auto deckAlone = h.render (2);
    h.engine.getDeck (0).startPreview (1.0);
    const auto previewing = h.render (2);

    REQUIRE (deckAlone > 0.01f);
    REQUIRE (previewing < deckAlone * 1.1f);
    REQUIRE (previewing > deckAlone * 0.5f);
}

TEST_CASE ("two decks together are louder than one", "[engine][decks]")
{
    ScopedJuce scoped;
    ToneFile tone;

    // Well under the master soft clipper, which would otherwise squash the two
    // deck case back towards the one deck case and make this prove nothing.
    constexpr float quiet = 0.3f;

    auto one = 0.0f;

    {
        Harness h;
        h.engine.getMixer().setMasterGain (quiet);
        h.loadAndPlay (2, tone.get());
        one = h.render (0);
    }

    Harness h;
    h.engine.getMixer().setMasterGain (quiet);
    h.loadAndPlay (2, tone.get());
    h.loadAndPlay (3, tone.get());

    // Two of the four decks, and neither of them A or B. A build that quietly
    // dropped one would read the same as one deck.
    REQUIRE (one > 0.05f);
    REQUIRE (h.render (0) > one * 1.4f);
}

TEST_CASE ("the engine writes nothing past the end of a block", "[engine][decks]")
{
    ScopedJuce scoped;
    ToneFile tone;
    Harness h;

    h.loadAndPlay (0, tone.get());

    // A canary either side of a short block, to catch a render that trusts the
    // length it was prepared with rather than the one it was given.
    constexpr int shortBlock = 64;
    constexpr float canary = -12345.0f;

    for (auto& channel : h.storage)
        std::fill (channel.begin(), channel.end(), canary);

    h.engine.renderNextBlock (h.outputs.data(), (int) h.outputs.size(), shortBlock);

    for (const auto& channel : h.storage)
        for (size_t i = (size_t) shortBlock; i < channel.size(); ++i)
            REQUIRE (channel[i] == canary);
}

TEST_CASE ("a block longer than the engine prepared for comes out silent", "[engine][decks]")
{
    ScopedJuce scoped;
    ToneFile tone;
    Harness h;

    h.loadAndPlay (0, tone.get());

    // Growing a buffer here would allocate on the audio thread, so the block is
    // not rendered. The outputs are still cleared first, because silence is the
    // right answer for a block that cannot be filled: leaving whatever the
    // device had in the buffer would be noise.
    std::vector<float> wide ((size_t) blockSize * 4, -1.0f);
    std::array<float*, 4> outputs { wide.data(), wide.data(), wide.data(), wide.data() };

    h.engine.renderNextBlock (outputs.data(), (int) outputs.size(), blockSize * 4);

    for (const auto sample : wide)
        REQUIRE (sample == 0.0f);
}

TEST_CASE ("a mic that is off is not heard", "[engine][mic]")
{
    ScopedJuce scoped;
    Harness h;
    std::vector<float> input ((size_t) blockSize);

    REQUIRE (h.renderWithInput (0, input, 0.25f) == 0.0f);
}

TEST_CASE ("a mic reaches the speakers but not the headphones", "[engine][mic]")
{
    ScopedJuce scoped;
    Harness h;
    std::vector<float> input ((size_t) blockSize);

    h.engine.getMic().setEnabled (true);

    // Master on outputs 1 and 2, cue on 3 and 4: the voice is on the first
    // pair at its own level and nowhere in the second.
    REQUIRE_THAT (h.renderWithInput (0, input, 0.25f), WithinAbs (0.25f, 1.0e-3f));
    REQUIRE_THAT (h.renderWithInput (1, input, 0.25f), WithinAbs (0.25f, 1.0e-3f));
    REQUIRE (h.renderWithInput (2, input, 0.25f) == 0.0f);
}

TEST_CASE ("a mic kept out of the speakers is not heard in them", "[engine][mic]")
{
    ScopedJuce scoped;
    Harness h;
    std::vector<float> input ((size_t) blockSize);

    h.engine.getMic().setEnabled (true);
    h.engine.getMic().setRouting (opendj::MicInput::Routing::recordingOnly);

    REQUIRE (h.renderWithInput (0, input, 0.25f) == 0.0f);
}

TEST_CASE ("a mic on an input that shares memory with an output is still heard", "[engine][mic]")
{
    ScopedJuce scoped;
    Harness h;

    h.engine.getMic().setEnabled (true);

    // The input is the engine's own first output channel. Clearing the outputs
    // before reading the inputs would silence it, and the voice would never
    // arrive.
    REQUIRE_THAT (h.renderWithInput (0, h.storage[0], 0.25f), WithinAbs (0.25f, 1.0e-3f));
}

TEST_CASE ("nothing is named as now playing when no deck is playing", "[engine][decks]")
{
    AudioEngine engine;
    REQUIRE (engine.getNowPlayingTitle().isEmpty());
}

TEST_CASE ("a track loaded while another plays is named as coming up next", "[engine][decks]")
{
    ScopedJuce scoped;
    ToneFile first, second;
    Harness h;

    // Nothing on air, so nothing is "next" yet.
    REQUIRE (h.engine.findNextUpDeck() == -1);
    REQUIRE (h.engine.getComingUpTitle().isEmpty());

    h.loadAndPlay (0, first.get());
    REQUIRE (h.engine.findNextUpDeck() == -1);

    REQUIRE (h.engine.getDeck (1).loadFile (second.get()));
    REQUIRE (h.engine.findNextUpDeck() == 1);
    REQUIRE (h.engine.getComingUpTitle() == h.engine.getDeck (1).getTrackTitle());

    // Once it plays it is no longer waiting.
    h.engine.getDeck (1).play();
    REQUIRE (h.engine.findNextUpDeck() == -1);

    // The newest load wins when two are waiting.
    h.engine.getDeck (1).pause();
    REQUIRE (h.engine.getDeck (2).loadFile (second.get()));
    REQUIRE (h.engine.findNextUpDeck() == 2);

    h.engine.getDeck (2).unload();
    REQUIRE (h.engine.findNextUpDeck() == 1);
}

TEST_CASE ("a deck's audibility follows its fader and its side of the crossfader", "[engine][mixer]")
{
    AudioEngine engine;
    auto& mixer = engine.getMixer();

    mixer.setChannelFader (0, 0.5f);
    mixer.setChannelCrossfaderAssign (0, Mixer::CrossfaderAssign::thru);
    REQUIRE_THAT (engine.getDeckAudibility (0), WithinAbs (0.5f, 1.0e-4f));

    mixer.setChannelFader (0, 1.0f);
    mixer.setChannelCrossfaderAssign (0, Mixer::CrossfaderAssign::a);
    mixer.setCrossfaderPosition (-1.0f);
    REQUIRE_THAT (engine.getDeckAudibility (0), WithinAbs (1.0f, 1.0e-4f));
    mixer.setCrossfaderPosition (1.0f);
    REQUIRE_THAT (engine.getDeckAudibility (0), WithinAbs (0.0f, 1.0e-4f));
}

#include "core/AutoMix.h"

TEST_CASE ("the auto crossfader carries a playlist from one track to the next", "[engine][automix]")
{
    ScopedJuce scoped;
    ToneFile a (6.0, 330.0), b (6.0, 440.0), c (6.0, 550.0);
    Harness h;

    opendj::AutoMix automix (h.engine);
    automix.setQueue ({ a.get(), b.get(), c.get() });
    automix.setFadeSeconds (2.0);
    automix.setLoop (false);

    // A block at a time: the audio advances by real block lengths, the
    // clock handed to the mixer is the same simulated time, and the message
    // loop is pumped so loader callbacks land.
    auto now = 0.0;
    const auto step = [&]
    {
        h.engine.renderNextBlock (h.outputs.data(), (int) h.outputs.size(), blockSize);
        now += blockSize / sampleRate;
        automix.tick (now);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
    };

    const auto runUntil = [&] (std::function<bool()> done, double limitSeconds)
    {
        const auto end = now + limitSeconds;

        while (! done() && now < end)
            step();

        return done();
    };

    automix.start (0);
    REQUIRE (runUntil ([&] { return automix.getCurrentIndex() == 0; }, 5.0));
    REQUIRE (h.engine.getDeck (0).isPlaying());
    REQUIRE (h.engine.getMixer().getCrossfaderPosition() == -1.0f);

    // The second track is loaded ahead and waits on the idle deck.
    REQUIRE (runUntil ([&] { return automix.getNextIndex() == 1 && h.engine.getDeck (1).isLoaded(); }, 5.0));
    REQUIRE_FALSE (h.engine.getDeck (1).isPlaying());

    // Then the fade: the crossfader leaves deck A and deck B starts.
    REQUIRE (runUntil ([&] { return automix.isFading(); }, 8.0));
    REQUIRE (h.engine.getDeck (1).isPlaying());
    REQUIRE (automix.getCurrentIndex() == 1);

    REQUIRE (runUntil ([&] { return ! automix.isFading(); }, 4.0));
    REQUIRE (h.engine.getMixer().getCrossfaderPosition() == 1.0f);
    REQUIRE_FALSE (h.engine.getDeck (0).isLoaded());   // cleared for the next one
    REQUIRE (h.engine.getDeck (1).isPlaying());

    // And on to the third, back on deck A.
    REQUIRE (runUntil ([&] { return automix.isFading(); }, 8.0));
    REQUIRE (automix.getCurrentIndex() == 2);
    REQUIRE (runUntil ([&] { return ! automix.isFading(); }, 4.0));
    REQUIRE (h.engine.getMixer().getCrossfaderPosition() == -1.0f);
    REQUIRE (h.engine.getDeck (0).isPlaying());

    // Nothing follows the last track, and it plays out and stops the run.
    REQUIRE (automix.getNextIndex() == -1);
    REQUIRE (runUntil ([&] { return ! automix.isRunning(); }, 10.0));
}

TEST_CASE ("a deck playing on a mixer nobody has touched is audible, and named", "[engine][mixer]")
{
    ScopedJuce scoped;
    ToneFile tone;

    // No Harness: it sets every fader itself, which is exactly what hid this.
    // A fresh mixer had its gain at 0.8 but its reported fader position at 0,
    // so the deck was heard and yet counted as silent.
    AudioEngine engine;
    REQUIRE_THAT (engine.getMixer().getChannelFader (0), WithinAbs (0.8f, 1.0e-4f));

    REQUIRE (engine.getDeck (0).loadFile (tone.get()));
    engine.getDeck (0).play();

    REQUIRE (engine.getDeckAudibility (0) > 0.0f);
    REQUIRE (engine.findNowPlayingDeck() == 0);
    REQUIRE (engine.getNowPlayingTitle() == engine.getDeck (0).getTrackTitle());
    REQUIRE (engine.getNowPlayingTitle().isNotEmpty());
}

TEST_CASE ("a track loaded onto a deck starts at its own tempo", "[engine][decks]")
{
    ScopedJuce scoped;
    ToneFile first, second;
    AudioEngine engine;

    REQUIRE (engine.getDeck (0).loadFile (first.get()));
    engine.getDeck (0).setTempoRatio (1.28);

    // Matched to something else for the last track; the next one must not
    // inherit the stretch.
    REQUIRE (engine.getDeck (0).loadFile (second.get()));
    REQUIRE_THAT (engine.getDeck (0).getTempoRatio(), WithinAbs (1.0, 1.0e-9));

    engine.getDeck (0).setTempoRatio (0.9);
    engine.getDeck (0).unload();
    REQUIRE_THAT (engine.getDeck (0).getTempoRatio(), WithinAbs (1.0, 1.0e-9));
}

TEST_CASE ("a sample recorded from a deck is a bar on the grid, at the track's tempo", "[engine][sampler]")
{
    ScopedJuce scoped;
    ToneFile tone (6.0, 330.0);
    Harness h;

    auto& deck = h.engine.getDeck (0);
    REQUIRE (deck.loadFile (tone.get()));
    REQUIRE (deck.setBeatGrid (120.0, 0.0));   // a beat every half second

    deck.seekToSeconds (1.2);
    h.engine.renderNextBlock (h.outputs.data(), (int) h.outputs.size(), blockSize);

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("opendj-capture-" + juce::String (juce::Random::getSystemRandom().nextInt64()));

    auto finished = false;
    juce::String error;

    h.engine.captureSampleAsync (3, 0, 4.0, folder, [&] (juce::String result)
    {
        error = result;
        finished = true;
    });

    for (int i = 0; i < 5000 && ! finished; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (1);

    REQUIRE (finished);
    INFO (error);
    REQUIRE (error.isEmpty());

    auto& sampler = h.engine.getSampler();
    REQUIRE (sampler.isSlotLoaded (3));
    REQUIRE_THAT (sampler.getSlotBpm (3), WithinAbs (120.0, 1e-9));
    REQUIRE_THAT (sampler.getSlotLengthSeconds (3), WithinAbs (2.0, 1e-3));   // four beats

    // Kept as a file, so it comes back after a restart.
    REQUIRE (sampler.getSlotFile (3).existsAsFile());
    REQUIRE (sampler.getSlotFile (3).isAChildOf (folder));

    sampler.clearSlot (3);
    folder.deleteRecursively();
}

TEST_CASE ("recording a sample needs a track on the deck", "[engine][sampler]")
{
    ScopedJuce scoped;
    Harness h;

    juce::String error;
    h.engine.captureSampleAsync (0, 1, 4.0, juce::File::getSpecialLocation (juce::File::tempDirectory),
                                 [&] (juce::String result) { error = result; });

    // Refused at once, before anything is decoded or written.
    REQUIRE (error.containsIgnoreCase ("load a track"));
    REQUIRE_FALSE (h.engine.getSampler().isSlotLoaded (0));
}

TEST_CASE ("matching keys takes the short way, and allows for a key already moved", "[engine][key]")
{
    juce::TemporaryFile file (".wav");
    {
        juce::AudioBuffer<float> content (2, 44100);
        content.clear();
        juce::WavAudioFormat wav;
        auto stream = std::make_unique<juce::FileOutputStream> (file.getFile());
        REQUIRE (stream->openedOk());
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.release(), 44100.0, 2, 16, {}, 0));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (content, 0, 44100));
    }

    opendj::AudioEngine engine;
    auto& follower = engine.getDeck (0);
    auto& leader = engine.getDeck (1);

    const auto loadWithKey = [&file] (opendj::Deck& deck, const char* key)
    {
        opendj::KnownTrack known;
        known.analysed = true;
        known.bpm = 120.0;
        known.key = opendj::MusicalKey::fromString (key);
        REQUIRE (deck.loadFile (file.getFile(), &known));
    };

    SECTION ("the same mode moves to the same key")
    {
        loadWithKey (follower, "Am");
        loadWithKey (leader, "Bm");
        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == 2);
    }

    SECTION ("a minor and its relative major need no shift")
    {
        loadWithKey (follower, "Am");
        loadWithKey (leader, "C");
        follower.setKeyShift (5);
        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == 0);
    }

    SECTION ("it goes down rather than a long way up")
    {
        loadWithKey (follower, "C");
        loadWithKey (leader, "A#");
        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == -2);
    }

    SECTION ("the leader's key is the one it is playing in")
    {
        loadWithKey (follower, "Am");
        loadWithKey (leader, "Am");
        leader.setKeyShift (2);
        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == 2);
    }

    SECTION ("a tempo moving the leader's pitch counts, and with key lock it does not")
    {
        loadWithKey (follower, "Am");
        loadWithKey (leader, "Am");
        leader.setTempoRatio (std::pow (2.0, 1.0 / 12.0));   // a semitone fast

        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == 1);

        leader.setKeyLock (true);
        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == 0);
    }

    SECTION ("matching twice gives the same answer")
    {
        loadWithKey (follower, "Am");
        loadWithKey (leader, "Bm");
        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == 2);
    }

    SECTION ("with either key unknown nothing moves")
    {
        loadWithKey (follower, "");
        loadWithKey (leader, "Am");
        follower.setKeyShift (3);
        REQUIRE_FALSE (engine.matchDeckKey (0, 1));
        REQUIRE (follower.getKeyShift() == 3);
        REQUIRE_FALSE (engine.matchDeckKey (0, 0));
    }
}

TEST_CASE ("where the music is on its grid is the deck the room hears's", "[engine][lights]")
{
    ScopedJuce scoped;
    ToneFile tone (10.0, 330.0);
    Harness h;
    auto& engine = h.engine;

    REQUIRE (engine.getBeatPosition().deck == -1);

    auto& deck = engine.getDeck (1);
    REQUIRE (deck.loadFile (tone.get()));
    REQUIRE (deck.setBeatGrid (120.0, 0.25));
    deck.seekToSeconds (3.0);
    h.render (0, 1);
    REQUIRE (engine.getBeatPosition().deck == -1);      // on a deck, but not playing

    deck.play();
    h.render (0, 4);

    auto position = engine.getBeatPosition();
    REQUIRE (position.deck == 1);
    REQUIRE_THAT (position.bpm, WithinAbs (120.0, 1.0e-9));
    REQUIRE_THAT (position.beat, WithinAbs ((deck.getPositionSeconds() - 0.25) / 0.5, 1.0e-9));
    REQUIRE_THAT (engine.getBeatPosition (0.1).beat - position.beat, WithinAbs (0.2, 1.0e-9));
    REQUIRE_THAT (engine.getBeatPosition (-0.1).beat - position.beat, WithinAbs (-0.2, 1.0e-9));

    // Faster, there is more of the music in the time ahead.
    deck.setTempoRatio (1.1);
    position = engine.getBeatPosition();
    REQUIRE_THAT (position.bpm, WithinAbs (132.0, 1.0e-9));
    REQUIRE_THAT (engine.getBeatPosition (0.1).beat - position.beat, WithinAbs (0.22, 1.0e-9));

    // After the end of a loop is the start of it, however far ahead.
    REQUIRE (deck.setLoopBeats (2.0));
    h.render (0, 4);
    REQUIRE (deck.isLoopEnabled());
    const auto start = deck.getLoopStartSeconds(), end = deck.getLoopEndSeconds();
    const auto now = deck.getPositionSeconds();
    REQUIRE (now < end);
    const auto toTheEnd = (end - now) / 1.1;
    const auto beatOf = [] (double seconds) { return (seconds - 0.25) / 0.5; };

    REQUIRE_THAT (engine.getBeatPosition (toTheEnd - 0.01).beat, WithinAbs (beatOf (end - 0.011), 1.0e-6));
    REQUIRE_THAT (engine.getBeatPosition (toTheEnd + 0.01).beat, WithinAbs (beatOf (start + 0.011), 1.0e-6));
    REQUIRE_THAT (engine.getBeatPosition (toTheEnd + (end - start) / 1.1 + 0.01).beat, WithinAbs (beatOf (start + 0.011), 1.0e-6));
    deck.clearLoop();

    // Louder, another deck is what the room hears.
    auto& louder = engine.getDeck (0);
    REQUIRE (louder.loadFile (tone.get()));
    REQUIRE (louder.setBeatGrid (100.0, 0.0));
    louder.play();
    engine.getMixer().setChannelFader (1, 0.2f);
    h.render (0, 4);
    REQUIRE (engine.getBeatPosition().deck == 0);

    // With no grid there is no saying where it is.
    REQUIRE (louder.loadFile (tone.get()));
    deck.pause();
    louder.play();

    if (const auto analysis = louder.getAnalysis(); analysis == nullptr || ! analysis->hasTempo())
        REQUIRE (engine.getBeatPosition().deck == -1);
}

//==============================================================================
// A device for each role (#66).

#include "FakeAudioDevice.h"

namespace
{
    using opendj::DeviceEndpoint;
    using opendj::testing::FakeAudioDevice;
    using Place = AudioEngine::DevicePlace;

    /** An engine on a six output device, and fake devices for the rest. */
    struct RoleHarness
    {
        RoleHarness()
        {
            h.engine.setDeviceOpener (devices.opener());

            for (auto& channel : storage)
                channel.assign ((size_t) blockSize, 0.0f);

            for (size_t i = 0; i < storage.size(); ++i)
                outputs[i] = storage[i].data();
        }

        /** Renders blocks, each followed by a callback of every other device,
            and answers the loudest sample of the last block on an output. */
        float render (int outputChannel, int blocks = 24)
        {
            for (int block = 0; block < blocks; ++block)
            {
                h.engine.renderNextBlock (outputs.data(), (int) outputs.size(), blockSize);
                devices.tickAll();
            }

            return peakOf (storage[(size_t) outputChannel]);
        }

        static float peakOf (const std::vector<float>& samples)
        {
            float peak = 0.0f;

            for (auto v : samples)
                peak = juce::jmax (peak, std::abs (v));

            return peak;
        }

        /** The loudest of the last block an other device played on a channel. */
        float played (const juce::String& device, int channel)
        {
            auto* d = devices.device (device);
            return d == nullptr ? -1.0f : peakOf (d->lastPlayed (channel, (size_t) blockSize));
        }

        Harness h;
        FakeAudioDevice::Registry devices;
        std::array<std::vector<float>, 6> storage;
        std::array<float*, 6> outputs {};
    };

    DeviceEndpoint::Choice fake (const juce::String& name) { return { "Fake", name, 0 }; }
}

TEST_CASE ("headphones on a device of their own hear the cue, and the master device's pair goes quiet", "[engine][roles]")
{
    ScopedJuce scoped;
    ToneFile tone;
    RoleHarness r;
    r.devices.plugIn ("Headset");

    auto& deck = r.h.engine.getDeck (0);
    REQUIRE (deck.loadFile (tone.get()));
    r.h.engine.getMixer().setCueGain (1.0f);
    r.h.engine.getMixer().setCueMix (0.0f);
    deck.startPreview (0.5);

    REQUIRE (r.h.engine.setHeadphonesPlace (Place::ownDevice, fake ("Headset")).isEmpty());
    CHECK (r.h.engine.hasCueOutput());

    r.render (0, 40);
    CHECK (r.played ("Headset", 0) > 0.1f);
    CHECK (r.played ("Headset", 1) > 0.1f);
    CHECK (r.render (2, 1) == 0.0f);
    CHECK (r.render (3, 1) == 0.0f);
    CHECK (r.render (0, 1) == 0.0f);

    // Back on the master device, the cue is on 3 and 4 again.
    r.h.engine.setHeadphonesPlace (Place::masterDevice);
    CHECK (r.render (2) > 0.1f);
    CHECK (r.h.engine.getHeadphonesEndpoint().getState() == DeviceEndpoint::State::off);
}

TEST_CASE ("headphones placed nowhere hear nothing, and the split is not made", "[engine][roles]")
{
    ScopedJuce scoped;
    ToneFile tone;
    RoleHarness r;
    r.h.loadAndPlay (0, tone.get());
    r.h.engine.getMixer().setCueMix (1.0f);     // the master in the headphones
    r.h.engine.setOutputMode (OutputMode::splitStereo);

    r.h.engine.setHeadphonesPlace (Place::none);
    CHECK_FALSE (r.h.engine.hasCueOutput());

    // Stereo master on 1 and 2, not the split's mono master and cue.
    CHECK (r.render (0) > 0.1f);
    CHECK (r.render (1) > 0.1f);
    CHECK (r.render (2, 1) == 0.0f);
    CHECK (r.render (3, 1) == 0.0f);
}

TEST_CASE ("the booth on a pair of the master device is the master at its own level", "[engine][roles]")
{
    ScopedJuce scoped;
    ToneFile tone;
    RoleHarness r;
    r.h.loadAndPlay (0, tone.get());

    REQUIRE (r.h.engine.setBoothPlace (Place::masterDevice, 4).isEmpty());
    r.h.engine.setBoothLevel (0.5f);

    r.render (0, 40);
    const auto& master = r.storage[0];
    const auto& booth = r.storage[4];

    float worst = 0.0f;

    for (size_t i = 0; i < master.size(); ++i)
        worst = juce::jmax (worst, std::abs (booth[i] - 0.5f * master[i]));

    CHECK (RoleHarness::peakOf (master) > 0.1f);
    CHECK (worst < 1.0e-6f);
    CHECK (RoleHarness::peakOf (r.storage[5]) > 0.05f);
}

TEST_CASE ("the booth is delayed by what it is asked to be, to the sample", "[engine][roles]")
{
    ScopedJuce scoped;
    ToneFile tone;
    RoleHarness r;
    r.h.loadAndPlay (0, tone.get());

    r.h.engine.setBoothPlace (Place::masterDevice, 4);
    r.h.engine.setBoothDelay (0.010);      // 480 samples

    // Two blocks in a row, so the delayed booth can be lined up with the
    // master across the boundary.
    r.render (0, 40);
    std::vector<float> master (r.storage[0]), booth (r.storage[4]);
    r.render (0, 1);
    master.insert (master.end(), r.storage[0].begin(), r.storage[0].end());
    booth.insert (booth.end(), r.storage[4].begin(), r.storage[4].end());

    float worst = 0.0f;

    for (size_t i = 480; i < master.size(); ++i)
        worst = juce::jmax (worst, std::abs (booth[i] - master[i - 480]));

    CHECK (worst < 1.0e-6f);
}

TEST_CASE ("the booth leaves a pair the headphones have alone", "[engine][roles]")
{
    ScopedJuce scoped;
    ToneFile tone;
    RoleHarness r;
    auto& deck = r.h.engine.getDeck (0);
    REQUIRE (deck.loadFile (tone.get()));
    r.h.engine.getMixer().setCueGain (1.0f);
    r.h.engine.getMixer().setCueMix (0.0f);
    deck.startPreview (0.5);

    // The headphones are on 3 and 4 of this device, and the booth asks for
    // them too: the headphones keep them, and hear the preview, not the room.
    r.h.engine.setBoothPlace (Place::masterDevice, 2);
    CHECK (r.render (2) > 0.1f);

    // With the master silent, the booth would have put silence there.
    CHECK (r.render (0, 1) == 0.0f);
}

TEST_CASE ("the booth on a device of its own plays the master", "[engine][roles]")
{
    ScopedJuce scoped;
    ToneFile tone;
    RoleHarness r;
    r.devices.plugIn ("Booth monitor");
    r.h.loadAndPlay (0, tone.get());

    REQUIRE (r.h.engine.setBoothPlace (Place::ownDevice, 2, fake ("Booth monitor")).isEmpty());

    r.render (0, 40);
    CHECK (r.played ("Booth monitor", 0) > 0.1f);
    CHECK (r.played ("Booth monitor", 1) > 0.1f);

    // And nothing on this device's spare pairs.
    CHECK (RoleHarness::peakOf (r.storage[4]) == 0.0f);
}

TEST_CASE ("unplugging the headphones' device changes nothing the room hears", "[engine][roles]")
{
    ScopedJuce scoped;
    ToneFile tone;

    // The same track on two engines, one with headphones on a device of
    // their own that is unplugged halfway: the master is the same to the
    // sample throughout.
    RoleHarness withHeadset, without;
    withHeadset.devices.plugIn ("Headset");
    withHeadset.h.loadAndPlay (0, tone.get());
    without.h.loadAndPlay (0, tone.get());
    withHeadset.h.engine.getMixer().setCueMix (1.0f);
    REQUIRE (withHeadset.h.engine.setHeadphonesPlace (Place::ownDevice, fake ("Headset")).isEmpty());

    float worst = 0.0f;

    for (int block = 0; block < 60; ++block)
    {
        if (block == 30)
        {
            // The clock is read after the last callback, which stamps the
            // real time: read before the loop, a slow machine's first thirty
            // blocks would leave the device less than a second silent.
            withHeadset.devices.unplug ("Headset");
            withHeadset.h.engine.checkEndpoints (opendj::DriftRing<>::now() + DeviceEndpoint::silenceBeforeLost + 0.1);
        }

        // After the unplug the fake is gone and no longer ticks.
        withHeadset.render (0, 1);
        without.render (0, 1);

        for (size_t i = 0; i < (size_t) blockSize; ++i)
            worst = juce::jmax (worst, std::abs (withHeadset.storage[0][i] - without.storage[0][i]));
    }

    CHECK (withHeadset.h.engine.getHeadphonesEndpoint().getState() == DeviceEndpoint::State::lost);
    CHECK_FALSE (withHeadset.h.engine.hasCueOutput());
    CHECK (RoleHarness::peakOf (without.storage[0]) > 0.1f);
    CHECK (worst == 0.0f);
}

TEST_CASE ("a mic on a device of its own is heard, and the master device's inputs are not", "[engine][roles]")
{
    ScopedJuce scoped;
    RoleHarness r;
    r.devices.plugInMic ("USB mic", 1);

    auto& mic = r.h.engine.getMic();
    mic.setEnabled (true);

    // On the master device it hears the master device's input.
    std::vector<float> input ((size_t) blockSize);
    CHECK (r.h.renderWithInput (0, input, 0.8f) > 0.7f);

    // On its own device it hears that device's tone, and not the master's input.
    REQUIRE (r.h.engine.setMicPlace (Place::ownDevice, fake ("USB mic")).isEmpty());
    const float* inputs[] = { input.data() };

    for (int block = 0; block < 60; ++block)
    {
        std::fill (input.begin(), input.end(), 0.8f);
        r.devices.tickAll();
        r.h.engine.renderNextBlock (r.outputs.data(), (int) r.outputs.size(), blockSize, inputs, 1);
    }

    // The tone, a sine at 0.5 that the 0.8 under it would have lifted far
    // past: what is there swings both ways, about the same distance.
    float highest = -1.0f, lowest = 1.0f;

    for (auto v : r.storage[0])
    {
        highest = juce::jmax (highest, v);
        lowest = juce::jmin (lowest, v);
    }

    CHECK (highest > 0.4f);
    CHECK (lowest < -0.4f);
    CHECK (highest < 0.6f);
}

TEST_CASE ("an aux on a device of its own keeps its sides apart", "[engine][roles]")
{
    ScopedJuce scoped;
    RoleHarness r;
    r.devices.plugInMic ("Line in", 2);

    r.h.engine.getAux().setEnabled (true);
    REQUIRE (r.h.engine.setAuxPlace (Place::ownDevice, fake ("Line in")).isEmpty());

    r.render (0, 60);
    CHECK (std::abs (RoleHarness::peakOf (r.storage[0]) - FakeAudioDevice::levelOfInput (0)) < 0.02f);
    CHECK (std::abs (RoleHarness::peakOf (r.storage[1]) - FakeAudioDevice::levelOfInput (1)) < 0.02f);

    // And it is kept out of the headphones, as the mic is.
    CHECK (RoleHarness::peakOf (r.storage[2]) == 0.0f);
}

TEST_CASE ("a mic placed nowhere hears nothing", "[engine][roles]")
{
    ScopedJuce scoped;
    RoleHarness r;

    r.h.engine.getMic().setEnabled (true);
    r.h.engine.setMicPlace (Place::none);

    std::vector<float> input ((size_t) blockSize);
    CHECK (r.h.renderWithInput (0, input, 0.8f) == 0.0f);
}

TEST_CASE ("a mic whose own device is missing hears nothing, not the master device", "[engine][roles]")
{
    ScopedJuce scoped;
    RoleHarness r;

    r.h.engine.getMic().setEnabled (true);
    const auto error = r.h.engine.setMicPlace (Place::ownDevice, fake ("USB mic"));
    CHECK (error.contains ("not connected"));
    CHECK (r.h.engine.getMicEndpoint().getState() == DeviceEndpoint::State::failed);

    std::vector<float> input ((size_t) blockSize);
    CHECK (r.h.renderWithInput (0, input, 0.8f) == 0.0f);
}
