/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "light/LightController.h"

#include "core/BrokenPipe.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace opendj
{

namespace
{
    /** As often as DMX goes round. */
    constexpr int frameMs = 25;
    constexpr juce::uint32 retryMs = 2000;

    /** One frame that does not get there is not worth a dark stage. */
    constexpr juce::uint32 patienceMs = 1000;
}

void LightLevels::prepare (double sampleRate) noexcept
{
    const auto amount = [sampleRate] (double frequency)
    {
        return (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * frequency / juce::jmax (1.0, sampleRate)));
    };

    lowAmount.store (amount (150.0), std::memory_order_relaxed);
    highAmount.store (amount (2500.0), std::memory_order_relaxed);
}

void LightLevels::write (const juce::AudioBuffer<float>& master, int numSamples) noexcept
{
    const auto low = lowAmount.load (std::memory_order_relaxed);
    const auto high = highAmount.load (std::memory_order_relaxed);
    const auto* left = master.getReadPointer (0);
    const auto* right = master.getReadPointer (juce::jmin (1, master.getNumChannels() - 1));

    std::array<float, 3> loud {};

    for (int i = 0; i < numSamples; ++i)
    {
        const auto sample = 0.5f * (left[i] + right[i]);
        lowState += low * (sample - lowState);
        highState += high * (sample - highState);

        loud[0] = juce::jmax (loud[0], std::abs (lowState));
        loud[1] = juce::jmax (loud[1], std::abs (highState - lowState));
        loud[2] = juce::jmax (loud[2], std::abs (sample - highState));
    }

    // One bad number would otherwise go round for ever.
    if (! std::isfinite (lowState) || ! std::isfinite (highState))
    {
        lowState = highState = 0.0f;
        return;
    }

    for (size_t band = 0; band < 3; ++band)
    {
        auto so = peaks[band].load (std::memory_order_relaxed);

        while (so < loud[band] && ! peaks[band].compare_exchange_weak (so, loud[band], std::memory_order_relaxed))
        {
        }
    }
}

std::array<float, 3> LightLevels::take (double seconds) noexcept
{
    for (size_t band = 0; band < 3; ++band)
    {
        const auto peak = peaks[band].exchange (0.0f, std::memory_order_relaxed);

        // Quiet passages come up over ten seconds or so; silence stays dark.
        loudest[band] = juce::jmax (peak, loudest[band] * (float) std::exp (-seconds / 10.0), 0.02f);

        const auto level = peak / loudest[band];
        shown[band] = juce::jmax (level < 0.1f ? 0.0f : level, shown[band] - (float) (seconds * 3.0));
    }

    return shown;
}

//==============================================================================

LightController::LightController (std::function<BeatPosition (double)> position)
    : juce::Thread ("Lights"), findPosition (std::move (position))
{
}

LightController::~LightController()
{
    stop();
}

void LightController::stop()
{
    stopThread (-1);
    listening.store (false, std::memory_order_relaxed);

    std::unique_ptr<Os2lClient> old;

    {
        std::lock_guard<std::mutex> lock (mutex);
        old = std::move (client);
    }

    // All of them ask this where the music is, so now they are waited for.
    old.reset();
    retired.clear();
}

void LightController::retire (std::unique_ptr<Os2lClient> old)
{
    if (old == nullptr)
        return;

    retired.erase (std::remove_if (retired.begin(), retired.end(), [] (const auto& done)
    {
        return done.wait_for (std::chrono::seconds (0)) == std::future_status::ready;
    }), retired.end());

    retired.push_back (std::async (std::launch::async, [gone = std::move (old)]() mutable { gone.reset(); }));
}

LightSettings LightController::getSettings() const
{
    std::lock_guard<std::mutex> lock (mutex);
    return settings;
}

void LightController::apply (const LightSettings& newSettings)
{
    std::unique_ptr<Os2lClient> old;
    const auto newAddress = newSettings.os2lAddress.trim();
    auto reconnect = false;

    {
        std::lock_guard<std::mutex> lock (mutex);

        reconnect = newSettings.os2l != (client != nullptr)
                 || (newSettings.os2l && newAddress != settings.os2lAddress.trim());

        if (newSettings.connection != settings.connection || newSettings.address != settings.address
            || newSettings.universe != settings.universe || newSettings.serialPort != settings.serialPort)
            ++outputVersion;

        settings = newSettings;

        if (juce::Uuid (settings.sourceId).isNull())
            settings.sourceId = juce::Uuid().toString();

        if (reconnect)
            old = std::move (client);
    }

    retire (std::move (old));

    if (reconnect && newSettings.os2l)
    {
        auto fresh = std::make_unique<Os2lClient> (newAddress, [this]
        {
            double lead = 0.0;

            {
                std::lock_guard<std::mutex> lock (mutex);
                lead = settings.leadMs;
            }

            return findPosition (lead / 1000.0);
        });

        std::lock_guard<std::mutex> lock (mutex);
        client = std::move (fresh);
    }

    if (newSettings.dmx && ! isThreadRunning())
    {
        listening.store (true, std::memory_order_relaxed);
        startThread();
    }
    else if (! newSettings.dmx && isThreadRunning())
    {
        stopThread (-1);
        listening.store (false, std::memory_order_relaxed);
    }
}

