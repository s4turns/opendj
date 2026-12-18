/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/WiredMemory.h"

#include <cstring>
#include <new>
#include <utility>

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <sys/mman.h>
#endif

namespace opendj
{

WiredFloats::~WiredFloats()
{
    release();
}

WiredFloats::WiredFloats (WiredFloats&& other) noexcept
    : memory (std::exchange (other.memory, nullptr)),
      count (std::exchange (other.count, 0)),
      bytes (std::exchange (other.bytes, 0)),
      locked (std::exchange (other.locked, false))
{
}

WiredFloats& WiredFloats::operator= (WiredFloats&& other) noexcept
{
    if (this != &other)
    {
        release();
        memory = std::exchange (other.memory, nullptr);
        count = std::exchange (other.count, 0);
        bytes = std::exchange (other.bytes, 0);
        locked = std::exchange (other.locked, false);
    }

    return *this;
}

void WiredFloats::allocate (size_t wanted)
{
    release();

    if (wanted == 0)
        return;

    const auto size = wanted * sizeof (float);

    // Mapped rather than taken from the heap: a page of its own is unlocked
    // and handed back whole, where heap memory might be kept for reuse with
    // the lock still on it. New pages are zero, and locking brings every one
    // of them in now, so not even the first touch waits.
   #if defined (_WIN32)
    auto* mapped = VirtualAlloc (nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

    if (mapped == nullptr)
        throw std::bad_alloc();

    locked = VirtualLock (mapped, size) != 0;
   #else
    auto* mapped = mmap (nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);

    if (mapped == MAP_FAILED)
        throw std::bad_alloc();

    locked = mlock (mapped, size) == 0;
   #endif

    memory = static_cast<float*> (mapped);
    count = wanted;
    bytes = size;
}

void WiredFloats::release() noexcept
{
    if (memory == nullptr)
        return;

   #if defined (_WIN32)
    if (locked)
        VirtualUnlock (memory, bytes);

    VirtualFree (memory, 0, MEM_RELEASE);
   #else
    if (locked)
        munlock (memory, bytes);

    munmap (memory, bytes);
   #endif

    memory = nullptr;
    count = 0;
    bytes = 0;
    locked = false;
}

void WiredFloats::clear() noexcept
{
    if (memory != nullptr)
        std::memset (memory, 0, bytes);
}

} // namespace opendj
