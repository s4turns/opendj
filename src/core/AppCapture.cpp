/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/AppCapture.h"

#include <algorithm>
#include <map>
#include <set>

namespace opendj::appcapture
{

juce::String getTypeName()
{
    return "Application";
}

juce::String getEverythingId()
{
    return "*";
}

//==============================================================================

std::vector<App> groupByOwner (const std::vector<ProcessInfo>& processes, const juce::String& ownId)
{
    std::vector<App> apps;
    std::map<juce::String, size_t> byId;

    for (const auto& process : processes)
    {
        if (process.ownerId.isEmpty() || process.ownerId == ownId)
            continue;

        if (const auto found = byId.find (process.ownerId); found != byId.end())
        {
            apps[found->second].playing = apps[found->second].playing || process.playing;
            continue;
        }

        byId[process.ownerId] = apps.size();
        apps.push_back ({ process.ownerId,
                          process.ownerName.isNotEmpty() ? process.ownerName : process.ownerId,
                          process.playing });
    }

    std::stable_sort (apps.begin(), apps.end(), [] (const App& a, const App& b)
    {
        if (a.playing != b.playing)
            return a.playing;

        return a.name.compareIgnoreCase (b.name) < 0;
    });

    return apps;
}

int rootOfSameProgram (int pid, const std::vector<ProcessEntry>& processes)
{
    std::map<int, const ProcessEntry*> byPid;

    for (const auto& entry : processes)
        byPid[entry.pid] = &entry;

    const auto start = byPid.find (pid);

    if (start == byPid.end())
        return pid;

    // Process ids are reused, so a parent can be younger than its child and
    // the chain can loop: each is visited once at most.
    std::set<int> seen;
    auto* here = start->second;

    while (seen.insert (here->pid).second)
    {
        const auto parent = byPid.find (here->parentPid);

        if (parent == byPid.end() || parent->second->pid == here->pid
            || ! parent->second->exeName.equalsIgnoreCase (here->exeName))
            break;

        here = parent->second;
    }

    return here->pid;
}

namespace
{
    juce::String clientOf (const juce::String& port)
    {
        // JACK allows a colon in a client's name, never in a port's.
        return port.upToLastOccurrenceOf (":", false, false);
    }

    bool isMonitor (const juce::String& port)
    {
        return port.fromLastOccurrenceOf (":", false, false).startsWithIgnoreCase ("monitor");
    }

    int sideOf (const juce::String& port)
    {
        const auto shortName = port.fromLastOccurrenceOf (":", false, false).toUpperCase();

        if (shortName.endsWith ("FL") || shortName.endsWith ("_L") || shortName.endsWith ("LEFT") || shortName.endsWith ("_1"))
            return 0;

        if (shortName.endsWith ("FR") || shortName.endsWith ("_R") || shortName.endsWith ("RIGHT") || shortName.endsWith ("_2"))
            return 1;

        return 2;
    }
}

std::vector<App> groupPorts (const std::vector<PortInfo>& outputPorts, const juce::String& ownClient)
{
    std::vector<ProcessInfo> asProcesses;

    for (const auto& port : outputPorts)
        if (! port.physical && ! isMonitor (port.name))
            asProcesses.push_back ({ 0, clientOf (port.name), clientOf (port.name), true });

    // OpenDJ's own clients, "OpenDJ" and "OpenDJ aux", are never offered.
    asProcesses.erase (std::remove_if (asProcesses.begin(), asProcesses.end(), [&] (const ProcessInfo& p)
    {
        return ownClient.isNotEmpty() && (p.ownerId == ownClient || p.ownerId.startsWith (ownClient + " "));
    }), asProcesses.end());

    // Every app with a port is playing as far as JACK can say.
    return groupByOwner (asProcesses, ownClient);
}

juce::StringArray portsOfClient (const std::vector<PortInfo>& outputPorts, const juce::String& client)
{
    std::vector<juce::String> ports;

    for (const auto& port : outputPorts)
        if (! port.physical && ! isMonitor (port.name) && clientOf (port.name) == client)
            ports.push_back (port.name);

    std::stable_sort (ports.begin(), ports.end(), [] (const juce::String& a, const juce::String& b)
    {
        return sideOf (a) < sideOf (b);
    });

    juce::StringArray names;

    for (const auto& port : ports)
        names.add (port);

    return names;
}

//==============================================================================

CaptureDevice::CaptureDevice (const juce::String& displayName, std::unique_ptr<Backend> backendToUse)
    : juce::AudioIODevice (displayName, appcapture::getTypeName()),   // not the member of the same name
      backend (std::move (backendToUse))
{
}

CaptureDevice::~CaptureDevice()
{
    close();
}

juce::Array<double> CaptureDevice::getAvailableSampleRates()
{
    // Whatever the system mixes at, unless it can convert; the endpoint's
    // ring takes it from there.
    if (backend != nullptr)
        if (auto rates = backend->availableRates(); ! rates.isEmpty())
            return rates;

    return { rate };
}

juce::Array<int> CaptureDevice::getAvailableBufferSizes()
{
    return { blockSize };
}

juce::String CaptureDevice::open (const juce::BigInteger& inputChannels, const juce::BigInteger&, double sampleRate, int)
{
    close();

    if (backend == nullptr)
        return lastError = "This system cannot hear another application";

    if (sampleRate > 0.0)
        rate = sampleRate;

    lastError = backend->open (rate, blockSize);
    opened = lastError.isEmpty();
    active = inputChannels;
    active.setRange (2, juce::jmax (0, active.getHighestBit() - 1), false);
    return lastError;
}

void CaptureDevice::close()
{
    stop();
    opened = false;
}

void CaptureDevice::start (juce::AudioIODeviceCallback* callback)
{
    if (! opened || callback == nullptr || started)
        return;

    callback->audioDeviceAboutToStart (this);
    current.store (callback);
    started = true;
    backend->start (*this);
}

void CaptureDevice::stop()
{
    if (! started)
        return;

    backend->stop();
    started = false;

    if (auto* callback = current.exchange (nullptr))
        callback->audioDeviceStopped();
}

void CaptureDevice::deliver (const float* const* stereo, int numSamples) noexcept
{
    auto* callback = current.load();

    if (callback == nullptr)
        return;

    // Only the inputs asked for, packed, as JUCE's own devices hand them over.
    const float* inputs[2] {};
    auto count = 0;

    for (int ch = 0; ch < 2; ++ch)
        if (active[ch])
            inputs[count++] = stereo[ch];

    callback->audioDeviceIOCallbackWithContext (inputs, count, nullptr, 0, numSamples, {});
}

//==============================================================================

#if ! JUCE_MAC && ! JUCE_WINDOWS && ! JUCE_LINUX

bool isSupported()
{
    return false;
}

juce::String whyNotSupported()
{
    return "Hearing another application is not built for this system yet";
}

std::vector<App> listApps()
{
    return {};
}

juce::String displayNameOf (const juce::String& appId)
{
    return appId == getEverythingId() ? juce::String ("Every other application") : appId;
}

std::unique_ptr<juce::AudioIODevice> createDevice (const juce::String& appId, const juce::String& displayName)
{
    juce::ignoreUnused (appId);
    return std::make_unique<CaptureDevice> (displayName, nullptr);
}

#endif

} // namespace opendj::appcapture
