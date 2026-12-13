/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "light/DmxOutput.h"
#include "light/LightShow.h"
#include "light/Os2l.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <future>
#include <memory>
#include <mutex>
#include <vector>

namespace opendj
{

/** How loud the bass, the middle and the top of the master are. */
class LightLevels
{
public:
    void prepare (double sampleRate) noexcept;

    /** Audio thread. */
    void write (const juce::AudioBuffer<float>& master, int numSamples) noexcept;

    /** The loudest of each since it was last asked, from 0 to 1 of the loudest
        it has been lately, falling away over a third of a second. One thread. */
    std::array<float, 3> take (double seconds) noexcept;

private:
    std::atomic<float> lowAmount { 0.02f }, highAmount { 0.25f };
    float lowState = 0.0f, highState = 0.0f;
    std::array<std::atomic<float>, 3> peaks {};

    std::array<float, 3> loudest {}, shown {};
};

/** Everything that tells lights what to do: the DMX sent from here, and the
    connection to lighting software. Off, and not on the network, until asked. */
class LightController final : private juce::Thread
{
public:
    /** The position is asked for on other threads, with how many seconds ahead
        of the music it is wanted. */
    explicit LightController (std::function<BeatPosition (double)> findPosition);
    ~LightController() override;

    /** Message thread. Starts and stops what has to be. */
    void apply (const LightSettings& newSettings);
    LightSettings getSettings() const;

    /** Message thread. Puts the lights out and stops everything. */
    void stop();

    //==========================================================================
    // Any thread but the audio thread
    //==========================================================================

    void setBrightness (float brightness);
    void setProgram (LightProgram program);

    /** Never kept: lights that stay out are lights that seem broken. */
    void setBlackout (bool shouldBeOut) noexcept { blackout.store (shouldBeOut, std::memory_order_relaxed); }
    bool isBlackout() const noexcept { return blackout.load (std::memory_order_relaxed); }

    /** One of the eight buttons of the lighting software. */
    void pressButton (int button, bool down);

    /** One of eight commands with a value, for lighting software that has been
        told what they mean. */
    void sendCommand (int command, float value);

    bool isButtonLit (int button) const;

    bool isOs2lConnected() const;
    juce::String getOs2lStatus() const;

    bool isDmxConnected() const noexcept { return dmxConnected.load (std::memory_order_relaxed); }
    juce::String getDmxStatus() const;

    /** What each light is showing. */
    std::vector<LightColour> getShown() const;

    //==========================================================================
    // Audio thread
    //==========================================================================

    void prepare (double sampleRate) noexcept { levels.prepare (sampleRate); }

    void writeAudio (const juce::AudioBuffer<float>& master, int numSamples) noexcept
    {
        if (listening.load (std::memory_order_relaxed))
            levels.write (master, numSamples);
    }

private:
    void run() override;
    void setDmxStatus (const juce::String& text);

    const std::function<BeatPosition (double)> findPosition;

    mutable std::mutex mutex;
    LightSettings settings;
    int outputVersion = 0;              // counts up when the output has to be opened again
    juce::String dmxStatus;
    std::vector<LightColour> shown;
    std::unique_ptr<Os2lClient> client;

    /** Lets go of a connection without waiting for it, since one that is still
        looking up a name cannot be hurried. */
    void retire (std::unique_ptr<Os2lClient> old);
    std::vector<std::future<void>> retired;     // message thread

    std::atomic<bool> dmxConnected { false };
    std::atomic<bool> blackout { false };
    std::atomic<bool> listening { false };
    LightLevels levels;
};

} // namespace opendj
