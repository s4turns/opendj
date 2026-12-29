/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "app/Settings.h"

using Catch::Matchers::WithinAbs;
using opendj::MasterEffects;
using opendj::MicInput;
using opendj::RecordingFormat;
using opendj::Mixer;
using opendj::Sampler;
using opendj::SessionState;

namespace
{
    /** A state with nothing left at its default, so a field the round trip
        drops shows up as a failure rather than passing by coincidence. */
    SessionState populated()
    {
        SessionState state;

        state.masterGain = 0.63f;
        state.cueGain = 0.41f;
        state.cueMix = 0.75f;
        state.crossfaderCurve = Mixer::CrossfaderCurve::sharpCut;

        state.crossfaderAssigns = { Mixer::CrossfaderAssign::thru,
                                    Mixer::CrossfaderAssign::a,
                                    Mixer::CrossfaderAssign::b,
                                    Mixer::CrossfaderAssign::a };

        state.tempoRanges = { 16.0, 50.0, 6.0, 100.0 };
        state.quantize = { true, false, true, false };
        state.visibleDecks = { 2, 3 };
        state.waveformZoomSeconds = 8.0;
        state.camelotKeys = true;
        state.autoGain = true;
        state.link = true;

        state.lights.os2l = true;
        state.lights.os2lAddress = "lights.local";
        state.lights.buttons[4] = "strobe";
        state.lights.dmx = true;
        state.lights.connection = opendj::DmxConnection::sAcn;
        state.lights.address = "2.0.0.10";
        state.lights.universe = 9;
        state.lights.serialPort = "/dev/cu.usbserial-1";
        state.lights.fixtures = { { "Left", 1, "DRGB" }, { "Right", 5, "RGBW" } };
        state.lights.program = opendj::LightProgram::chase;
        state.turntables[1] = { 3, opendj::TimecodeRpm::fortyFive, 1300.0, opendj::TimecodeDirection::anticlockwise, 0.02f };
        state.lights.brightness = 0.35f;
        state.lights.leadMs = 40.0;
        state.lights.sourceId = "00112233445566778899aabbccddeeff";

        state.samplerGain = 0.55f;
        state.samplerCue = true;
        state.windowBounds = "100 120 1600 900";

        state.micGain = 1.4f;
        state.micTalkover = true;
        state.micRouting = MicInput::Routing::recordingOnly;
        state.micInputPair = 2;
        state.auxGain = 0.6f;
        state.auxRouting = MicInput::Routing::recordingOnly;
        state.auxInputPair = 3;

        state.headphones = { opendj::DevicePlace::ownDevice, "CoreAudio", "MacBook Pro Speakers", 0 };
        state.booth = { opendj::DevicePlace::masterDevice, {}, {}, 0 };
        state.mic = { opendj::DevicePlace::ownDevice, "CoreAudio", "USB mic", 1 };
        state.aux = { opendj::DevicePlace::none, {}, {}, 0 };
        state.boothMasterFirstChannel = 4;
        state.boothLevel = 0.7f;
        state.boothDelaySeconds = 0.012;
        state.headphonesDelaySeconds = 0.004;

        state.recording.format = RecordingFormat::flac;
        state.recording.mp3Bitrate = 192;
        state.recording.folder = "/music/sets";
        state.vstPluginDirectory = "/music/vst3";

        state.rtmp.server = "rtmp://live.twitch.tv/app";
        state.rtmp.streamKey = "live_123_abc";
        state.rtmp.streamTitle = "Friday set";
        state.rtmp.videoWidth = 1920;
        state.rtmp.videoHeight = 1080;
        state.rtmp.videoBitrateKbps = 4500;
        state.rtmp.audioBitrateKbps = 128;
        state.rtmp.fps = 25;

        state.masterFx[0].type = MasterEffects::Type::filter;
        state.masterFx[1].type = MasterEffects::Type::plugin;
        state.masterFx[1].pluginId = "VST3-Room-1a2b3c4d-5e6f7a8b";
        state.masterFx[1].pluginName = "Room";
        state.masterFx[1].pluginState = juce::MemoryBlock ("opaque state", 12).toBase64Encoding();
        state.masterFx[1].pluginParamIndex = { 7, 3 };

        for (size_t fx = 0; fx < MasterEffects::numSlots; ++fx)
            for (size_t t = 0; t < MasterEffects::numTypes; ++t)
            {
                state.masterFx[fx].wet[t] = 0.11f + 0.03f * (float) (fx * MasterEffects::numTypes + t);

                for (size_t p = 0; p < MasterEffects::numParams; ++p)
                    state.masterFx[fx].params[t][p] = 0.07f + 0.02f * (float) (fx * MasterEffects::numTypes * 2 + t * 2 + p);
            }

        for (int slot = 0; slot < Sampler::numSlots; ++slot)
        {
            state.samplerFiles[(size_t) slot] = "/music/stab" + juce::String (slot) + ".wav";
            state.samplerLooping[(size_t) slot] = slot % 2 == 0;
            state.samplerGains[(size_t) slot] = 0.2f + 0.05f * (float) slot;
            state.samplerSync[(size_t) slot] = slot % 3 == 0;
            state.samplerBpms[(size_t) slot] = slot % 4 == 0 ? 120.0 + slot : 0.0;
        }

        state.samplerBank = 2;

        return state;
    }

