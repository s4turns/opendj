/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

namespace opendj
{

/** Where the music the room hears is, on its own beat grid. */
struct BeatPosition
{
    int deck = -1;          ///< -1 with nothing playing that has a grid
    double beat = 0.0;      ///< from the first downbeat, so 0, 4 and 8 begin bars
    double bpm = 0.0;       ///< as it is playing, with the tempo fader
};

} // namespace opendj
