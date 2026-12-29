/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include "core/DeviceEndpoint.h"
#include "core/MicInput.h"
#include "core/Mixer.h"
#include "core/OutputRouter.h"
#include "core/Sampler.h"
#include "core/SetRecorder.h"
#include "core/TimecodeInput.h"
#include "light/LightSettings.h"
#include "stream/IcecastConnection.h"
#include "stream/RtmpConnection.h"
#include "ui/WaveformMath.h"

#include <array>

namespace opendj
{

/** Where one of the roles in Audio setup is (#66), and which device and
    channels it has when it has a device of its own. */
struct AudioRoleSettings
{
    DevicePlace place = DevicePlace::masterDevice;
    juce::String typeName, deviceName;
    int firstChannel = 0;

    DeviceEndpoint::Choice getChoice() const { return { typeName, deviceName, firstChannel }; }

    void setChoice (const DeviceEndpoint::Choice& choice)
    {
        typeName = choice.typeName;
        deviceName = choice.deviceName;
        firstChannel = choice.firstChannel;
    }
};

/** Everything worth finding the way it was left.

    Kept as plain data with no reference to a running engine, for two reasons.
    It can be read and written without a sound card, which is what lets it be
    tested at all. And the rules about what is restored live in one place rather
    than being spread across whatever happened to call a setter at startup.

    Deliberately not stored: deck contents, deck positions, and the channel
    faders. A DJ application that reopens playing where it crashed, or with a
    fader somewhere the user cannot see, is worse than one that starts quiet.
*/
struct SessionState
{
    float masterGain = 0.8f;
    float cueGain = 0.7f;
    float cueMix = 0.0f;
    Mixer::CrossfaderCurve crossfaderCurve = Mixer::CrossfaderCurve::constantPower;

    std::array<Mixer::CrossfaderAssign, Mixer::numChannels> crossfaderAssigns
    {
        Mixer::CrossfaderAssign::a,
        Mixer::CrossfaderAssign::b,
        Mixer::CrossfaderAssign::thru,
        Mixer::CrossfaderAssign::thru
    };

    /** How far each tempo fader travels, as a percentage either side of zero. */
    std::array<double, Mixer::numChannels> tempoRanges { 8.0, 8.0, 8.0, 8.0 };

    /** Whether each deck snaps cues and loops to the beat grid. */
    std::array<bool, Mixer::numChannels> quantize {};

    /** Which deck is on screen on each side. */
    std::array<int, 2> visibleDecks { 0, 1 };

    /** How much of a track the scrolling waveforms show either side of the
        playhead. One number for every deck: two waveforms side by side are
        there to be compared, and two scales make that harder. */
    double waveformZoomSeconds = waveform::defaultZoomSeconds;

    /** Keys shown as Camelot numbers, 8A, rather than as notes, Am. */
    bool camelotKeys = false;

    /** Tracks levelled by their measured loudness. Off to begin with, since it
        changes how every track in an existing set sounds. */
    bool autoGain = false;

    /** In the Ableton Link session. Off to begin with: nothing should be on the
        network without having been asked to be. */
    bool link = false;

    /** The lights: what they are, where they are, and whether they are on. */
    LightSettings lights;

    /** Where the master and cue busses go. Separate pairs by default: a split
        turns the master mono and puts it in one speaker, which nobody should
        get without having asked for it. */
    OutputMode outputMode = OutputMode::separatePairs;

    /** Where the headphones, the booth, the mic and the aux are (#66). The
        headphones, mic and aux start on the master device, which is how they
        always were; the booth starts off. A device that is missing when the
        application starts is kept as the choice and waited for: its role is
        silent until it arrives, and nobody is shown an error over it. */
    AudioRoleSettings headphones, mic, aux;
    AudioRoleSettings booth { DevicePlace::none, {}, {}, 0 };

    /** The booth's pair when it is on the master device, its first channel
        from the third output on, and its level and delay; and the headphones'
        delay. */
    int boothMasterFirstChannel = 2;
    float boothLevel = 1.0f;
    double boothDelaySeconds = 0.0;
    double headphonesDelaySeconds = 0.0;

    float samplerGain = 0.8f;
    bool samplerCue = false;

    /** The file behind each pad, so a set of sounds survives a restart. Empty
        means the pad was empty, or its file has since moved. */
    std::array<juce::String, Sampler::numSlots> samplerFiles {};
    std::array<bool, Sampler::numSlots> samplerLooping {};
    std::array<float, Sampler::numSlots> samplerGains = filled (1.0f);

    /** Whether each pad follows the music's tempo, and the tempo of its
        sound: kept because a tempo set by hand, or taken from the deck a
        sample was recorded from, cannot be found again from the file. 0 is
        unknown. */
    std::array<bool, Sampler::numSlots> samplerSync {};
    std::array<double, Sampler::numSlots> samplerBpms {};

    /** The bank on the pads. */
    int samplerBank = 0;

    template <typename T>
    static std::array<T, Sampler::numSlots> filled (T value)
    {
        std::array<T, Sampler::numSlots> values;
        values.fill (value);
        return values;
    }

