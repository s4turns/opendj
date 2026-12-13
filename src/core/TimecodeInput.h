/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/PlatterMotion.h"
#include "core/TimecodeTracker.h"

#include <array>
#include <atomic>

namespace opendj
{

/** The turntable that drives one deck: which inputs it arrives on, what
    record is on it, and what it is doing now.

    Settings and readings are safe from any thread, and the reading and
    calibrating happen on the audio thread, in process(). Whether the record
    actually moves the deck is the deck's own setting, so that the deck can
    refuse what does not make sense on a record.
*/
class TimecodeInput final
{
public:
    static constexpr int numScopePoints = TimecodeTracker::numScopePoints;

    /** Which pair of the device's active inputs the turntable is on, counted as
        the mic counts them: 0 is the first two. A pair the device does not have
        is no record at all. */
    void setInputPair (int pairIndex) noexcept;
    int getInputPair() const noexcept { return inputPair.load (std::memory_order_relaxed); }

    void setRpm (TimecodeRpm newRpm) noexcept;
    TimecodeRpm getRpm() const noexcept { return rpm.load (std::memory_order_relaxed); }

    /** The record, as calibration finds it: its tone at 33 1/3, which way round
        it goes, and how loud a signal has to be to count. Out of range figures
        are brought into range. */
    void setRecord (double carrierAt33, TimecodeDirection direction, float gateLevel) noexcept;
    double getCarrierAt33() const noexcept { return carrier.load (std::memory_order_relaxed); }
    TimecodeDirection getDirection() const noexcept { return direction.load (std::memory_order_relaxed); }
    float getGateLevel() const noexcept { return gate.load (std::memory_order_relaxed); }

    /** Somebody is looking at the meter and the scope, so the signal is read
        even while the deck is not on the record. */
    void setWatched (bool isWatched) noexcept { watched.store (isWatched, std::memory_order_relaxed); }

    //==========================================================================
    // Calibration

    /** Listens to the record for two seconds, as it plays forwards with the
        pitch at zero, at the speed set with setRpm. Message thread. */
    void startCalibration() noexcept;
    void cancelCalibration() noexcept;

    struct Calibration
    {
        TimecodeCalibration::Result result;
        float progress = 0.0f;
    };

    /** How the last calibration went, or is going. */
    Calibration getCalibration() const noexcept;

    /** Takes on what the last calibration found, if it found a record. */
    bool applyCalibration() noexcept;

    //==========================================================================
    // Readings

    TimecodeTracker::Signal getSignal() const noexcept { return signal.load (std::memory_order_relaxed); }
    float getLevel() const noexcept { return level.load (std::memory_order_relaxed); }

    /** The record's speed, 1 being its own, as of the last block. 0 without a
        signal. */
    double getSpeed() const noexcept { return speed.load (std::memory_order_relaxed); }

    /** Whether the record has a signal, or did a moment ago. */
    bool isPresent() const noexcept { return present.load (std::memory_order_relaxed); }

    void getScope (std::array<TimecodeTracker::ScopePoint, numScopePoints>& points) const noexcept;

    //==========================================================================
    // Audio thread

    void prepare (double sampleRate) noexcept;

    /** Reads the turntable from this block's active inputs. Cheap and silent
        when nobody needs it: not driving a deck, not watched and not
        calibrating. */
    PlatterMotion process (const float* const* inputs, int numInputs, int numSamples, bool driving) noexcept;

private:
    void changed() noexcept { settingsVersion.fetch_add (1, std::memory_order_release); }
    void publish (const PlatterMotion& motion) noexcept;
    void publishCalibration() noexcept;
    void quieten() noexcept;

    std::atomic<int> inputPair { 0 };
    std::atomic<TimecodeRpm> rpm { TimecodeRpm::thirtyThree };
    std::atomic<double> carrier { 1000.0 };
    std::atomic<TimecodeDirection> direction { TimecodeDirection::clockwise };
    std::atomic<float> gate { TimecodeSettings{}.gateLevel };
    std::atomic<int> settingsVersion { 0 };
    std::atomic<bool> watched { false };

    enum class Asked { nothing, start, cancel };
    std::atomic<Asked> calibrationAsked { Asked::nothing };

    // Written by the audio thread field by field, then the outcome last, with
    // release, so whoever sees the outcome sees the rest.
    std::atomic<TimecodeCalibration::Outcome> calibrationOutcome { TimecodeCalibration::Outcome::idle };
    std::atomic<double> calibrationMeasured { 0.0 };
    std::atomic<float> calibrationLevel { 0.0f };
    std::atomic<double> calibrationCarrier { 0.0 };
    std::atomic<TimecodeDirection> calibrationDirection { TimecodeDirection::clockwise };
    std::atomic<float> calibrationGate { 0.0f };
    std::atomic<float> calibrationProgress { 0.0f };

    std::atomic<TimecodeTracker::Signal> signal { TimecodeTracker::Signal::none };
    std::atomic<float> level { 0.0f };
    std::atomic<double> speed { 0.0 };
    std::atomic<bool> present { false };
    std::array<std::atomic<float>, (size_t) numScopePoints * 2> scope {};

    // Audio thread only.
    TimecodeTracker tracker;
    TimecodeCalibration calibration;
    double preparedSampleRate = 44100.0;
    int appliedVersion = -1;
    bool reading = false;
    std::array<TimecodeTracker::ScopePoint, numScopePoints> scopeScratch {};
};

} // namespace opendj
