/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#if ! defined (_WIN32)

#include <cerrno>
#include <chrono>
#include <csignal>
#include <mutex>
#include <thread>

#include <sys/types.h>
#include <sys/wait.h>

namespace opendj
{

/** A program this one has started, and the only way it is ever waited for or
    signalled. Any thread.

    The number of a process that has gone must never be used again. To `kill`
    and `waitpid` -1 is not nobody: it is everybody, and kill (-1, SIGKILL) ends
    every process the user has, the desktop included. One thread noticing that
    ffmpeg had died, while another was busy stopping it, did precisely that. So
    the number is looked at and used under one lock, and is forgotten under that
    same lock at the moment the process is reaped. Until then the system cannot
    hand it to anyone else.
*/
class OwnedProcess
{
public:
    using Signal = int (*) (pid_t, int);

    /** `send` is `kill`, except in a test. */
    explicit OwnedProcess (Signal send = ::kill) : sendSignal (send) {}

    OwnedProcess (const OwnedProcess&) = delete;
    OwnedProcess& operator= (const OwnedProcess&) = delete;

    /** Takes charge of a child that has just been started. */
    void adopt (pid_t child)
    {
        const std::lock_guard<std::mutex> lock (mutex);
        pid = child > 0 ? child : none;
    }

    /** Reaps it if it has ended. */
    bool isRunning()
    {
        const std::lock_guard<std::mutex> lock (mutex);

        if (pid == none)
            return false;

        int status = 0;
        const auto result = ::waitpid (pid, &status, WNOHANG);

        if (result == 0 || (result < 0 && errno == EINTR))
            return true;

        pid = none;
        return false;
    }

    /** Sends it a signal, or does nothing when it is no longer there. */
    void signal (int number)
    {
        const std::lock_guard<std::mutex> lock (mutex);

        if (pid != none)
            sendSignal (pid, number);
    }

    /** Asks it to end, insists if it has not within the time given, and
        returns once it has. */
    void stop (std::chrono::milliseconds grace)
    {
        if (! isRunning())
            return;

        signal (SIGTERM);

        const auto deadline = std::chrono::steady_clock::now() + grace;
        auto insisted = false;

        while (isRunning())
        {
            if (! insisted && std::chrono::steady_clock::now() >= deadline)
            {
                signal (SIGKILL);
                insisted = true;
            }

            std::this_thread::sleep_for (std::chrono::milliseconds (20));
        }
    }

private:
    static constexpr pid_t none = 0;

    Signal sendSignal;
    std::mutex mutex;
    pid_t pid = none;
};

} // namespace opendj

#endif