void LightController::setBrightness (float brightness)
{
    std::lock_guard<std::mutex> lock (mutex);
    settings.brightness = juce::jlimit (0.0f, 1.0f, brightness);
}

void LightController::setProgram (LightProgram program)
{
    std::lock_guard<std::mutex> lock (mutex);
    settings.program = program;
}

void LightController::pressButton (int button, bool down)
{
    if (! juce::isPositiveAndBelow (button, LightSettings::numButtons))
        return;

    std::lock_guard<std::mutex> lock (mutex);

    if (client != nullptr)
        client->pressButton (settings.buttons[(size_t) button], down);
}

void LightController::sendCommand (int command, float value)
{
    std::lock_guard<std::mutex> lock (mutex);

    // From 1, as they are counted everywhere somebody can see.
    if (client != nullptr)
        client->sendCommand (command + 1, value * 100.0);
}

bool LightController::isButtonLit (int button) const
{
    std::lock_guard<std::mutex> lock (mutex);
    return client != nullptr && juce::isPositiveAndBelow (button, LightSettings::numButtons)
        && client->isLit (settings.buttons[(size_t) button]);
}

bool LightController::isOs2lConnected() const
{
    std::lock_guard<std::mutex> lock (mutex);
    return client != nullptr && client->isConnected();
}

juce::String LightController::getOs2lStatus() const
{
    std::lock_guard<std::mutex> lock (mutex);
    return client != nullptr ? client->getStatus() : juce::String ("Off.");
}

juce::String LightController::getDmxStatus() const
{
    std::lock_guard<std::mutex> lock (mutex);
    return settings.dmx ? dmxStatus : juce::String ("Off.");
}

void LightController::setDmxStatus (const juce::String& text)
{
    std::lock_guard<std::mutex> lock (mutex);
    dmxStatus = text;
}

std::vector<LightColour> LightController::getShown() const
{
    std::lock_guard<std::mutex> lock (mutex);
    return shown;
}

void LightController::run()
{
    ignoreBrokenPipes();

    LightShow show;
    DmxFrame frame {};
    std::vector<LightColour> colours;
    std::unique_ptr<DmxOutput> output;
    auto version = -1;
    auto nextTry = juce::Time::getMillisecondCounter();
    auto lastSent = nextTry;
    auto lastTime = juce::Time::getMillisecondCounterHiRes();

    const auto lose = [&] (const juce::String& why)
    {
        output.reset();
        dmxConnected.store (false, std::memory_order_relaxed);
        setDmxStatus (why);
        nextTry = juce::Time::getMillisecondCounter() + retryMs;
    };

    while (! threadShouldExit())
    {
        const auto startTime = juce::Time::getMillisecondCounterHiRes();
        const auto seconds = (startTime - lastTime) / 1000.0;
        lastTime = startTime;

        LightSettings now;
        auto newVersion = 0;

        {
            std::lock_guard<std::mutex> lock (mutex);
            now = settings;
            newVersion = outputVersion;
        }

        if (newVersion != version)
        {
            if (output != nullptr)
                output->goDark();

            output.reset();
            version = newVersion;
            nextTry = juce::Time::getMillisecondCounter();
        }

        if (output == nullptr && juce::Time::getMillisecondCounter() - nextTry < 0x80000000u)
        {
            juce::String error;
            output = DmxOutput::open (now, error);

            if (output == nullptr)
                lose (error);
            else
            {
                lastSent = juce::Time::getMillisecondCounter();
                dmxConnected.store (true, std::memory_order_relaxed);
                setDmxStatus ("Sending " + output->describe() + ".");
            }
        }

        LightMusic music;
        music.position = findPosition (now.leadMs / 1000.0);
        music.levels = levels.take (seconds);
        show.render (now, music, isBlackout(), seconds, frame, colours);

        {
            std::lock_guard<std::mutex> lock (mutex);
            shown = colours;
        }

        if (output != nullptr && output->send (frame))
            lastSent = juce::Time::getMillisecondCounter();
        else if (output != nullptr && juce::Time::getMillisecondCounter() - lastSent > patienceMs)
            lose (now.connection == DmxConnection::usbPro ? "The USB interface does not answer."
                                                          : "The network cannot be reached.");

        wait (juce::jmax (1, frameMs - (int) (juce::Time::getMillisecondCounterHiRes() - startTime)));
    }

    if (output != nullptr)
        output->goDark();

    dmxConnected.store (false, std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock (mutex);
    shown.clear();
}

} // namespace opendj
