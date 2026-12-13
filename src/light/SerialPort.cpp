/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "light/SerialPort.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#else
 #include <cerrno>
 #include <fcntl.h>
 #include <poll.h>
 #include <sys/ioctl.h>
 #include <termios.h>
 #include <unistd.h>
#endif

namespace opendj
{

#if JUCE_WINDOWS

juce::StringArray SerialPort::findPorts()
{
    juce::StringArray ports;
    wchar_t target[1024];

    for (int i = 1; i <= 64; ++i)
        if (const auto name = "COM" + juce::String (i); QueryDosDeviceW (name.toWideCharPointer(), target, 1024) != 0)
            ports.add (name);

    return ports;
}

bool SerialPort::open (const juce::String& port)
{
    close();

    // The only names there are, so that nothing else on the disk is opened.
    if (! port.startsWithIgnoreCase ("COM") || ! port.substring (3).containsOnly ("0123456789"))
        return false;

    const auto opened = CreateFileW (("\\\\.\\" + port).toWideCharPointer(), GENERIC_READ | GENERIC_WRITE, 0,
                                     nullptr, OPEN_EXISTING, 0, nullptr);

    if (opened == INVALID_HANDLE_VALUE)
        return false;

    handle = opened;

    DCB state {};
    state.DCBlength = sizeof (state);

    if (GetCommState (opened, &state))
    {
        state.BaudRate = CBR_57600;
        state.ByteSize = 8;
        state.Parity = NOPARITY;
        state.StopBits = ONESTOPBIT;
        state.fOutxCtsFlow = FALSE;
        state.fOutX = FALSE;
        state.fInX = FALSE;
        SetCommState (opened, &state);
    }

    COMMTIMEOUTS timeouts {};
    timeouts.WriteTotalTimeoutConstant = 200;
    SetCommTimeouts (opened, &timeouts);
    return true;
}

void SerialPort::close()
{
    if (handle != nullptr)
        CloseHandle (static_cast<HANDLE> (handle));

    handle = nullptr;
}

bool SerialPort::write (const void* data, size_t size)
{
    DWORD written = 0;
    return handle != nullptr
        && WriteFile (static_cast<HANDLE> (handle), data, (DWORD) size, &written, nullptr) != 0
        && written == size;
}

#else

juce::StringArray SerialPort::findPorts()
{
    juce::StringArray ports;
    const juce::File devices ("/dev");

   #if JUCE_MAC
    const char* patterns[] = { "cu.usbserial*", "cu.usbmodem*" };
   #else
    const char* patterns[] = { "ttyUSB*", "ttyACM*" };
   #endif

    // Anything at all, since what is in there is neither a file nor a folder.
    for (const auto* pattern : patterns)
        for (const auto& port : devices.findChildFiles (juce::File::findFilesAndDirectories, false, pattern))
            ports.add (port.getFullPathName());

    ports.sort (true);
    return ports;
}

bool SerialPort::open (const juce::String& port)
{
    close();

    const auto opened = ::open (port.toRawUTF8(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);

    if (opened < 0)
        return false;

    termios settings {};

    // A name typed wrong must not end with somebody's file written over.
    if (::isatty (opened) == 0 || ::tcgetattr (opened, &settings) != 0)
    {
        ::close (opened);
        return false;
    }

    ::cfmakeraw (&settings);
    settings.c_cflag |= CLOCAL | CREAD;
    ::cfsetspeed (&settings, B57600);
    ::tcsetattr (opened, TCSANOW, &settings);
    ::ioctl (opened, TIOCEXCL);

    handle = opened;
    return true;
}

void SerialPort::close()
{
    if (handle >= 0)
    {
        ::tcflush (handle, TCOFLUSH);
        ::close (handle);
    }

    handle = -1;
}

bool SerialPort::write (const void* data, size_t size)
{
    if (handle < 0)
        return false;

    const auto* next = static_cast<const char*> (data);
    const auto giveUp = juce::Time::getMillisecondCounter() + 200;

    while (size > 0)
    {
        const auto written = ::write (handle, next, size);

        if (written > 0)
        {
            next += written;
            size -= (size_t) written;
            continue;
        }

        if (written < 0 && errno != EAGAIN && errno != EINTR)
            return false;

        const auto left = (int) (giveUp - juce::Time::getMillisecondCounter());

        if (left <= 0)
            return false;

        pollfd ready { handle, POLLOUT, 0 };
        ::poll (&ready, 1, left);
    }

    return true;
}

#endif

} // namespace opendj