    void requireSame (const SessionState& a, const SessionState& b)
    {
        REQUIRE_THAT (a.masterGain, WithinAbs (b.masterGain, 1.0e-4f));
        REQUIRE_THAT (a.cueGain, WithinAbs (b.cueGain, 1.0e-4f));
        REQUIRE_THAT (a.cueMix, WithinAbs (b.cueMix, 1.0e-4f));
        REQUIRE (a.crossfaderCurve == b.crossfaderCurve);
        REQUIRE (a.crossfaderAssigns == b.crossfaderAssigns);
        REQUIRE (a.tempoRanges == b.tempoRanges);
        REQUIRE (a.quantize == b.quantize);
        REQUIRE (a.visibleDecks == b.visibleDecks);
        REQUIRE_THAT (a.waveformZoomSeconds, WithinAbs (b.waveformZoomSeconds, 1.0e-9));
        REQUIRE (a.camelotKeys == b.camelotKeys);
        REQUIRE (a.autoGain == b.autoGain);
        REQUIRE (a.link == b.link);

        REQUIRE (a.lights.os2l == b.lights.os2l);

        for (size_t c = 0; c < a.turntables.size(); ++c)
        {
            REQUIRE (a.turntables[c].inputPair == b.turntables[c].inputPair);
            REQUIRE (a.turntables[c].rpm == b.turntables[c].rpm);
            REQUIRE_THAT (a.turntables[c].carrierAt33, WithinAbs (b.turntables[c].carrierAt33, 1.0e-9));
            REQUIRE (a.turntables[c].direction == b.turntables[c].direction);
            REQUIRE_THAT (a.turntables[c].gateLevel, WithinAbs (b.turntables[c].gateLevel, 1.0e-6f));
        }
        REQUIRE (a.lights.os2lAddress == b.lights.os2lAddress);
        REQUIRE (a.lights.buttons == b.lights.buttons);
        REQUIRE (a.lights.dmx == b.lights.dmx);
        REQUIRE (a.lights.connection == b.lights.connection);
        REQUIRE (a.lights.address == b.lights.address);
        REQUIRE (a.lights.universe == b.lights.universe);
        REQUIRE (a.lights.serialPort == b.lights.serialPort);
        REQUIRE (a.lights.fixtures == b.lights.fixtures);
        REQUIRE (a.lights.program == b.lights.program);
        REQUIRE_THAT (a.lights.brightness, WithinAbs (b.lights.brightness, 1.0e-4f));
        REQUIRE_THAT (a.lights.leadMs, WithinAbs (b.lights.leadMs, 1.0e-9));
        REQUIRE (a.lights.sourceId == b.lights.sourceId);
        REQUIRE_THAT (a.samplerGain, WithinAbs (b.samplerGain, 1.0e-4f));
        REQUIRE (a.samplerCue == b.samplerCue);
        REQUIRE (a.samplerFiles == b.samplerFiles);
        REQUIRE (a.samplerLooping == b.samplerLooping);
        REQUIRE (a.windowBounds == b.windowBounds);
        REQUIRE_THAT (a.micGain, WithinAbs (b.micGain, 1.0e-4f));
        REQUIRE (a.micTalkover == b.micTalkover);
        REQUIRE (a.micRouting == b.micRouting);
        REQUIRE (a.micInputPair == b.micInputPair);
        REQUIRE_THAT (a.auxGain, WithinAbs (b.auxGain, 1.0e-4f));
        REQUIRE (a.auxRouting == b.auxRouting);
        REQUIRE (a.auxInputPair == b.auxInputPair);

        for (auto [x, y] : { std::pair { &a.headphones, &b.headphones }, std::pair { &a.booth, &b.booth },
                             std::pair { &a.mic, &b.mic }, std::pair { &a.aux, &b.aux } })
        {
            REQUIRE (x->place == y->place);
            REQUIRE (x->typeName == y->typeName);
            REQUIRE (x->deviceName == y->deviceName);
            REQUIRE (x->firstChannel == y->firstChannel);
        }

        REQUIRE (a.boothMasterFirstChannel == b.boothMasterFirstChannel);
        REQUIRE_THAT (a.boothLevel, WithinAbs (b.boothLevel, 1.0e-6));
        REQUIRE_THAT (a.boothDelaySeconds, WithinAbs (b.boothDelaySeconds, 1.0e-9));
        REQUIRE_THAT (a.headphonesDelaySeconds, WithinAbs (b.headphonesDelaySeconds, 1.0e-9));

        REQUIRE (a.recording.format == b.recording.format);
        REQUIRE (a.recording.mp3Bitrate == b.recording.mp3Bitrate);
        REQUIRE (a.recording.folder == b.recording.folder);
        REQUIRE (a.vstPluginDirectory == b.vstPluginDirectory);

        REQUIRE (a.rtmp.server == b.rtmp.server);
        REQUIRE (a.rtmp.streamKey == b.rtmp.streamKey);
        REQUIRE (a.rtmp.streamTitle == b.rtmp.streamTitle);
        REQUIRE (a.rtmp.videoWidth == b.rtmp.videoWidth);
        REQUIRE (a.rtmp.videoHeight == b.rtmp.videoHeight);
        REQUIRE (a.rtmp.videoBitrateKbps == b.rtmp.videoBitrateKbps);
        REQUIRE (a.rtmp.audioBitrateKbps == b.rtmp.audioBitrateKbps);
        REQUIRE (a.rtmp.fps == b.rtmp.fps);

        // Never saved: it is decided at the moment of going live from
        // whether the visuals are running, and a stale yes would put a
        // black picture on a stream started with them off.
        REQUIRE_FALSE (a.rtmp.liveVideo);

        for (size_t slot = 0; slot < Sampler::numSlots; ++slot)
        {
            REQUIRE_THAT (a.samplerGains[slot], WithinAbs (b.samplerGains[slot], 1.0e-4f));
            REQUIRE (a.samplerSync[slot] == b.samplerSync[slot]);
            REQUIRE_THAT (a.samplerBpms[slot], WithinAbs (b.samplerBpms[slot], 1.0e-9));
        }

        REQUIRE (a.samplerBank == b.samplerBank);

        for (size_t fx = 0; fx < MasterEffects::numSlots; ++fx)
        {
            REQUIRE (a.masterFx[fx].type == b.masterFx[fx].type);
            REQUIRE (a.masterFx[fx].pluginId == b.masterFx[fx].pluginId);
            REQUIRE (a.masterFx[fx].pluginName == b.masterFx[fx].pluginName);
            REQUIRE (a.masterFx[fx].pluginState == b.masterFx[fx].pluginState);
            REQUIRE (a.masterFx[fx].pluginParamIndex == b.masterFx[fx].pluginParamIndex);

            for (size_t t = 0; t < MasterEffects::numTypes; ++t)
            {
                REQUIRE_THAT (a.masterFx[fx].wet[t], WithinAbs (b.masterFx[fx].wet[t], 1.0e-4f));

                for (size_t p = 0; p < MasterEffects::numParams; ++p)
                    REQUIRE_THAT (a.masterFx[fx].params[t][p], WithinAbs (b.masterFx[fx].params[t][p], 1.0e-4f));
            }
        }
    }

