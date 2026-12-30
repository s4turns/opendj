/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <memory>
#include <vector>

namespace opendj::appcapture
{

/*  Hearing another application as an input (#66): a browser tab on the aux,
    say. Each system has its own way in:

      - macOS 14.4 and later: a Core Audio process tap on the app and the
        helpers it is responsible for, read through a private aggregate
        device. The first time, macOS asks whether OpenDJ may record system
        audio.
      - Windows 10 2004 and later: WASAPI process loopback of the app's whole
        process tree, since a browser plays from a child process.
      - Linux: PipeWire's JACK ports, the app's outputs connected to an input
        of OpenDJ's own.

    Whatever the way, it is opened as a juce::AudioIODevice with two inputs,
    so the endpoint that carries a device of its own carries an app the same
    way, with its clock and its drift.

    An app is chosen by an id that outlives the process, so that a browser
    closed and opened again is heard again: a bundle id on macOS, the program
    file's name on Windows, the JACK client name on Linux. An app that is not
    running opens anyway, silent, and is heard as soon as it plays. */

/** What a choice of an app is called where a device type's name would be. */
juce::String getTypeName();

/** The id that means every other app on the system, OpenDJ left out. */
juce::String getEverythingId();

struct App
{
    juce::String id, name;
    bool playing = false;
};

/** Whether this system can hear an app, and if not, why, in a sentence. */
bool isSupported();
juce::String whyNotSupported();

/** The apps that have sound open now, those playing first, then by name.
    Not on the audio thread: it asks the system about every process. */
std::vector<App> listApps();

/** What to call the app with this id, running or not. */
juce::String displayNameOf (const juce::String& appId);

/** A device that hears the app with this id. Opening it does the work, and
    says why it could not. */
std::unique_ptr<juce::AudioIODevice> createDevice (const juce::String& appId, const juce::String& displayName);

//==============================================================================
// The parts that need no system, kept apart so every platform's tests run them.

/** A process with sound open, and the app it belongs to. */
struct ProcessInfo
{
    int pid = 0;
    juce::String ownerId, ownerName;    // empty when it belongs to no app
    bool playing = false;
};

/** One entry per app, OpenDJ itself and processes of no app left out. */
std::vector<App> groupByOwner (const std::vector<ProcessInfo>& processes, const juce::String& ownId);

/** On Windows a browser is a tree of processes with one program file. This
    walks up from a process while the parent runs the same program, and gives
    the top: the process whose tree is captured. */
struct ProcessEntry
{
    int pid = 0, parentPid = 0;
    juce::String exeName;
};

int rootOfSameProgram (int pid, const std::vector<ProcessEntry>& processes);

/** On Linux an app's sound is a set of JACK output ports named after it.
    This says which client each port belongs to, leaving out devices,
    monitors and OpenDJ's own: the client named ownClient and any named
    after it with a space, "OpenDJ aux" after "OpenDJ". */
struct PortInfo
{
    juce::String name;          // "client:port"
    bool physical = false;
};

std::vector<App> groupPorts (const std::vector<PortInfo>& outputPorts, const juce::String& ownClient);

/** The ports of one client, left before right where they say which they are. */
juce::StringArray portsOfClient (const std::vector<PortInfo>& outputPorts, const juce::String& client);

//==============================================================================

/** Where each platform's capture hands over what it heard. */
class Sink
{
public:
    virtual ~Sink() = default;
    virtual void deliver (const float* const* stereo, int numSamples) noexcept = 0;
};

/** One platform's way in. Opened once, started and stopped, then destroyed. */
class Backend
{
public:
    virtual ~Backend() = default;

    /** The rates it can deliver at, when it has a choice; empty when it
        delivers at whatever the system mixes at. */
    virtual juce::Array<double> availableRates() const { return {}; }

    /** Gets ready to hear, and says the rate and the block it will deliver
        at, or why it cannot. The rate comes in as the one asked for. */
    virtual juce::String open (double& sampleRate, int& blockSize) = 0;

    /** From now on calls the sink from the system's audio thread. */
    virtual void start (Sink& sink) = 0;

    /** Returns when the sink will not be called again. */
    virtual void stop() = 0;
};

/** A Backend dressed as a two-input juce::AudioIODevice. */
class CaptureDevice final : public juce::AudioIODevice,
                            private Sink
{
public:
    CaptureDevice (const juce::String& displayName, std::unique_ptr<Backend> backend);
    ~CaptureDevice() override;

    juce::StringArray getOutputChannelNames() override { return {}; }
    juce::StringArray getInputChannelNames() override { return { "Left", "Right" }; }
    juce::Array<double> getAvailableSampleRates() override;
    juce::Array<int> getAvailableBufferSizes() override;
    int getDefaultBufferSize() override { return blockSize; }

    juce::String open (const juce::BigInteger& inputChannels, const juce::BigInteger& outputChannels,
                       double sampleRate, int bufferSizeSamples) override;
    void close() override;
    bool isOpen() override { return opened; }
    void start (juce::AudioIODeviceCallback* callback) override;
    void stop() override;
    bool isPlaying() override { return current.load() != nullptr; }
    juce::String getLastError() override { return lastError; }

    int getCurrentBufferSizeSamples() override { return blockSize; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return {}; }
    juce::BigInteger getActiveInputChannels() const override { return active; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }

private:
    void deliver (const float* const* stereo, int numSamples) noexcept override;

    std::unique_ptr<Backend> backend;
    std::atomic<juce::AudioIODeviceCallback*> current { nullptr };
    juce::BigInteger active;
    juce::String lastError;
    double rate = 48000.0;
    int blockSize = 512;
    bool opened = false, started = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CaptureDevice)
};

} // namespace opendj::appcapture
