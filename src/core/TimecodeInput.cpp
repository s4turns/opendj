/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/TimecodeInput.h"

#include <algorithm>
#include <cmath>

namespace opendj
{

void TimecodeInput::setInputPair (int pairIndex) noexcept
{
    inputPair.store (std::clamp (pairIndex, 0, 63), std::memory_order_relaxed);
}

void TimecodeInput::setRpm (TimecodeRpm newRpm) noexcept
{
    rpm.store (newRpm, std::memory_order_relaxed);
    changed();
}

void TimecodeInput::setRecord (double carrierAt33, TimecodeDirection newDirection, float gateLevel) noexcept
{
    // The tones of the records there are lie between 1 and 3 kHz; anything else
    // is a slip of the hand or a damaged settings file.
    carrier.store (std::isfinite (carrierAt33) ? std::clamp (carrierAt33, 500.0, 4000.0) : 1000.0,
                   std::memory_order_relaxed);
    direction.store (newDirection, std::memory_order_relaxed);
    gate.store (std::isfinite (gateLevel) ? std::clamp (gateLevel, 0.0001f, 0.5f) : TimecodeSettings{}.gateLevel,
                std::memory_order_relaxed);
    changed();
}

void TimecodeInput::startCalibration() noexcept
{
    calibrationProgress.store (0.0f, std::memory_order_relaxed);
    calibrationOutcome.store (TimecodeCalibration::Outcome::listening, std::memory_order_release);
    calibrationAsked.store (Asked::start, std::memory_order_release);
}

void TimecodeInput::cancelCalibration() noexcept
{
    calibrationAsked.store (Asked::cancel, std::memory_order_release);
    calibrationOutcome.store (TimecodeCalibration::Outcome::idle, std::memory_order_release);
}

TimecodeInput::Calibration TimecodeInput::getCalibration() const noexcept
{
    Calibration now;
    now.result.outcome = calibrationOutcome.load (std::memory_order_acquire);
    now.result.measuredHz = calibrationMeasured.load (std::memory_order_relaxed);
    now.result.level = calibrationLevel.load (std::memory_order_relaxed);
    now.result.carrierAt33 = calibrationCarrier.load (std::memory_order_relaxed);
    now.result.direction = calibrationDirection.load (std::memory_order_relaxed);
    now.result.gateLevel = calibrationGate.load (std::memory_order_relaxed);
    now.progress = calibrationProgress.load (std::memory_order_relaxed);
    return now;
}

bool TimecodeInput::applyCalibration() noexcept
{
    const auto found = getCalibration().result;

    if (found.outcome != TimecodeCalibration::Outcome::found)
        return false;

    setRecord (found.carrierAt33, found.direction, found.gateLevel);
    return true;
}

void TimecodeInput::getScope (std::array<TimecodeTracker::ScopePoint, numScopePoints>& points) const noexcept
{
    for (size_t i = 0; i < points.size(); ++i)
    {
        points[i].left = scope[2 * i].load (std::memory_order_relaxed);
        points[i].right = scope[2 * i + 1].load (std::memory_order_relaxed);
    }
}

void TimecodeInput::prepare (double sampleRate) noexcept
{
    preparedSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    tracker.prepare (preparedSampleRate);
    appliedVersion = -1;
    reading = false;

    // A calibration that was half way through heard another sample rate.
    if (calibration.isListening())
        calibration.start (preparedSampleRate, rpm.load (std::memory_order_relaxed));
}

PlatterMotion TimecodeInput::process (const float* const* inputs, int numInputs, int numSamples, bool driving) noexcept
{
    switch (calibrationAsked.exchange (Asked::nothing, std::memory_order_acquire))
    {
        // The outcome is written again here, after whatever the last block
        // published, so a calibration that finished just as this one was asked
        // for cannot leave its answer showing.
        case Asked::start:
            calibration.start (preparedSampleRate, rpm.load (std::memory_order_relaxed));
            calibrationOutcome.store (TimecodeCalibration::Outcome::listening, std::memory_order_release);
            break;

        case Asked::cancel:
            calibration.cancel();
            calibrationOutcome.store (TimecodeCalibration::Outcome::idle, std::memory_order_release);
            break;

        case Asked::nothing:
            break;
    }

    const auto calibrating = calibration.isListening();

    if (! driving && ! calibrating && ! watched.load (std::memory_order_relaxed))
    {
        // Nothing would see it, so nothing is spent on it, and the next time it
        // is wanted it starts from a needle drop rather than from stale motion.
        if (reading)
        {
            tracker.reset();
            quieten();
            reading = false;
        }

        return {};
    }

    reading = true;

    if (const auto version = settingsVersion.load (std::memory_order_acquire); version != appliedVersion)
    {
        TimecodeSettings settings;
        settings.carrierHz = timecodeCarrierAt (rpm.load (std::memory_order_relaxed), carrier.load (std::memory_order_relaxed));
        settings.direction = direction.load (std::memory_order_relaxed);
        settings.gateLevel = gate.load (std::memory_order_relaxed);
        tracker.setSettings (settings);
        appliedVersion = version;
    }

    // Counted as the mic counts them: the pair is the Nth and N+1th of the
    // inputs that are there.
    const auto first = 2 * inputPair.load (std::memory_order_relaxed);
    const float* left = nullptr;
    const float* right = nullptr;

    if (inputs != nullptr && numSamples > 0)
    {
        auto active = 0;

        for (int ch = 0; ch < numInputs && right == nullptr; ++ch)
        {
            if (inputs[ch] == nullptr)
                continue;

            if (active == first)
                left = inputs[ch];
            else if (active == first + 1)
                right = inputs[ch];

            ++active;
        }
    }

    if (left == nullptr || right == nullptr)
    {
        // No such pair: the same as the needle up, and no crash.
        tracker.reset();
        quieten();

        if (calibrating)
        {
            calibration.cancel();
            calibrationOutcome.store (TimecodeCalibration::Outcome::silence, std::memory_order_release);
        }

        return {};
    }

    const auto motion = tracker.process (left, right, numSamples);

    if (calibrating)
    {
        calibration.process (left, right, numSamples);
        publishCalibration();
    }

    publish (motion);
    return motion;
}

void TimecodeInput::publish (const PlatterMotion& motion) noexcept
{
    signal.store (tracker.getSignal(), std::memory_order_relaxed);
    level.store (tracker.getLevel(), std::memory_order_relaxed);
    speed.store (motion.present ? motion.endSpeed : 0.0, std::memory_order_relaxed);
    present.store (motion.present || motion.turning, std::memory_order_relaxed);

    if (! watched.load (std::memory_order_relaxed))
        return;

    tracker.getScope (scopeScratch);

    for (size_t i = 0; i < scopeScratch.size(); ++i)
    {
        scope[2 * i].store (scopeScratch[i].left, std::memory_order_relaxed);
        scope[2 * i + 1].store (scopeScratch[i].right, std::memory_order_relaxed);
    }
}

void TimecodeInput::publishCalibration() noexcept
{
    calibrationProgress.store (calibration.getProgress(), std::memory_order_relaxed);

    if (calibration.isListening())
        return;

    const auto& result = calibration.getResult();
    calibrationMeasured.store (result.measuredHz, std::memory_order_relaxed);
    calibrationLevel.store (result.level, std::memory_order_relaxed);
    calibrationCarrier.store (result.carrierAt33, std::memory_order_relaxed);
    calibrationDirection.store (result.direction, std::memory_order_relaxed);
    calibrationGate.store (result.gateLevel, std::memory_order_relaxed);
    calibrationOutcome.store (result.outcome, std::memory_order_release);
}

void TimecodeInput::quieten() noexcept
{
    signal.store (TimecodeTracker::Signal::none, std::memory_order_relaxed);
    level.store (0.0f, std::memory_order_relaxed);
    speed.store (0.0, std::memory_order_relaxed);
    present.store (false, std::memory_order_relaxed);

    for (auto& value : scope)
        value.store (0.0f, std::memory_order_relaxed);
}

} // namespace opendj