    /** A scratch file that takes itself away again. */
    struct TemporaryFile
    {
        TemporaryFile()
            : file (juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getChildFile ("opendj-settings-" + juce::Uuid().toString() + ".json"))
        {}

        ~TemporaryFile() { file.deleteFile(); }

        juce::File file;
    };
}

TEST_CASE ("settings survive a round trip through JSON", "[settings]")
{
    const auto original = populated();
    requireSame (SessionState::fromVar (original.toVar()), original);
}

TEST_CASE ("settings survive a round trip through a file", "[settings]")
{
    TemporaryFile temporary;
    const auto original = populated();

    REQUIRE (original.writeTo (temporary.file));
    REQUIRE (temporary.file.existsAsFile());

    requireSame (SessionState::readFrom (temporary.file), original);

    // Written as JSON rather than something only this program can read, so a
    // setting can be corrected by hand when the interface for it does not exist.
    const auto text = temporary.file.loadFileAsString();
    REQUIRE (text.contains ("master_gain"));
    REQUIRE (text.contains ("sharp_cut"));
}

TEST_CASE ("a missing settings file is the defaults, not an error", "[settings]")
{
    const juce::File nowhere ("/no/such/opendj/settings.json");

    requireSame (SessionState::readFrom (nowhere), SessionState());
}

