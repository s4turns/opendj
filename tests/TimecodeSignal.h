/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

namespace opendj::test
{

/** Evenly spread noise with a bell curve, the same on every computer: the
    standard library's own bell curve differs from one to the next. */
class Noise final
{
public:
    explicit Noise (std::uint32_t seed) : generator (seed) {}

    /** The next value, 1 being the average size in the sense of power. */
    double next()
    {
        const auto radius = std::sqrt (-2.0 * std::log (uniform()));
        return radius * std::cos (2.0 * std::numbers::pi * uniform());
    }

private:
    double uniform() { return ((double) generator() + 0.5) / 4294967296.0; }

    std::mt19937 generator;
};

//==============================================================================

/** The signal a cartridge would give from a control record of our own making.

    It is like the records on sale in every way the tracker can notice: two
    channels a quarter of a cycle apart, with a code in the loudness of each
    cycle. The code itself is ours, 20 bits long with taps at bits 0 and 17, so
    nobody's record is copied here.

    Each call to play() carries on from where the last one left the needle, and
    the audio gathers in `left` and `right`. `positions` says where the needle
    truly was at each sample, in seconds of the record, which is what a tracker
    is measured against. */
class TimecodeSignal final
{
public:
    struct Dropout
    {
        double startSeconds = 0.0;
        double endSeconds = 0.0;
    };

    struct Options
    {
        double sampleRate = 48000.0;
        double carrierHz = 1000.0;

        /** The distance of the point (left, right) from the middle at its
            loudest. */
        double loudness = 0.5;
        double leftGain = 1.0;
        double rightGain = 1.0;

        /** Surface noise this far below the signal in power, or none at 0. It is
            in the groove, so it goes quiet along with the signal in a dropout. */
        double signalToNoise = 0.0;
        std::uint32_t seed = 1;

        /** Hum, the same in both channels, and a steady offset in each. */
        double humHz = 50.0;
        double humLoudness = 0.0;
        double leftOffset = 0.0;
        double rightOffset = 0.0;

        /** The plugs in the wrong sockets. */
        bool swapped = false;

        /** A cartridge is louder the faster the groove goes past it, silent over
            a groove that stands still, and upside down when the groove runs
            backwards, since what it measures is the stylus's speed. Surface noise
            goes up and down with it. */
        bool louderWhenFaster = false;

        /** Moments with no signal, counted from the first sample. */
        std::vector<Dropout> dropouts {};
    };

    explicit TimecodeSignal (Options signalOptions) : options (std::move (signalOptions)), noise (options.seed) {}

    /** Plays on for this long at a speed that may depend on the seconds since
        this call, 1 being the record's own speed and negative backwards. */
    template <typename SpeedAt>
    void playAt (double seconds, SpeedAt&& speedAt)
    {
        const auto numSamples = (int) std::lround (seconds * options.sampleRate);

        for (int i = 0; i < numSamples; ++i)
            addSample (speedAt ((double) i / options.sampleRate));
    }

    void play (double seconds, double speed = 1.0)
    {
        playAt (seconds, [speed] (double) { return speed; });
    }

    int getNumSamples() const noexcept { return (int) left.size(); }

    std::vector<float> left, right;
    std::vector<double> positions;

private:
    /** The code, one bit to a cycle, worked out once and read backwards as
        easily as forwards. */
    static bool bitAt (std::int64_t cycle)
    {
        static const auto bits = []
        {
            constexpr std::uint32_t taps = (1u << 17) | 1u;
            std::vector<bool> code ((size_t) (1 << 20) - 1);
            std::uint32_t state = 1;

            for (size_t i = 0; i < code.size(); ++i)
            {
                code[i] = (state & 1u) != 0;

                const auto tapped = state & taps;
                const auto parity = ((tapped >> 17) ^ tapped) & 1u;
                state = (state >> 1) | (parity << 19);
            }

            return code;
        }();

        const auto length = (std::int64_t) bits.size();
        return bits[(size_t) (((cycle % length) + length) % length)];
    }

    void addSample (double speed)
    {
        const auto seconds = (double) left.size() / options.sampleRate;

        position += speed / options.sampleRate;

        const auto cycles = position * options.carrierHz;
        const auto angle = 2.0 * std::numbers::pi * (cycles - std::floor (cycles));
        auto size = bitAt ((std::int64_t) std::floor (cycles)) ? 1.0 : 1.0 - 0.25 * (1.0 - std::cos (angle));

        if (options.louderWhenFaster)
            size *= speed;

        auto l = -std::cos (angle) * size * options.loudness * options.leftGain;
        auto r = std::sin (angle) * size * options.loudness * options.rightGain;

        if (options.signalToNoise > 0.0)
        {
            const auto perChannel = options.loudness * std::sqrt (0.5) * std::pow (10.0, options.signalToNoise / -20.0)
                                  * (options.louderWhenFaster ? std::abs (speed) : 1.0);
            l += perChannel * noise.next();
            r += perChannel * noise.next();
        }

        for (const auto& dropout : options.dropouts)
            if (seconds >= dropout.startSeconds && seconds < dropout.endSeconds)
                l = r = 0.0;

        if (options.swapped)
            std::swap (l, r);

        const auto hum = options.humLoudness * std::sin (2.0 * std::numbers::pi * options.humHz * seconds);

        left.push_back ((float) (l + hum + options.leftOffset));
        right.push_back ((float) (r + hum + options.rightOffset));
        positions.push_back (position);
    }

    Options options;
    Noise noise;

    // Well into the record, so it can be played backwards from the start.
    double position = 100.0;
};

} // namespace opendj::test
