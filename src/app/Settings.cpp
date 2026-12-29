/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "app/Settings.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace opendj
{

namespace
{
    // Stored as names rather than numbers. A settings file is something a
    // person may well open, and "sharp_cut" says what it is where a 2 does not.
    juce::String curveName (Mixer::CrossfaderCurve curve)
    {
        switch (curve)
        {
            case Mixer::CrossfaderCurve::linear:   return "linear";
            case Mixer::CrossfaderCurve::sharpCut: return "sharp_cut";
            default:                               return "constant_power";
        }
    }

    Mixer::CrossfaderCurve curveFromName (const juce::String& name)
    {
        if (name == "linear")    return Mixer::CrossfaderCurve::linear;
        if (name == "sharp_cut") return Mixer::CrossfaderCurve::sharpCut;

        return Mixer::CrossfaderCurve::constantPower;
    }

    juce::String assignName (Mixer::CrossfaderAssign assign)
    {
        switch (assign)
        {
            case Mixer::CrossfaderAssign::a: return "a";
            case Mixer::CrossfaderAssign::b: return "b";
            default:                         return "thru";
        }
    }

    Mixer::CrossfaderAssign assignFromName (const juce::String& name)
    {
        if (name == "a") return Mixer::CrossfaderAssign::a;
        if (name == "b") return Mixer::CrossfaderAssign::b;

        return Mixer::CrossfaderAssign::thru;
    }

    juce::String recordingFormatName (RecordingFormat format)
    {
        switch (format)
        {
            case RecordingFormat::flac: return "flac";
            case RecordingFormat::mp3:  return "mp3";
            default:                    return "wav";
        }
    }

    RecordingFormat recordingFormatFromName (const juce::String& name)
    {
        if (name == "flac") return RecordingFormat::flac;
        if (name == "mp3")  return RecordingFormat::mp3;

        return RecordingFormat::wav;
    }

    juce::String effectName (MasterEffects::Type type)
    {
        return MasterEffects::getTypeName (type).toLowerCase();
    }

    MasterEffects::Type effectFromName (const juce::String& name, MasterEffects::Type fallback)
    {
        for (int t = 0; t < MasterEffects::numTypes; ++t)
            if (name == effectName ((MasterEffects::Type) t))
                return (MasterEffects::Type) t;

        return fallback;
    }

    juce::String routingName (MicInput::Routing routing)
    {
        return routing == MicInput::Routing::recordingOnly ? "recording_only" : "everywhere";
    }

    MicInput::Routing routingFromName (const juce::String& name)
    {
        return name == "recording_only" ? MicInput::Routing::recordingOnly
                                        : MicInput::Routing::everywhere;
    }

    /** A property, or the default when the file predates it or was hand edited
        into nonsense. Every read goes through one of these, which is what makes
        a half written file harmless. */
    double number (const juce::var& source, const char* key, double fallback,
                   double low, double high)
    {
        if (auto* object = source.getDynamicObject())
            if (const auto value = object->getProperty (key); value.isDouble() || value.isInt())
                return juce::jlimit (low, high, static_cast<double> (value));

        return fallback;
    }

    bool flag (const juce::var& source, const char* key, bool fallback)
    {
        if (auto* object = source.getDynamicObject())
            if (const auto value = object->getProperty (key); value.isBool())
                return static_cast<bool> (value);

        return fallback;
    }

    juce::String text (const juce::var& source, const char* key)
    {
        if (auto* object = source.getDynamicObject())
            if (const auto value = object->getProperty (key); value.isString())
                return value.toString();

        return {};
    }

    juce::var roleToVar (const AudioRoleSettings& role)
    {
        auto entry = std::make_unique<juce::DynamicObject>();
        entry->setProperty ("place", toString (role.place));
        entry->setProperty ("type", role.typeName);
        entry->setProperty ("device", role.deviceName);
        entry->setProperty ("first_channel", role.firstChannel);
        return juce::var (entry.release());
    }

    /** A role as it was saved. A device of its own with no device named is
        not a place anything can be, and reads as where the role starts. */
    AudioRoleSettings roleFromVar (const juce::var& source, const AudioRoleSettings& fallback);

    juce::var arrayOf (const juce::var& source, const char* key)
    {
        if (auto* object = source.getDynamicObject())
            return object->getProperty (key);

        return {};
    }

    juce::var element (const juce::var& array, int index)
    {
        if (auto* values = array.getArray(); values != nullptr
            && juce::isPositiveAndBelow (index, values->size()))
            return (*values)[index];

        return {};
    }
}

//==============================================================================

std::array<SessionState::MasterFxSlotState, MasterEffects::numSlots> SessionState::defaultMasterFx()
{
    // Read off a fresh unit, so the defaults live in one place.
    const MasterEffects fresh;
    std::array<MasterFxSlotState, MasterEffects::numSlots> slots;

    for (int s = 0; s < MasterEffects::numSlots; ++s)
    {
        auto& slot = slots[(size_t) s];
        slot.type = fresh.getType (s);

        for (int t = 0; t < MasterEffects::numTypes; ++t)
        {
            const auto type = (MasterEffects::Type) t;
            slot.wet[(size_t) t] = fresh.getWetFor (s, type);

            for (int p = 0; p < MasterEffects::numParams; ++p)
                slot.params[(size_t) t][(size_t) p] = fresh.getParamFor (s, type, p);
        }
    }

    return slots;
}

void SessionState::captureFrom (const Mixer& mixer, const Sampler& sampler)
{
    masterGain = mixer.getMasterGain();
    cueGain = mixer.getCueGain();
    cueMix = mixer.getCueMix();
    crossfaderCurve = mixer.getCrossfaderCurve();

    for (int c = 0; c < Mixer::numChannels; ++c)
        crossfaderAssigns[(size_t) c] = mixer.getChannelCrossfaderAssign (c);

    const auto& effects = mixer.getMasterEffects();

    for (int s = 0; s < MasterEffects::numSlots; ++s)
    {
        auto& slot = masterFx[(size_t) s];
        slot.type = effects.getType (s);

        for (int t = 0; t < MasterEffects::numTypes; ++t)
        {
            slot.wet[(size_t) t] = effects.getWetFor (s, (MasterEffects::Type) t);

            for (int p = 0; p < MasterEffects::numParams; ++p)
                slot.params[(size_t) t][(size_t) p] = effects.getParamFor (s, (MasterEffects::Type) t, p);
        }

        for (int p = 0; p < MasterEffects::numParams; ++p)
            slot.pluginParamIndex[(size_t) p] = effects.getPluginParamIndex (s, p);

        slot.pluginId = {};
        slot.pluginName = {};
        slot.pluginState = {};

        // Only a real plugin can be found again by name; anything else put in
        // a slot, such as a test's stand-in, is not saved.
        if (auto* plugin = dynamic_cast<juce::AudioPluginInstance*> (effects.getPlugin (s)))
        {
            const auto description = plugin->getPluginDescription();
            slot.pluginId = description.createIdentifierString();
            slot.pluginName = description.name;

            juce::MemoryBlock state;
            plugin->getStateInformation (state);
            slot.pluginState = state.toBase64Encoding();
        }
    }

    samplerGain = sampler.getGain();
    samplerCue = sampler.isCueEnabled();

    for (int slot = 0; slot < Sampler::numSlots; ++slot)
    {
        samplerLooping[(size_t) slot] = sampler.isSlotLooping (slot);
        samplerGains[(size_t) slot] = sampler.getSlotGain (slot);
        samplerFiles[(size_t) slot] = sampler.getSlotFile (slot).getFullPathName();
        samplerSync[(size_t) slot] = sampler.isSlotSync (slot);
        samplerBpms[(size_t) slot] = sampler.getSlotBpm (slot);
    }

    samplerBank = sampler.getBank();
}

void SessionState::applyTo (Mixer& mixer, Sampler& sampler) const
{
    mixer.setMasterGain (masterGain);
    mixer.setCueGain (cueGain);
    mixer.setCueMix (cueMix);
    mixer.setCrossfaderCurve (crossfaderCurve);

    for (int c = 0; c < Mixer::numChannels; ++c)
        mixer.setChannelCrossfaderAssign (c, crossfaderAssigns[(size_t) c]);

    auto& effects = mixer.getMasterEffects();

    for (int s = 0; s < MasterEffects::numSlots; ++s)
    {
        const auto& slot = masterFx[(size_t) s];
        effects.setType (s, slot.type);

        for (int t = 0; t < MasterEffects::numTypes; ++t)
        {
            effects.setWetFor (s, (MasterEffects::Type) t, slot.wet[(size_t) t]);

            for (int p = 0; p < MasterEffects::numParams; ++p)
                effects.setParamFor (s, (MasterEffects::Type) t, p, slot.params[(size_t) t][(size_t) p]);
        }

        for (int p = 0; p < MasterEffects::numParams; ++p)
            effects.setPluginParamIndex (s, p, slot.pluginParamIndex[(size_t) p]);
    }

    sampler.setGain (samplerGain);
    sampler.setCueEnabled (samplerCue);

    for (int slot = 0; slot < Sampler::numSlots; ++slot)
    {
        sampler.setSlotLooping (slot, samplerLooping[(size_t) slot]);
        sampler.setSlotGain (slot, samplerGains[(size_t) slot]);
        sampler.setSlotSync (slot, samplerSync[(size_t) slot]);
    }

    sampler.setBank (samplerBank);
}

void SessionState::captureFrom (const MicInput& mic)
{
    micGain = mic.getGain();
    micTalkover = mic.isTalkoverEnabled();
    micRouting = mic.getRouting();
    micInputPair = mic.getInputPair();
}

void SessionState::captureAuxFrom (const MicInput& aux)
{
    auxGain = aux.getGain();
    auxRouting = aux.getRouting();
    auxInputPair = aux.getInputPair();
}

void SessionState::applyAuxTo (MicInput& aux) const
{
    aux.setGain (auxGain);
    aux.setTalkover (false);
    aux.setRouting (auxRouting);
    aux.setInputPair (auxInputPair);
    aux.setEnabled (false);
}

void SessionState::captureTurntableFrom (int deck, const TimecodeInput& turntable)
{
    if (! juce::isPositiveAndBelow (deck, Mixer::numChannels))
        return;

    auto& saved = turntables[(size_t) deck];
    saved.inputPair = turntable.getInputPair();
    saved.rpm = turntable.getRpm();
    saved.carrierAt33 = turntable.getCarrierAt33();
    saved.direction = turntable.getDirection();
    saved.gateLevel = turntable.getGateLevel();
}

void SessionState::applyTurntableTo (int deck, TimecodeInput& turntable) const
{
    if (! juce::isPositiveAndBelow (deck, Mixer::numChannels))
        return;

    const auto& saved = turntables[(size_t) deck];
    turntable.setInputPair (saved.inputPair);
    turntable.setRpm (saved.rpm);
    turntable.setRecord (saved.carrierAt33, saved.direction, saved.gateLevel);
}

void SessionState::applyTo (MicInput& mic) const
{
    mic.setGain (micGain);
    mic.setTalkover (micTalkover);
    mic.setRouting (micRouting);
    mic.setInputPair (micInputPair);
    mic.setEnabled (false);
}

//==============================================================================

juce::var SessionState::toVar() const
{
    auto* root = new juce::DynamicObject();

    root->setProperty ("master_gain", masterGain);
    root->setProperty ("cue_gain", cueGain);
    root->setProperty ("cue_mix", cueMix);
    root->setProperty ("crossfader_curve", curveName (crossfaderCurve));

    juce::Array<juce::var> assigns, ranges, quantized, visible, files, loops, gains;

    for (const auto assign : crossfaderAssigns)
        assigns.add (assignName (assign));

    for (const auto range : tempoRanges)
        ranges.add (range);

    for (const auto on : quantize)
        quantized.add (on);

    for (const auto deck : visibleDecks)
        visible.add (deck);

    juce::Array<juce::var> syncs, bpms;

    for (size_t slot = 0; slot < Sampler::numSlots; ++slot)
    {
        files.add (samplerFiles[slot]);
        loops.add (samplerLooping[slot]);
        gains.add (samplerGains[slot]);
        syncs.add (samplerSync[slot]);
        bpms.add (samplerBpms[slot]);
    }

    root->setProperty ("sampler_sync", syncs);
    root->setProperty ("sampler_bpms", bpms);
    root->setProperty ("sampler_bank", samplerBank);

    root->setProperty ("crossfader_assign", assigns);
    root->setProperty ("tempo_ranges", ranges);
    root->setProperty ("quantize", quantized);
    root->setProperty ("visible_decks", visible);
    root->setProperty ("waveform_zoom_seconds", waveformZoomSeconds);
    root->setProperty ("camelot_keys", camelotKeys);
    root->setProperty ("auto_gain", autoGain);
    root->setProperty ("link", link);
    root->setProperty ("lights", lights.toVar());

    root->setProperty ("output_mode", opendj::toString (outputMode));

    auto* server = new juce::DynamicObject();
    server->setProperty ("host", broadcast.host);
    server->setProperty ("port", broadcast.port);
    server->setProperty ("mount", broadcast.mount);
    server->setProperty ("user", broadcast.user);
    server->setProperty ("password", broadcast.password);
    server->setProperty ("name", broadcast.name);
    server->setProperty ("description", broadcast.description);
    server->setProperty ("genre", broadcast.genre);
    server->setProperty ("url", broadcast.url);
    server->setProperty ("public", broadcast.isPublic);
    server->setProperty ("quality", broadcast.quality);
    root->setProperty ("broadcast", juce::var (server));

    auto* recorder = new juce::DynamicObject();
    recorder->setProperty ("format", recordingFormatName (recording.format));
    recorder->setProperty ("mp3_bitrate_kbps", recording.mp3Bitrate);
    recorder->setProperty ("folder", recording.folder);
    root->setProperty ("recording", juce::var (recorder));

    auto* rtmpServer = new juce::DynamicObject();
    rtmpServer->setProperty ("server", rtmp.server);
    rtmpServer->setProperty ("stream_key", rtmp.streamKey);
    rtmpServer->setProperty ("stream_title", rtmp.streamTitle);
    rtmpServer->setProperty ("video_width", rtmp.videoWidth);
    rtmpServer->setProperty ("video_height", rtmp.videoHeight);
    rtmpServer->setProperty ("video_bitrate_kbps", rtmp.videoBitrateKbps);
    rtmpServer->setProperty ("audio_bitrate_kbps", rtmp.audioBitrateKbps);
    rtmpServer->setProperty ("fps", rtmp.fps);
    root->setProperty ("rtmp", juce::var (rtmpServer));

    juce::Array<juce::var> fxSlots;

    for (const auto& slot : masterFx)
    {
        auto* unit = new juce::DynamicObject();
        unit->setProperty ("type", effectName (slot.type));

        for (int t = 0; t < MasterEffects::numTypes; ++t)
        {
            auto* settingsForType = new juce::DynamicObject();
            settingsForType->setProperty ("wet", slot.wet[(size_t) t]);

            juce::Array<juce::var> params;

            for (const auto value : slot.params[(size_t) t])
                params.add (value);

            settingsForType->setProperty ("params", params);
            unit->setProperty (effectName ((MasterEffects::Type) t), juce::var (settingsForType));
        }

        if (slot.pluginId.isNotEmpty())
        {
            auto* plugin = new juce::DynamicObject();
            plugin->setProperty ("id", slot.pluginId);
            plugin->setProperty ("name", slot.pluginName);
            plugin->setProperty ("state", slot.pluginState);
            plugin->setProperty ("knob_params", juce::Array<juce::var> { slot.pluginParamIndex[0], slot.pluginParamIndex[1] });
            unit->setProperty ("vst3", juce::var (plugin));
        }

        fxSlots.add (juce::var (unit));
    }

    root->setProperty ("master_fx", fxSlots);

    if (vstPluginDirectory.isNotEmpty())
        root->setProperty ("vst_plugin_directory", vstPluginDirectory);

    if (archiveFolder.isNotEmpty())
        root->setProperty ("archive_folder", archiveFolder);

    root->setProperty ("sampler_gain", samplerGain);
    root->setProperty ("sampler_cue", samplerCue);
    root->setProperty ("sampler_files", files);
    root->setProperty ("sampler_looping", loops);
    root->setProperty ("sampler_gains", gains);

    root->setProperty ("mic_gain", micGain);
    root->setProperty ("mic_talkover", micTalkover);
    root->setProperty ("mic_routing", routingName (micRouting));
    root->setProperty ("mic_input_pair", micInputPair);
    root->setProperty ("aux_gain", auxGain);
    root->setProperty ("aux_routing", routingName (auxRouting));
    root->setProperty ("aux_input_pair", auxInputPair);

    auto roles = std::make_unique<juce::DynamicObject>();
    roles->setProperty ("headphones", roleToVar (headphones));
    roles->setProperty ("booth", roleToVar (booth));
    roles->setProperty ("mic", roleToVar (mic));
    roles->setProperty ("aux", roleToVar (aux));
    root->setProperty ("audio_roles", juce::var (roles.release()));
    root->setProperty ("booth_master_first_channel", boothMasterFirstChannel);
    root->setProperty ("booth_level", boothLevel);
    root->setProperty ("booth_delay", boothDelaySeconds);
    root->setProperty ("headphones_delay", headphonesDelaySeconds);

    juce::Array<juce::var> savedTurntables;

    for (const auto& turntable : turntables)
    {
        auto entry = std::make_unique<juce::DynamicObject>();
        entry->setProperty ("input_pair", turntable.inputPair);
        entry->setProperty ("rpm", turntable.rpm == TimecodeRpm::fortyFive ? 45 : 33);
        entry->setProperty ("carrier_hz", turntable.carrierAt33);
        entry->setProperty ("direction", turntable.direction == TimecodeDirection::anticlockwise ? "anticlockwise" : "clockwise");
        entry->setProperty ("gate", turntable.gateLevel);
        savedTurntables.add (juce::var (entry.release()));
    }

    root->setProperty ("turntables", savedTurntables);

    if (windowBounds.isNotEmpty())
        root->setProperty ("window", windowBounds);

    return { root };
}

namespace
{
    AudioRoleSettings roleFromVar (const juce::var& source, const AudioRoleSettings& fallback)
    {
        if (source.getDynamicObject() == nullptr)
            return fallback;

        AudioRoleSettings role;
        role.place = devicePlaceFromString (text (source, "place"), fallback.place);
        role.typeName = text (source, "type");
        role.deviceName = text (source, "device");
        role.firstChannel = (int) number (source, "first_channel", 0.0, 0.0, 63.0);

        if (role.place == DevicePlace::ownDevice && role.deviceName.isEmpty())
            return fallback;

        return role;
    }
}

SessionState SessionState::fromVar (const juce::var& source)
{
    SessionState state;

    state.masterGain = (float) number (source, "master_gain", state.masterGain, 0.0, 1.0);
    state.cueGain = (float) number (source, "cue_gain", state.cueGain, 0.0, 1.0);
    state.cueMix = (float) number (source, "cue_mix", state.cueMix, 0.0, 1.0);
    state.crossfaderCurve = curveFromName (text (source, "crossfader_curve"));

    const auto assigns = arrayOf (source, "crossfader_assign");
    const auto ranges = arrayOf (source, "tempo_ranges");
    const auto quantized = arrayOf (source, "quantize");

    for (int c = 0; c < Mixer::numChannels; ++c)
    {
        if (const auto value = element (assigns, c); value.isString())
            state.crossfaderAssigns[(size_t) c] = assignFromName (value.toString());

        if (const auto value = element (ranges, c); value.isDouble() || value.isInt())
            state.tempoRanges[(size_t) c] = juce::jlimit (1.0, 100.0, (double) value);

        if (const auto value = element (quantized, c); value.isBool())
            state.quantize[(size_t) c] = (bool) value;
    }

    const auto visible = arrayOf (source, "visible_decks");

    for (int side = 0; side < 2; ++side)
        if (const auto value = element (visible, side); value.isInt() || value.isDouble())
        {
            const auto deck = (int) value;

            // A side can only show a deck that belongs to it, so a file naming
            // deck C on the right is ignored rather than obeyed.
            if (juce::isPositiveAndBelow (deck, Mixer::numChannels) && deck % 2 == side)
                state.visibleDecks[(size_t) side] = deck;
        }

    // Snapped to a rung rather than refused, so a number typed into the file by
    // hand gives the nearest view that exists instead of nothing.
    state.waveformZoomSeconds = waveform::nearestZoom (
        number (source, "waveform_zoom_seconds", state.waveformZoomSeconds,
                waveform::zoomLevels.front(), waveform::zoomLevels.back()));

    state.camelotKeys = flag (source, "camelot_keys", state.camelotKeys);
    state.autoGain = flag (source, "auto_gain", state.autoGain);
    state.link = flag (source, "link", state.link);

    if (const auto lights = arrayOf (source, "lights"); lights.getDynamicObject() != nullptr)
        state.lights = LightSettings::fromVar (lights);

    state.outputMode = outputModeFromString (text (source, "output_mode"));

    if (const auto server = arrayOf (source, "broadcast"); server.getDynamicObject() != nullptr)
    {
        auto& b = state.broadcast;

        // Field by field, like everything else here, so a settings file written
        // before broadcasting existed still loads.
        if (const auto value = text (server, "host"); value.isNotEmpty())        b.host = value;
        if (const auto value = text (server, "mount"); value.isNotEmpty())       b.mount = value;
        if (const auto value = text (server, "user"); value.isNotEmpty())        b.user = value;
        if (const auto value = text (server, "password"); value.isNotEmpty())    b.password = value;
        if (const auto value = text (server, "name"); value.isNotEmpty())        b.name = value;
        if (const auto value = text (server, "genre"); value.isNotEmpty())       b.genre = value;

        b.description = text (server, "description");
        b.url = text (server, "url");
        b.port = (int) number (server, "port", b.port, 1.0, 65535.0);
        b.quality = (int) number (server, "quality", b.quality, 0.0, 10.0);
        b.isPublic = flag (server, "public", b.isPublic);
    }

    if (const auto recorder = arrayOf (source, "recording"); recorder.getDynamicObject() != nullptr)
    {
        auto& r = state.recording;

        // Field by field, like `broadcast` above, so a settings file written
        // before there was a choice of format still loads, as WAV.
        r.format = recordingFormatFromName (text (recorder, "format"));
        r.folder = text (recorder, "folder");

        // Zero is V0 and means variable, so the low end of the range is not
        // the lowest bitrate LAME will take.
        r.mp3Bitrate = (int) number (recorder, "mp3_bitrate_kbps", r.mp3Bitrate, 0.0, 320.0);
    }

    if (const auto rtmpServer = arrayOf (source, "rtmp"); rtmpServer.getDynamicObject() != nullptr)
    {
        auto& r = state.rtmp;

        // Field by field, like `broadcast` above, so a settings file written
        // before RTMP existed still loads.
        if (const auto value = text (rtmpServer, "server"); value.isNotEmpty())       r.server = value;
        if (const auto value = text (rtmpServer, "stream_title"); value.isNotEmpty()) r.streamTitle = value;

        r.streamKey = text (rtmpServer, "stream_key");
        r.videoWidth = (int) number (rtmpServer, "video_width", r.videoWidth, 160.0, 3840.0);
        r.videoHeight = (int) number (rtmpServer, "video_height", r.videoHeight, 90.0, 2160.0);
        r.videoBitrateKbps = (int) number (rtmpServer, "video_bitrate_kbps", r.videoBitrateKbps, 200.0, 20000.0);
        r.audioBitrateKbps = (int) number (rtmpServer, "audio_bitrate_kbps", r.audioBitrateKbps, 64.0, 320.0);
        r.fps = (int) number (rtmpServer, "fps", r.fps, 1.0, 60.0);
    }

    // Slot by slot and field by field, so a file from before master effects,
    // or with only some of them, loads with the rest at their defaults.
    const auto fxSlots = arrayOf (source, "master_fx");

    for (int slotIndex = 0; slotIndex < MasterEffects::numSlots; ++slotIndex)
    {
        const auto unit = element (fxSlots, slotIndex);

        if (unit.getDynamicObject() == nullptr)
            continue;

        auto& slot = state.masterFx[(size_t) slotIndex];
        slot.type = effectFromName (text (unit, "type"), slot.type);

        for (int t = 0; t < MasterEffects::numTypes; ++t)
        {
            const auto settingsForType = arrayOf (unit, effectName ((MasterEffects::Type) t).toRawUTF8());
            slot.wet[(size_t) t] = (float) number (settingsForType, "wet", slot.wet[(size_t) t], 0.0, 1.0);

            const auto params = arrayOf (settingsForType, "params");

            for (int p = 0; p < MasterEffects::numParams; ++p)
                if (const auto value = element (params, p); value.isDouble() || value.isInt())
                    slot.params[(size_t) t][(size_t) p] = (float) juce::jlimit (0.0, 1.0, (double) value);
        }

        if (const auto plugin = arrayOf (unit, "vst3"); plugin.getDynamicObject() != nullptr)
        {
            slot.pluginId = text (plugin, "id");
            slot.pluginName = text (plugin, "name");
            slot.pluginState = text (plugin, "state");

            const auto knobs = arrayOf (plugin, "knob_params");

            for (int p = 0; p < MasterEffects::numParams; ++p)
                if (const auto value = element (knobs, p); value.isInt() || value.isDouble())
                    slot.pluginParamIndex[(size_t) p] = juce::jmax (0, (int) value);
        }
    }

    state.vstPluginDirectory = text (source, "vst_plugin_directory");

    // Only a full path: anything else would be taken from wherever the
    // application happened to be started.
    if (const auto folder = text (source, "archive_folder"); juce::File::isAbsolutePath (folder))
        state.archiveFolder = folder;

    state.samplerGain = (float) number (source, "sampler_gain", state.samplerGain, 0.0, 1.0);
    state.samplerCue = flag (source, "sampler_cue", state.samplerCue);

    const auto files = arrayOf (source, "sampler_files");
    const auto loops = arrayOf (source, "sampler_looping");
    const auto gains = arrayOf (source, "sampler_gains");
    const auto syncs = arrayOf (source, "sampler_sync");
    const auto bpms = arrayOf (source, "sampler_bpms");

    state.samplerBank = (int) number (source, "sampler_bank", state.samplerBank, 0.0, Sampler::numBanks - 1);

    for (int slot = 0; slot < Sampler::numSlots; ++slot)
    {
        if (const auto value = element (files, slot); value.isString())
            state.samplerFiles[(size_t) slot] = value.toString();

        if (const auto value = element (loops, slot); value.isBool())
            state.samplerLooping[(size_t) slot] = (bool) value;

        if (const auto value = element (gains, slot); value.isDouble() || value.isInt())
            state.samplerGains[(size_t) slot] = (float) juce::jlimit (0.0, 2.0, (double) value);

        if (const auto value = element (syncs, slot); value.isBool())
            state.samplerSync[(size_t) slot] = (bool) value;

        if (const auto value = element (bpms, slot); value.isDouble() || value.isInt())
            state.samplerBpms[(size_t) slot] = juce::jlimit (0.0, 300.0, (double) value);
    }

    state.micGain = (float) number (source, "mic_gain", state.micGain, 0.0, 2.0);
    state.micTalkover = flag (source, "mic_talkover", state.micTalkover);
    state.micRouting = routingFromName (text (source, "mic_routing"));
    state.micInputPair = (int) number (source, "mic_input_pair", state.micInputPair, 0.0, 3.0);
    state.auxGain = (float) number (source, "aux_gain", state.auxGain, 0.0, 2.0);
    state.auxRouting = routingFromName (text (source, "aux_routing"));
    state.auxInputPair = (int) number (source, "aux_input_pair", state.auxInputPair, 0.0, 3.0);

    const auto roles = arrayOf (source, "audio_roles");
    state.headphones = roleFromVar (arrayOf (roles, "headphones"), state.headphones);
    state.booth = roleFromVar (arrayOf (roles, "booth"), state.booth);
    state.mic = roleFromVar (arrayOf (roles, "mic"), state.mic);
    state.aux = roleFromVar (arrayOf (roles, "aux"), state.aux);
    state.boothMasterFirstChannel = (int) number (source, "booth_master_first_channel",
                                                  state.boothMasterFirstChannel, 2.0, 62.0);
    state.boothLevel = (float) number (source, "booth_level", state.boothLevel, 0.0, 1.0);
    state.boothDelaySeconds = number (source, "booth_delay", state.boothDelaySeconds, 0.0, 0.05);
    state.headphonesDelaySeconds = number (source, "headphones_delay", state.headphonesDelaySeconds, 0.0, 0.05);

    const auto savedTurntables = arrayOf (source, "turntables");

    for (int c = 0; c < Mixer::numChannels; ++c)
    {
        const auto entry = element (savedTurntables, c);
        auto& turntable = state.turntables[(size_t) c];

        if (entry.getDynamicObject() == nullptr)
            continue;

        turntable.inputPair = (int) number (entry, "input_pair", turntable.inputPair, 0.0, 3.0);
        turntable.rpm = number (entry, "rpm", 33.0, 0.0, 100.0) == 45.0 ? TimecodeRpm::fortyFive : TimecodeRpm::thirtyThree;
        turntable.carrierAt33 = number (entry, "carrier_hz", turntable.carrierAt33, 500.0, 4000.0);
        turntable.direction = text (entry, "direction") == "anticlockwise" ? TimecodeDirection::anticlockwise
                                                                           : TimecodeDirection::clockwise;
        turntable.gateLevel = (float) number (entry, "gate", turntable.gateLevel, 0.0001, 0.5);
    }

    state.windowBounds = text (source, "window");

    return state;
}

//==============================================================================

juce::File SessionState::defaultFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
             .getChildFile ("OpenDJ")
             .getChildFile ("settings.json");
}

bool SessionState::writeTo (const juce::File& file) const
{
    if (! file.getParentDirectory().createDirectory())
        return false;

    // Written beside the real file and moved into place, so an interrupted
    // write leaves the previous settings rather than half of the new ones.
    const auto temporary = file.getSiblingFile (file.getFileName() + ".tmp");

    if (! temporary.replaceWithText (juce::JSON::toString (toVar(), false)))
        return false;

    return temporary.moveFileTo (file);
}

SessionState SessionState::readFrom (const juce::File& file)
{
    if (! file.existsAsFile())
        return {};

    return fromVar (juce::JSON::parse (file.loadFileAsString()));
}

} // namespace opendj