TEST_CASE ("a damaged settings file falls back field by field", "[settings]")
{
    // Half of this is nonsense and half is usable, which is what a hand edited
    // file looks like. The usable half must survive.
    const auto damaged = juce::JSON::parse (R"({
        "master_gain": 0.5,
        "cue_gain": "loud",
        "crossfader_curve": "not a curve",
        "tempo_ranges": [16.0, "eight"],
        "visible_decks": [2, 2],
        "sampler_gains": [0.25],
        "sampler_looping": true
    })");

    const auto state = SessionState::fromVar (damaged);
    const SessionState defaults;

    REQUIRE_THAT (state.masterGain, WithinAbs (0.5f, 1.0e-4f));
    REQUIRE_THAT (state.cueGain, WithinAbs (defaults.cueGain, 1.0e-4f));
    REQUIRE (state.crossfaderCurve == Mixer::CrossfaderCurve::constantPower);

    REQUIRE_THAT (state.tempoRanges[0], WithinAbs (16.0, 1.0e-9));
    REQUIRE_THAT (state.tempoRanges[1], WithinAbs (defaults.tempoRanges[1], 1.0e-9));

    // The right hand side can only show B or D, so a file asking for C there is
    // ignored rather than obeyed into a window with the same deck twice.
    REQUIRE (state.visibleDecks[0] == 2);
    REQUIRE (state.visibleDecks[1] == defaults.visibleDecks[1]);

    REQUIRE_THAT (state.samplerGains[0], WithinAbs (0.25f, 1.0e-4f));
    REQUIRE_THAT (state.samplerGains[1], WithinAbs (defaults.samplerGains[1], 1.0e-4f));
    REQUIRE (state.samplerLooping == defaults.samplerLooping);
}

TEST_CASE ("out of range values are brought back in range", "[settings]")
{
    const auto absurd = juce::JSON::parse (R"({
        "master_gain": 40.0,
        "cue_mix": -3.0,
        "tempo_ranges": [1000.0, 0.0, 8.0, 8.0],
        "sampler_gains": [99.0, -5.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0],
        "mic_gain": 9.0
    })");

    const auto state = SessionState::fromVar (absurd);

    REQUIRE (state.masterGain <= 1.0f);
    REQUIRE (state.cueMix >= 0.0f);
    REQUIRE (state.tempoRanges[0] <= 100.0);
    REQUIRE (state.tempoRanges[1] >= 1.0);
    REQUIRE (state.samplerGains[0] <= 2.0f);
    REQUIRE (state.samplerGains[1] >= 0.0f);
    REQUIRE (state.micGain <= 2.0f);
}

TEST_CASE ("a waveform zoom is snapped to a rung of the ladder", "[settings][waveform]")
{
    // Nobody types a zoom into the file, but somebody reading it might try, and
    // the nearest view that exists is a better answer than the default.
    const auto edited = juce::JSON::parse (R"({ "waveform_zoom_seconds": 3.4 })");
    REQUIRE_THAT (SessionState::fromVar (edited).waveformZoomSeconds, WithinAbs (3.0, 1.0e-9));

    const auto absurd = juce::JSON::parse (R"({ "waveform_zoom_seconds": 900.0 })");
    REQUIRE_THAT (SessionState::fromVar (absurd).waveformZoomSeconds,
                  WithinAbs (opendj::waveform::zoomLevels.back(), 1.0e-9));

    const auto nonsense = juce::JSON::parse (R"({ "waveform_zoom_seconds": "wide" })");
    REQUIRE_THAT (SessionState::fromVar (nonsense).waveformZoomSeconds,
                  WithinAbs (SessionState().waveformZoomSeconds, 1.0e-9));
}

