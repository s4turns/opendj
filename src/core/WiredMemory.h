/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <cstddef>

namespace opendj
{

/** Floats kept in memory for the audio thread, which must never wait for one.

    A delay line or a ring that goes round once every few seconds writes each
    page of its memory once a lap and leaves it alone the rest of the time.
    When memory runs short, as it does on a smaller Mac while four long tracks
    are decoded at once, the system takes pages that look unused and compresses
    or swaps them, and the audio thread then waits for each one to be brought
    back: tens of milliseconds, against a budget of one or five. Memory from
    here is locked in when it is allocated, so it is never taken away.

    Allocating, and letting go, map and unmap memory and are never done on the
    audio thread; reading, writing and clear() are. Where the system will not
    lock as much as is asked for, as Linux and Windows refuse beyond a few
    megabytes unless set up for it, the memory works the same but is not
    locked, and isLocked() says so. */
class WiredFloats
{
public:
    WiredFloats() = default;
    ~WiredFloats();

    WiredFloats (WiredFloats&& other) noexcept;
    WiredFloats& operator= (WiredFloats&& other) noexcept;
    WiredFloats (const WiredFloats&) = delete;
    WiredFloats& operator= (const WiredFloats&) = delete;

    /** Replaces what is held with `count` floats, all zero. Not on the audio
        thread. */
    void allocate (size_t count);

    /** Lets go of everything. Not on the audio thread. */
    void release() noexcept;

    /** Sets every float to zero. */
    void clear() noexcept;

    float* data() noexcept              { return memory; }
    const float* data() const noexcept  { return memory; }
    size_t size() const noexcept        { return count; }
    bool isLocked() const noexcept      { return locked; }

private:
    float* memory = nullptr;
    size_t count = 0;
    size_t bytes = 0;
    bool locked = false;
};

} // namespace opendj
