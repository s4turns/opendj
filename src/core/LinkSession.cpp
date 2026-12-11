/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

// Before anything of ours, and with nothing of JUCE's: Link brings in the
// socket headers of whatever system this is, and Windows minds the order.
#if OPENDJ_HAVE_LINK
 #include <ableton/Link.hpp>
#endif

#include "core/LinkSession.h"

#include <chrono>
#include <cmath>
#include <mutex>

namespace opendj
{

#if OPENDJ_HAVE_LINK

namespace
{
    constexpr double beatsInABar = 4.0;
    constexpr double startingTempo = 120.0;     // until a deck or a peer says otherwise
}

struct LinkSession::Impl
{
    ableton::Link link { startingTempo };
};

LinkSession::LinkSession() = default;

LinkSession::~LinkSession()
{
    live.store (nullptr, std::memory_order_release);
}

bool LinkSession::isAvailable() noexcept { return true; }

void LinkSession::setEnabled (bool shouldBeOn)
{
    // A button, a key and a controller can all press this.
    static std::mutex mutex;
    const std::lock_guard<std::mutex> lock (mutex);

    if (shouldBeOn == isEnabled())
        return;

    if (impl == nullptr)
    {
        impl = std::make_unique<Impl>();
        live.store (impl.get(), std::memory_order_release);
    }

    impl->link.enable (shouldBeOn);
    enabled.store (shouldBeOn, std::memory_order_release);
}

int LinkSession::getNumPeers() const
{
    auto* session = live.load (std::memory_order_acquire);
    return session != nullptr && isEnabled() ? static_cast<int> (session->link.numPeers()) : 0;
}

double LinkSession::getTempo() const
{
    auto* session = live.load (std::memory_order_acquire);
    return session != nullptr && isEnabled() ? session->link.captureAppSessionState().tempo() : 0.0;
}

void LinkSession::setTempo (double bpm)
{
    auto* session = live.load (std::memory_order_acquire);

    if (session == nullptr || ! isEnabled())
        return;

    auto state = session->link.captureAppSessionState();
    state.setTempo (bpm, session->link.clock().micros());
    session->link.commitAppSessionState (state);
}

void LinkSession::shiftBeat (double beats)
{
    auto* session = live.load (std::memory_order_acquire);

    if (session == nullptr || ! isEnabled() || session->link.numPeers() > 0)
        return;

    auto state = session->link.captureAppSessionState();
    const auto now = session->link.clock().micros();

    // Asked for rather than forced: should somebody join between the check and
    // here, Link gives way to them of its own accord.
    state.requestBeatAtTime (state.beatAtTime (now, beatsInABar) + beats, now, beatsInABar);
    session->link.commitAppSessionState (state);
}

double LinkSession::beatsAhead (double beat, double secondsFromNow, double sessionBeatsPerBeat) const
{
    auto* session = live.load (std::memory_order_acquire);

    if (session == nullptr || ! isEnabled() || sessionBeatsPerBeat <= 0.0)
        return 0.0;

    const auto time = session->link.clock().micros()
                    + std::chrono::microseconds (std::llround (secondsFromNow * 1.0e6));
    const auto there = session->link.captureAudioSessionState().beatAtTime (time, beatsInABar * sessionBeatsPerBeat);

    return wrapped (beat - there / sessionBeatsPerBeat, beatsInABar);
}

#else

struct LinkSession::Impl {};

LinkSession::LinkSession() = default;
LinkSession::~LinkSession() = default;

bool LinkSession::isAvailable() noexcept                             { return false; }
void LinkSession::setEnabled (bool)                                  {}
int LinkSession::getNumPeers() const                                 { return 0; }
double LinkSession::getTempo() const                                 { return 0.0; }
void LinkSession::setTempo (double)                                  {}
void LinkSession::shiftBeat (double)                                 {}
double LinkSession::beatsAhead (double, double, double) const        { return 0.0; }

#endif

double LinkSession::wrapped (double beats, double span) noexcept
{
    return beats - span * std::round (beats / span);
}

} // namespace opendj
