/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

namespace opendj
{

/** A serial port to write to, for a DMX interface on USB. */
class SerialPort
{
public:
    SerialPort() = default;
    ~SerialPort() { close(); }

    SerialPort (const SerialPort&) = delete;
    SerialPort& operator= (const SerialPort&) = delete;

    /** The ports there are that look like they could be one. */
    static juce::StringArray findPorts();

    bool open (const juce::String& port);
    void close();

    /** Gives up after a fifth of a second. */
    bool write (const void* data, size_t size);

private:
   #if JUCE_WINDOWS
    void* handle = nullptr;
   #else
    int handle = -1;
   #endif
};

} // namespace opendj
