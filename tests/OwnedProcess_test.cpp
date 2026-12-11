/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#if ! defined (_WIN32)

#include <catch2/catch_test_macros.hpp>

#include "stream/OwnedProcess.h"

#include <atomic>
#include <spawn.h>
#include <thread>

extern char** environ;

using namespace opendj;

namespace
{
    std::atomic<int> signalsSent { 0 };
    std::atomic<int> signalsToTheWrongOne { 0 };
    std::atomic<pid_t> theRightOne { 0 };

    /** Stands between these tests and the real `kill`. What they are about is
        a signal to everybody, so it is counted here and never sent: a test that
        found the mistake again by making it would end the session of whoever
        ran it. */
    int carefulKill (pid_t pid, int number)
    {
        ++signalsSent;

        if (pid <= 0 || pid != theRightOne)
        {
            ++signalsToTheWrongOne;
            return -1;
        }

        return ::kill (pid, number);
    }

    pid_t start (const char* seconds)
    {
        char name[] = "/bin/sleep";
        char* arguments[] = { name, const_cast<char*> (seconds), nullptr };
        pid_t pid = 0;

        REQUIRE (::posix_spawn (&pid, name, nullptr, nullptr, arguments, environ) == 0);
        return pid;
    }

    void expect (pid_t pid)
    {
        theRightOne = pid;
        signalsSent = 0;
        signalsToTheWrongOne = 0;
    }
}

TEST_CASE ("a process that has ended is never signalled again", "[process]")
{
    const auto pid = start ("0");
    expect (pid);

    OwnedProcess process (carefulKill);
    process.adopt (pid);

    while (process.isRunning())
        std::this_thread::sleep_for (std::chrono::milliseconds (5));

    process.signal (SIGTERM);
    process.stop (std::chrono::milliseconds (10));

    REQUIRE (signalsSent == 0);
}

TEST_CASE ("nothing is signalled before there is a process, or when starting one failed", "[process]")
{
    expect (0);

    OwnedProcess process (carefulKill);
    process.signal (SIGTERM);
    process.adopt (-1);
    process.signal (SIGKILL);
    process.stop (std::chrono::milliseconds (10));

    REQUIRE_FALSE (process.isRunning());
    REQUIRE (signalsSent == 0);
}

TEST_CASE ("a process that takes no notice of being asked is made to end", "[process]")
{
    // Whatever ignores a signal goes on ignoring it as the next program.
    char shell[] = "/bin/sh", option[] = "-c", script[] = "trap '' TERM; exec sleep 30";
    char* arguments[] = { shell, option, script, nullptr };
    pid_t pid = 0;

    REQUIRE (::posix_spawn (&pid, shell, nullptr, nullptr, arguments, environ) == 0);
    expect (pid);
    std::this_thread::sleep_for (std::chrono::milliseconds (500));

    OwnedProcess process (carefulKill);
    process.adopt (pid);
    process.stop (std::chrono::milliseconds (100));

    REQUIRE_FALSE (process.isRunning());
    REQUIRE (signalsSent == 2);
    REQUIRE (signalsToTheWrongOne == 0);
}

TEST_CASE ("one thread noticing a process has ended does not mislead another stopping it", "[process]")
{
    // Another child, alive throughout: with it there, waiting for -1 in place
    // of a process finds something still running, waits in vain, and goes on to
    // kill -1.
    const auto bystander = start ("30");

    for (int i = 0; i < 40; ++i)
    {
        const auto pid = start ("0");
        expect (pid);

        OwnedProcess process (carefulKill);
        process.adopt (pid);

        std::thread noticing ([&] { while (process.isRunning()) {} });
        std::thread stopping ([&] { process.stop (std::chrono::milliseconds (30)); });
        std::thread stoppingToo ([&] { process.stop (std::chrono::milliseconds (30)); });

        noticing.join();
        stopping.join();
        stoppingToo.join();

        REQUIRE (signalsToTheWrongOne == 0);
        REQUIRE_FALSE (process.isRunning());
    }

    int status = 0;
    REQUIRE (::waitpid (bystander, &status, WNOHANG) == 0);
    REQUIRE (::kill (bystander, SIGKILL) == 0);
    REQUIRE (::waitpid (bystander, &status, 0) == bystander);
}

#endif