TEST_CASE ("a state reaches the mixer and the sampler it was saved from", "[settings]")
{
    Mixer mixer;
    Sampler sampler;

    auto state = populated();
    state.applyTo (mixer, sampler);

    REQUIRE_THAT (mixer.getMasterGain(), WithinAbs (state.masterGain, 1.0e-3f));
    REQUIRE_THAT (mixer.getCueGain(), WithinAbs (state.cueGain, 1.0e-3f));
    REQUIRE_THAT (mixer.getCueMix(), WithinAbs (state.cueMix, 1.0e-3f));
    REQUIRE (mixer.getCrossfaderCurve() == Mixer::CrossfaderCurve::sharpCut);

    for (int c = 0; c < Mixer::numChannels; ++c)
        REQUIRE (mixer.getChannelCrossfaderAssign (c) == state.crossfaderAssigns[(size_t) c]);

    REQUIRE_THAT (sampler.getGain(), WithinAbs (state.samplerGain, 1.0e-3f));
    REQUIRE (sampler.isCueEnabled() == state.samplerCue);

    for (int slot = 0; slot < Sampler::numSlots; ++slot)
    {
        REQUIRE (sampler.isSlotLooping (slot) == state.samplerLooping[(size_t) slot]);
        REQUIRE_THAT (sampler.getSlotGain (slot),
                      WithinAbs (state.samplerGains[(size_t) slot], 1.0e-3f));
    }
}

TEST_CASE ("what a mixer and sampler hold is what gets captured", "[settings]")
{
    Mixer mixer;
    Sampler sampler;

    mixer.setMasterGain (0.42f);
    mixer.setCrossfaderCurve (Mixer::CrossfaderCurve::linear);
    mixer.setChannelCrossfaderAssign (2, Mixer::CrossfaderAssign::b);
    sampler.setGain (0.31f);
    sampler.setCueEnabled (true);
    sampler.setSlotLooping (5, true);

    SessionState state;
    state.captureFrom (mixer, sampler);

    REQUIRE_THAT (state.masterGain, WithinAbs (0.42f, 1.0e-3f));
    REQUIRE (state.crossfaderCurve == Mixer::CrossfaderCurve::linear);
    REQUIRE (state.crossfaderAssigns[2] == Mixer::CrossfaderAssign::b);
    REQUIRE_THAT (state.samplerGain, WithinAbs (0.31f, 1.0e-3f));
    REQUIRE (state.samplerCue);
    REQUIRE (state.samplerLooping[5]);

    // An empty pad names no file, rather than naming one that is not there.
    REQUIRE (state.samplerFiles[0].isEmpty());
}

TEST_CASE ("the mic's settings are kept, but never whether it was on", "[settings][mic]")
{
    MicInput mic;
    mic.setGain (1.5f);
    mic.setTalkover (true);
    mic.setRouting (MicInput::Routing::recordingOnly);
    mic.setEnabled (true);

    SessionState state;
    state.captureFrom (mic);

    // A mic left on when the application closed must not come back on.
    MicInput restored;
    restored.setEnabled (true);
    SessionState::fromVar (state.toVar()).applyTo (restored);

    REQUIRE_THAT (restored.getGain(), WithinAbs (1.5f, 1.0e-3f));
    REQUIRE (restored.isTalkoverEnabled());
    REQUIRE (restored.getRouting() == MicInput::Routing::recordingOnly);
    REQUIRE (! restored.isEnabled());
}

TEST_CASE ("saving over settings that already exist replaces them", "[settings]")
{
    TemporaryFile temporary;

    SessionState first;
    first.masterGain = 0.9f;
    REQUIRE (first.writeTo (temporary.file));

    SessionState second;
    second.masterGain = 0.1f;
    REQUIRE (second.writeTo (temporary.file));

    REQUIRE_THAT (SessionState::readFrom (temporary.file).masterGain,
                  WithinAbs (0.1f, 1.0e-4f));

    // The file the write went through first is not left lying beside it.
    REQUIRE (! temporary.file.getSiblingFile (temporary.file.getFileName() + ".tmp").exists());
}

