/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/ResidentAudio.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <sys/mman.h>
 #include <unistd.h>
#endif

namespace opendj
{

namespace residency
{
    std::vector<juce::Range<double>> secondsToKeep (const DeckPlaces& places)
    {
        if (! (places.lengthSeconds > 0.0))
            return {};

        // A little before each place a press goes to, for a nudge back or a
        // scratch on the way in.
        constexpr double justBefore = 0.5;

        std::vector<juce::Range<double>> wanted;

        const auto speed = std::isfinite (places.tempoRatio) ? juce::jmax (1.0, std::abs (places.tempoRatio)) : 1.0;
        wanted.push_back ({ places.positionSeconds - secondsBehind, places.positionSeconds + secondsAhead * speed });

        const auto addJump = [&wanted] (double at)
        {
            if (at >= 0.0)
                wanted.push_back ({ at - justBefore, at + secondsAtAJump });
        };

        addJump (places.cueSeconds);

        for (const auto cue : places.hotCueSeconds)
            addJump (cue);

        if (places.loopStartSeconds >= 0.0 && places.loopEndSeconds > places.loopStartSeconds)
        {
            if (places.loopEndSeconds - places.loopStartSeconds <= longestLoopKeptWhole)
                wanted.push_back ({ places.loopStartSeconds - justBefore, places.loopEndSeconds + justBefore });
            else
                addJump (places.loopStartSeconds);
        }

        const juce::Range<double> track { 0.0, places.lengthSeconds };

        for (auto& range : wanted)
            range = track.getIntersectionWith (range);

        wanted.erase (std::remove_if (wanted.begin(), wanted.end(), [] (const auto& r) { return r.isEmpty(); }),
                      wanted.end());

        std::sort (wanted.begin(), wanted.end(),
                   [] (const auto& a, const auto& b) { return a.getStart() < b.getStart(); });

        std::vector<juce::Range<double>> joined;

        for (const auto& range : wanted)
        {
            if (! joined.empty() && range.getStart() <= joined.back().getEnd())
                joined.back() = joined.back().getUnionWith (range);
            else
                joined.push_back (range);
        }

        return joined;
    }

    std::vector<Span> merged (std::vector<Span> spans)
    {
        spans.erase (std::remove_if (spans.begin(), spans.end(), [] (const Span& s) { return s.end <= s.begin; }),
                     spans.end());

        std::sort (spans.begin(), spans.end(), [] (const Span& a, const Span& b) { return a.begin < b.begin; });

        std::vector<Span> joined;

        for (const auto& span : spans)
        {
            if (! joined.empty() && span.begin <= joined.back().end)
                joined.back().end = std::max (joined.back().end, span.end);
            else
                joined.push_back (span);
        }

        return joined;
    }

    std::vector<Span> subtract (const std::vector<Span>& from, const std::vector<Span>& taking)
    {
        std::vector<Span> left;
        size_t t = 0;

        for (const auto& span : from)
        {
            auto begin = span.begin;

            while (t < taking.size() && taking[t].end <= begin)
                ++t;

            for (auto i = t; i < taking.size() && taking[i].begin < span.end; ++i)
            {
                if (taking[i].begin > begin)
                    left.push_back ({ begin, taking[i].begin });

                begin = std::max (begin, taking[i].end);
            }

            if (begin < span.end)
                left.push_back ({ begin, span.end });
        }

        return left;
    }

    Span pagesOf (const float* start, size_t count, size_t page) noexcept
    {
        if (start == nullptr || count == 0 || page == 0)
            return {};

        const auto first = reinterpret_cast<std::uintptr_t> (start);
        const auto last = first + count * sizeof (float);

        return { first - first % page, ((last + page - 1) / page) * page };
    }

    size_t pageSize() noexcept
    {
       #if defined (_WIN32)
        SYSTEM_INFO info {};
        GetSystemInfo (&info);
        return (size_t) info.dwPageSize;
       #else
        const auto size = sysconf (_SC_PAGESIZE);
        return size > 0 ? (size_t) size : 4096;
       #endif
    }
}

namespace
{
    bool lockPages (const residency::Span& span) noexcept
    {
        auto* address = reinterpret_cast<void*> (span.begin);
        const auto bytes = (size_t) (span.end - span.begin);

       #if defined (_WIN32)
        return VirtualLock (address, bytes) != 0;
       #else
        return mlock (address, bytes) == 0;
       #endif
    }

    void unlockPages (const residency::Span& span) noexcept
    {
        auto* address = reinterpret_cast<void*> (span.begin);
        const auto bytes = (size_t) (span.end - span.begin);

       #if defined (_WIN32)
        VirtualUnlock (address, bytes);
       #else
        munlock (address, bytes);
       #endif
    }
}

ResidentBuffer::~ResidentBuffer()
{
    release();
}

bool ResidentBuffer::keep (const juce::AudioBuffer<float>& buffer,
                           const std::vector<juce::Range<double>>& seconds,
                           double sampleRate)
{
    const auto page = residency::pageSize();
    const auto numSamples = buffer.getNumSamples();
    std::vector<residency::Span> wanted;

    if (sampleRate > 0.0 && numSamples > 0)
    {
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            for (const auto& range : seconds)
            {
                const auto first = juce::jlimit (0, numSamples, (int) std::floor (range.getStart() * sampleRate));
                const auto end = juce::jlimit (0, numSamples, (int) std::ceil (range.getEnd() * sampleRate));

                if (end > first)
                    wanted.push_back (residency::pagesOf (buffer.getReadPointer (ch, first), (size_t) (end - first), page));
            }
        }
    }

    wanted = residency::merged (std::move (wanted));

    // Let go of what is no longer wanted before taking more, so the two never
    // add up to more than the system allows at once.
    for (const auto& span : residency::subtract (locked, wanted))
        unlockPages (span);

    auto stillLocked = residency::subtract (locked, residency::subtract (locked, wanted));
    auto allLocked = true;

    for (const auto& span : residency::subtract (wanted, locked))
    {
        if (lockPages (span))
            stillLocked.push_back (span);
        else
            allLocked = false;
    }

    locked = residency::merged (std::move (stillLocked));
    return allLocked;
}

void ResidentBuffer::release() noexcept
{
    for (const auto& span : locked)
        unlockPages (span);

    locked.clear();
}

size_t ResidentBuffer::getLockedBytes() const noexcept
{
    size_t bytes = 0;

    for (const auto& span : locked)
        bytes += (size_t) (span.end - span.begin);

    return bytes;
}

PeriodicThread::PeriodicThread (const char* threadName, int interval, std::function<void()> toRun)
    : name (threadName), intervalMs (interval), work (std::move (toRun))
{
}

PeriodicThread::~PeriodicThread()
{
    stop();
}

void PeriodicThread::start()
{
    const std::lock_guard<std::mutex> lock (mutex);

    if (thread.joinable())
        return;

    stopping = false;
    thread = std::thread ([this]
    {
        juce::Thread::setCurrentThreadName (name);
        std::unique_lock<std::mutex> held (mutex);

        while (! stopping)
        {
            held.unlock();
            work();
            held.lock();
            wake.wait_for (held, std::chrono::milliseconds (intervalMs), [this] { return stopping; });
        }
    });
}

void PeriodicThread::stop()
{
    std::thread finishing;

    {
        const std::lock_guard<std::mutex> lock (mutex);
        stopping = true;
        finishing = std::move (thread);
    }

    wake.notify_all();

    if (finishing.joinable())
        finishing.join();
}

bool PeriodicThread::isRunning() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return thread.joinable();
}

} // namespace opendj
