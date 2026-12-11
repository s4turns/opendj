/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

namespace opendj
{

/** The tempo and beat shared with other applications and devices on the network
    through Ableton Link.

    Nothing but Link itself is included by the one file behind this, and nothing
    of it is visible here, because it brings a whole networking library along.

    Nothing touches the network until it is enabled for the first time, and a
    build without Link has one of these that never can be.
*/
class LinkSession
{
public:
    LinkSession();
    ~LinkSession();

    LinkSession (const LinkSession&) = delete;
    LinkSession& operator= (const LinkSession&) = delete;

    /** Whether this build has Link at all. */
    static bool isAvailable() noexcept;

    /** Joins the session on the local network, or leaves it. Any thread but the
        audio thread. */
    void setEnabled (bool shouldBeOn);
    bool isEnabled() const noexcept { return enabled.load (std::memory_order_acquire); }

    /** How many others are in the session. 0 is a session of one's own. */
    int getNumPeers() const;

    //==========================================================================
    // Any thread but the audio thread
    //==========================================================================

    /** The session's tempo, or 0 while disabled. */
    double getTempo() const;

    /** Sets it, for everyone in the session. */
    void setTempo (double bpm);

    /** Moves the session along by a number of beats, to bring it onto a beat of
        this application's. Only with nobody else in it, whom it would throw off
        theirs; with somebody it does nothing. */
    void shiftBeat (double beats);

    //==========================================================================
    // Audio thread
    //==========================================================================

    /** How far a beat position is ahead of the session's at some time from now,
        in the deck's own beats, between -2 and 2: nought to four being where in
        the bar each is. `sessionBeatsPerBeat` is how many beats the session
        counts to one of the deck's, for a track found at half or double time.
        Nothing is blocked on. Returns 0 while disabled. */
    double beatsAhead (double beat, double secondsFromNow, double sessionBeatsPerBeat) const;

    /** A difference in beats brought within half of `span` either way. */
    static double wrapped (double beats, double span) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    std::atomic<Impl*> live { nullptr };    // set once, for the audio thread
    std::atomic<bool> enabled { false };
};

} // namespace opendj