TEST_CASE ("a settings file from before the format choice still loads, as WAV",
           "[settings][recorder]")
{
    // The recorder wrote 24-bit WAV and nothing else for as long as it has
    // existed, so an installation that upgrades into this should keep doing
    // exactly that until somebody says otherwise.
    const auto older = juce::JSON::parse (R"({ "master_gain": 0.5 })");

    const auto state = SessionState::fromVar (older);

    REQUIRE (state.recording.format == RecordingFormat::wav);
    REQUIRE (state.recording.folder.isEmpty());
    REQUIRE (state.recording.mp3Bitrate == 320);
}

TEST_CASE ("a recording format is stored by name, not by number", "[settings][recorder]")
{
    // A settings file is something a person may well open, and "flac" says what
    // it is where a 1 does not.
    auto state = SessionState{};
    state.recording.format = RecordingFormat::mp3;

    const auto text = juce::JSON::toString (state.toVar());
    INFO (text);
    REQUIRE (text.contains ("\"mp3\""));
}

TEST_CASE ("a nonsense recording format falls back to WAV", "[settings][recorder]")
{
    const auto damaged = juce::JSON::parse (
        R"({ "recording": { "format": "wobble", "mp3_bitrate_kbps": 9999 } })");

    const auto state = SessionState::fromVar (damaged);

    REQUIRE (state.recording.format == RecordingFormat::wav);

    // 320 is the top of what MPEG-1 layer III carries, so a larger number in
    // the file is clamped rather than handed to LAME.
    REQUIRE (state.recording.mp3Bitrate == 320);
}

TEST_CASE ("master effects reach the mixer, and never come back switched on", "[settings][masterfx]")
{
    Mixer mixer;
    Sampler sampler;

    mixer.getMasterEffects().setEnabled (0, true);

    SessionState captured;
    captured.captureFrom (mixer, sampler);

    const auto state = populated();
    Mixer restored;
    restored.getMasterEffects().setType (0, MasterEffects::Type::reverb);
    state.applyTo (restored, sampler);

    const auto& fx = restored.getMasterEffects();

    for (int slot = 0; slot < MasterEffects::numSlots; ++slot)
    {
        REQUIRE (fx.getType (slot) == state.masterFx[(size_t) slot].type);
        REQUIRE_FALSE (fx.isEnabled (slot));

        for (int t = 0; t < MasterEffects::numTypes; ++t)
        {
            const auto type = (MasterEffects::Type) t;
            REQUIRE_THAT (fx.getWetFor (slot, type), WithinAbs (state.masterFx[(size_t) slot].wet[(size_t) t], 1.0e-4f));

            for (int p = 0; p < MasterEffects::numParams; ++p)
                REQUIRE_THAT (fx.getParamFor (slot, type, p),
                              WithinAbs (state.masterFx[(size_t) slot].params[(size_t) t][(size_t) p], 1.0e-4f));
        }
    }

    // Nor does the JSON say anything about it.
    REQUIRE_FALSE (juce::JSON::toString (captured.toVar()).contains ("enabled"));
}

TEST_CASE ("a settings file from before master effects loads their defaults", "[settings][masterfx]")
{
    const auto older = juce::JSON::parse (R"({ "master_gain": 0.5 })");
    const auto state = SessionState::fromVar (older);
    const auto defaults = SessionState::defaultMasterFx();

    for (size_t slot = 0; slot < MasterEffects::numSlots; ++slot)
    {
        REQUIRE (state.masterFx[slot].type == defaults[slot].type);
        REQUIRE (state.masterFx[slot].wet == defaults[slot].wet);
        REQUIRE (state.masterFx[slot].params == defaults[slot].params);
    }

    // And a half-written one keeps what it has and defaults the rest.
    const auto partial = juce::JSON::parse (
        R"({ "master_fx": [ { "type": "filter", "filter": { "wet": 0.25 } }, { "type": "nonsense" } ] })");
    const auto patched = SessionState::fromVar (partial);

    REQUIRE (patched.masterFx[0].type == MasterEffects::Type::filter);
    REQUIRE_THAT (patched.masterFx[0].wet[2], WithinAbs (0.25f, 1.0e-6f));
    REQUIRE (patched.masterFx[0].params[2] == defaults[0].params[2]);
    REQUIRE (patched.masterFx[1].type == defaults[1].type);
}