    /** One master effect unit: which effect it holds, and the wet level and
        parameters of every effect it can hold, so each comes back as left. */
    struct MasterFxSlotState
    {
        MasterEffects::Type type = MasterEffects::Type::echo;
        std::array<float, MasterEffects::numTypes> wet {};
        std::array<std::array<float, MasterEffects::numParams>, MasterEffects::numTypes> params {};

        /** The plugin in the slot, as `PluginDescription::createIdentifierString`
            names it, its own saved state in base64, and which of its
            parameters the two knobs drive. Empty for no plugin. The plugin is
            loaded by whoever owns a PluginHost, not by applyTo. */
        juce::String pluginId, pluginName, pluginState;
        std::array<int, MasterEffects::numParams> pluginParamIndex { 0, 1 };
    };

    /** The master effects as a fresh installation has them. */
    static std::array<MasterFxSlotState, MasterEffects::numSlots> defaultMasterFx();

    /** The master effect units. Whether each is on is deliberately not kept,
        for the same reason the faders are not: a set should never open with an
        effect running that nobody can see was left on. */
    std::array<MasterFxSlotState, MasterEffects::numSlots> masterFx = defaultMasterFx();

    /** Where to look for VST3 plugins. When empty, no plugins are scanned. */
    juce::String vstPluginDirectory;

    /** Where tracks fetched from the Internet Archive are kept. Empty for the
        usual place, in the music folder. */
    juce::String archiveFolder;

    /** The mic's level, talkover and where it is heard. Whether it is on is
        deliberately not kept: an open mic in front of the speakers howls, and
        nobody should get that from opening the application. */
    float micGain = 1.0f;
    bool micTalkover = false;
    MicInput::Routing micRouting = MicInput::Routing::everywhere;
    int micInputPair = 0;

    /** The aux line's level, where it is heard, and which pair of inputs it
        reads. Not whether it is on, for the same reason as the mic: a line
        nobody remembers leaving open should not reach the room. */
    float auxGain = 1.0f;
    MicInput::Routing auxRouting = MicInput::Routing::everywhere;
    int auxInputPair = 1;

    /** The turntable for each deck: which inputs, which speed, and the record
        as calibration found it. Whether a deck follows its record is not kept,
        for much the same reason as the mic: a deck that ignores Play because of
        a turntable left on last night looks broken. */
    struct Turntable
    {
        int inputPair = 0;
        TimecodeRpm rpm = TimecodeRpm::thirtyThree;
        double carrierAt33 = 1000.0;
        TimecodeDirection direction = TimecodeDirection::clockwise;
        float gateLevel = TimecodeSettings{}.gateLevel;
    };

    std::array<Turntable, Mixer::numChannels> turntables {{ { 0 }, { 1 }, { 2 }, { 3 } }};

    /** What the record button writes, and where. WAV by default, because a
        recording is a master to work from later rather than something to
        send, and because changing what an existing installation records to
        is not a decision to make on somebody's behalf. */
    RecordingSettings recording;

    /** The broadcast server, password included. Kept in clear text, which the
        dialog says out loud: it is what every DJ application does, and telling
        somebody is better than quietly deciding for them. */
    BroadcastSettings broadcast;

    /** The RTMP target, stream key included, kept the same way as
        `broadcast`'s password: in clear text, said out loud by the dialog. */
    RtmpSettings rtmp;

    /** The window, so it opens where it was left rather than in the middle of
        whichever monitor the system picks. Empty until one has been saved. */
    juce::String windowBounds;

    //==========================================================================

    /** Reads the mixer and the sampler. Does not touch the file. The output
        mode belongs to the engine rather than either of them, so it is set by
        whoever owns this. */
    void captureFrom (const Mixer& mixer, const Sampler& sampler);

    /** Writes this state onto a mixer and a sampler. Sampler slots are named
        rather than loaded here, since loading decodes a file and this must stay
        usable from a test with no audio files in reach. */
    void applyTo (Mixer& mixer, Sampler& sampler) const;

    /** Reads the mic's level, talkover and routing, never whether it is on. */
    void captureFrom (const MicInput& mic);

    /** Writes them back and leaves the mic off. */
    void applyTo (MicInput& mic) const;

    /** The same for the aux line: level, routing and input pair, never on. */
    void captureAuxFrom (const MicInput& aux);
    void applyAuxTo (MicInput& aux) const;

    /** The same for a deck's turntable. */
    void captureTurntableFrom (int deck, const TimecodeInput& turntable);
    void applyTurntableTo (int deck, TimecodeInput& turntable) const;

    /** Round trips through JSON. Anything missing keeps its default, so a file
        written by an older build still loads and only the new settings start
        fresh. */
    juce::var toVar() const;
    static SessionState fromVar (const juce::var& source);

    /** Where the settings live: beside the library, in `~/.config/OpenDJ` on
        Linux and the equivalent on Windows. */
    static juce::File defaultFile();

    /** True on success. A failure here is worth reporting but never worth
        stopping for: a session that cannot save its settings still mixes. */
    bool writeTo (const juce::File& file) const;
    static SessionState readFrom (const juce::File& file);
};

} // namespace opendj
