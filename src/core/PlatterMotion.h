/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

namespace opendj
{

/** What a turntable did during one block of audio, as a deck needs to hear it.

    The deck moves its track by `secondsMoved` and uses the two speeds only to
    shape that movement within the block. A speed alone would not do: adding up
    speeds lets small errors gather, and the track would creep away from the
    record.

    Every speed is a ratio, 1 being the record's own speed, and negative is
    backwards. */
struct PlatterMotion final
{
    /** A control record can be read, as of the end of the block. False when the
        needle is up, when what arrives is not a control record, and also when
        the record is standing still under the needle: a cartridge puts out
        nothing for a groove that does not move, so the two cannot be told
        apart. */
    bool present = false;

    /** The record is moving, or was a moment ago. It holds through the instant
        in a scratch when the record changes direction, so a light that follows
        it does not flicker. */
    bool turning = false;

    /** The record is being left to play rather than handled: forwards, near its
        own speed, and not changing. */
    bool steady = false;

    /** How far the record moved during the block, in seconds of the record at
        its own speed. Always the true total, even in a block the signal came or
        went in part way through. */
    double secondsMoved = 0.0;

    /** The speed at the start and at the end of the block. */
    double startSpeed = 0.0;
    double endSpeed = 0.0;

    /** The speed averaged over half a second, quiet enough to show as a tempo.
        Only while `steady`; otherwise 0. */
    double steadySpeed = 0.0;
};

} // namespace opendj