TEST_CASE ("each turntable's settings are kept, and a damaged entry falls back", "[settings][timecode]")
{
    opendj::TimecodeInput turntable;
    turntable.setInputPair (2);
    turntable.setRpm (opendj::TimecodeRpm::fortyFive);
    turntable.setRecord (2000.0, opendj::TimecodeDirection::anticlockwise, 0.004f);

    SessionState state;
    state.captureTurntableFrom (3, turntable);

    opendj::TimecodeInput restored;
    SessionState::fromVar (state.toVar()).applyTurntableTo (3, restored);
    CHECK (restored.getInputPair() == 2);
    CHECK (restored.getRpm() == opendj::TimecodeRpm::fortyFive);
    CHECK_THAT (restored.getCarrierAt33(), WithinAbs (2000.0, 1.0e-9));
    CHECK (restored.getDirection() == opendj::TimecodeDirection::anticlockwise);
    CHECK_THAT (restored.getGateLevel(), WithinAbs (0.004f, 1.0e-6f));

    // Each deck starts on a pair of its own.
    const SessionState fresh;
    for (int c = 0; c < 4; ++c)
        CHECK (fresh.turntables[(size_t) c].inputPair == c);

    // An older file has none; a hand edited one may have nonsense.
    const auto parsed = SessionState::fromVar (juce::JSON::parse (R"({ "turntables": [ 7, { "input_pair": 99, "rpm": 78,
        "carrier_hz": "loud", "direction": 3, "gate": -1 } ] })"));
    CHECK (parsed.turntables[0].inputPair == 0);
    CHECK (parsed.turntables[1].inputPair == 3);
    CHECK (parsed.turntables[1].rpm == opendj::TimecodeRpm::thirtyThree);
    CHECK_THAT (parsed.turntables[1].carrierAt33, WithinAbs (1000.0, 1.0e-9));
    CHECK (parsed.turntables[1].direction == opendj::TimecodeDirection::clockwise);
    CHECK (parsed.turntables[1].gateLevel > 0.0f);
    CHECK (parsed.turntables[2].inputPair == 2);

    // Nobody controls a capture helper's deck number.
    state.captureTurntableFrom (9, turntable);
    state.applyTurntableTo (-1, restored);
}

TEST_CASE ("a settings file from before devices for each role keeps everything where it was", "[settings][roles]")
{
    // An older file has no roles at all: the headphones, mic and aux stay on
    // the master device and the booth stays off, exactly as before (#66).
    const auto older = SessionState::fromVar (juce::JSON::parse (R"({ "master_gain": 0.5 })"));

    REQUIRE (older.headphones.place == opendj::DevicePlace::masterDevice);
    REQUIRE (older.mic.place == opendj::DevicePlace::masterDevice);
    REQUIRE (older.aux.place == opendj::DevicePlace::masterDevice);
    REQUIRE (older.booth.place == opendj::DevicePlace::none);
    REQUIRE (older.boothMasterFirstChannel == 2);
    REQUIRE_THAT (older.boothLevel, WithinAbs (1.0, 1.0e-6));
}

TEST_CASE ("a role on a device with no name, or in no place known, is where it starts", "[settings][roles]")
{
    const auto state = SessionState::fromVar (juce::JSON::parse (R"({
        "audio_roles": {
            "headphones": { "place": "own_device", "type": "CoreAudio", "device": "" },
            "booth": { "place": "on_the_moon" },
            "mic": { "place": "none" },
            "aux": "not an object"
        },
        "booth_delay": 9,
        "booth_level": -1,
        "booth_master_first_channel": 0
    })"));

    REQUIRE (state.headphones.place == opendj::DevicePlace::masterDevice);
    REQUIRE (state.booth.place == opendj::DevicePlace::none);
    REQUIRE (state.mic.place == opendj::DevicePlace::none);
    REQUIRE (state.aux.place == opendj::DevicePlace::masterDevice);

    // Out of range numbers are brought in range.
    REQUIRE_THAT (state.boothDelaySeconds, WithinAbs (0.05, 1.0e-9));
    REQUIRE_THAT (state.boothLevel, WithinAbs (0.0, 1.0e-6));
    REQUIRE (state.boothMasterFirstChannel == 2);
}
