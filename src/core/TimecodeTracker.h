/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "core/PlatterMotion.h"

#include <array>

namespace opendj
{

/** Which way round the point (left, right) travels when a control record plays
    forwards, drawn with left across and right up. It differs between makes of
    record, and swapping the two plugs turns it round. */
enum class TimecodeDirection
{
    clockwise,
    anticlockwise
};

/** What the tracker has to be told about the record and the cartridge, all of
    which TimecodeCalibration can find out. */
struct TimecodeSettings final
{
    /** The tone of the record in cycles a second, as it sounds on this turntable
        with the pitch at zero.

        This is where the choice between 33 and 45 comes in. The records are made
        for 33 1/3, so a turntable switched to 45 plays the tone 1.35 times as
        high, and it is the caller's business to say so by passing 1.35 times the
        record's own figure (see timecodeCarrierAt). The track then plays at its
        own speed at either setting. */
    double carrierHz = 1000.0;

    TimecodeDirection direction = TimecodeDirection::clockwise;

    /** How loud the signal has to be to count as one, as the distance of the
        point (left, right) from the middle. The default is -50 dBFS. */
    float gateLevel = 0.00316f;
};

/** Which speed the turntable is switched to. */
enum class TimecodeRpm
{
    thirtyThree,
    fortyFive
};

/** The tone a record makes at a turntable speed, from the tone it makes at
    33 1/3, which is the figure that identifies the record. */
constexpr double timecodeCarrierAt (TimecodeRpm rpm, double carrierAt33) noexcept
{
    return rpm == TimecodeRpm::fortyFive ? carrierAt33 * 1.35 : carrierAt33;
}

//==============================================================================

/** Follows a control record from the two channels of its signal, and says how
    the record moved.

    The record carries one steady tone, on the left and the right a quarter of a
    cycle apart, so the point (left, right) goes round a circle once for each
    cycle of the tone. How fast it goes round is the speed, and which way round is
    the direction. The marks that say where on the record the needle is are
    written as changes in loudness, which move the point in and out and turn it
    only a little, so nothing here needs to know how any make of record writes
    them.

    Where the signal cannot be believed for a moment, because of dust, or
    because a cartridge gives nothing as the record turns round in a scratch,
    the record is taken to carry on as it was going, and where the point has got
    to when the signal is back puts the guess right.

    Not safe from more than one thread: it belongs to the audio thread, and
    whoever owns it passes settings in and readings out. process() allocates
    nothing, locks nothing and does no I/O. */
class TimecodeTracker final
{
public:
    /** What the signal looks like, for somebody connecting a turntable. */
    enum class Signal
    {
        none,             ///< too quiet to be anything
        listening,        ///< something has just started, and is being judged
        good,             ///< a control record
        oneChannel,       ///< only the left or only the right is there
        sameOnBoth,       ///< both channels carry the same thing: hum, or a mono input
        notARecord        ///< loud enough, but not a tone going round
    };

    /** One point of the scope, left across and right up. */
    struct ScopePoint
    {
        float left = 0.0f;
        float right = 0.0f;
    };

    /** Enough points, spaced as they are, for several turns of the circle. */
    static constexpr int numScopePoints = 64;

    TimecodeTracker() noexcept;

    /** Sets the sample rate and starts afresh. */
    void prepare (double newSampleRate) noexcept;

    /** Takes effect at once. Turning the direction round starts afresh, since
        otherwise the record would seem to reverse. */
    void setSettings (const TimecodeSettings& newSettings) noexcept;
    const TimecodeSettings& getSettings() const noexcept { return settings; }

    /** Forgets the signal, as if the needle had never been down. */
    void reset() noexcept;

    /** Reads one block. Neither pointer may be null unless numSamples is 0.
        Samples that are not numbers, or are far too large to be audio, are
        treated as a moment's silence. The answer does not depend on how the
        audio is cut into blocks. */
    PlatterMotion process (const float* left, const float* right, int numSamples) noexcept;

    Signal getSignal() const noexcept;

    /** How loud the signal is now: the distance of the point (left, right) from
        the middle, smoothed. On the same scale as the gate level. */
    float getLevel() const noexcept { return (float) meterLevel; }

    /** The latest points for the scope, oldest first, with any steady offset
        already taken off. */
    void getScope (std::array<ScopePoint, numScopePoints>& points) const noexcept;

private:
    /** Where the signal has got to, from nothing to being followed. */
    enum class Stage
    {
        closed,
        settling,
        following
    };

    struct Coefficients
    {
        double highPass = 0.0;
        double quickSpeed = 0.0;
        double coherence = 0.0;
        double evidence = 0.0;
        double meter = 0.0;
        double envelopeRise = 0.0;
        double envelopeFall = 0.0;
        double fastStep = 0.0;
        double recentLevel = 0.0;

        int gateOpen = 1;
        int gateClose = 1;
        int settleWindow = 1;
        int trust = 1;
        int tick = 1;
        int scope = 1;
    };

    void processSample (double left, double right, PlatterMotion& motion) noexcept;
    void openGate() noexcept;
    void closeGate() noexcept;
    void startCoasting() noexcept;
    double coastSpeedNow() const noexcept;
    double coastStep() noexcept;
    double endCoasting (double measured) noexcept;
    double settleGap (double step) noexcept;
    void stopCoasting() noexcept;
    void startSettling() noexcept;
    void settle (double cycles) noexcept;
    void startFollowing (PlatterMotion& motion) noexcept;
    double follow (double cycles) noexcept;
    void clearEvidence() noexcept;
    void gatherEvidence (double left, double right, double level) noexcept;
    Signal judge (bool alreadyBelieved) const noexcept;
    void tick() noexcept;
    double speed() const noexcept;

    TimecodeSettings settings;
    double sampleRate = 44100.0;
    double secondsPerSample = 1.0 / 44100.0;
    Coefficients coefficients;

    // The signal with its offset taken off, and the point before this one.
    double highPassLeft = 0.0, highPassRight = 0.0;
    double lastInputLeft = 0.0, lastInputRight = 0.0;
    double lastLeft = 0.0, lastRight = 0.0;
    bool hasInput = false;
    bool hasLastPoint = false;

    // The point the sample before, whatever became of it, and the speed from one
    // to the next over a fraction of a millisecond and over two, in cycles a
    // sample.
    double previousLeft = 0.0, previousRight = 0.0;
    bool hasPreviousPoint = false;
    double fastStep = 0.0, slowStep = 0.0;

    // The speed changed faster than any hand could change it, and the point is
    // not believed until it agrees with the guess again.
    bool doubting = false;

    Stage stage = Stage::closed;
    Signal verdict = Signal::none;
    int gateCount = 0;
    int settleCount = 0;
    int settleWindows = 0;
    double settleCycles = 0.0;

    // Samples still to go before the follower's own signal is judged.
    int trustCount = 0;

    // Whether the last signal to end did so because the record stopped, rather
    // than because the needle left it.
    bool stoppedUnderNeedle = false;

    // The follower: its speed in cycles a second, and how many cycles the record
    // is ahead of it.
    double velocity = 0.0;
    double ahead = 0.0;

    // The speed over the last couple of milliseconds, in cycles a sample.
    double quickSpeed = 0.0;

    // How loud the signal has lately been, and over the last moment.
    double envelope = 0.0;
    double recentLevel = 0.0;

    // Carrying on through a gap in the signal, at this speed in cycles a second
    // and with this acceleration, for this long so far, and this far.
    bool coasting = false;
    bool resting = false;
    double coastSpeed = 0.0;
    double coastAcceleration = 0.0;
    int coastSamples = 0;
    double coastCycles = 0.0;

    // A gap the record stopped in, waiting for the next step to show which way
    // it went on: the turn across the gap, and how far was guessed.
    bool gapWaiting = false;
    double gapMeasured = 0.0;
    double gapGuessed = 0.0;
    bool gapForwards = true;

    // Running averages that say what sort of signal this is.
    double leftShare = 0.0, sharedPart = 0.0;
    double coherentX = 0.0, coherentY = 0.0, coherence = 0.0;
    double evidenceWeight = 0.0, coherenceWeight = 0.0;

    int tickCount = 0;
    int ticksStill = 0;
    bool turning = false;
    bool steady = false;
    int steadyTicks = 0;
    double averageSpeed = 0.0;

    double meterLevel = 0.0;
    std::array<ScopePoint, numScopePoints> scope {};
    int scopePosition = 0;
    int scopeCount = 0;
};

//==============================================================================

/** Works out the settings for a record by listening to it for two seconds, while
    it plays forwards with the pitch at zero.

    Not safe from more than one thread, like the tracker: it is fed the same audio
    on the same thread. process() allocates nothing, locks nothing and does no
    I/O. */
class TimecodeCalibration final
{
public:
    static constexpr double secondsNeeded = 2.0;

    enum class Outcome
    {
        idle,             ///< never started
        listening,        ///< not finished yet
        found,            ///< the settings below are good
        silence,          ///< nothing is arriving
        oneChannel,       ///< only the left or only the right is arriving
        sameOnBoth,       ///< both channels carry the same thing: hum, or a mono input
        noise,            ///< something is arriving, but not one steady tone
        traktorMk2,       ///< a record of a kind that cannot be followed yet
        unknownCarrier    ///< a steady tone, but no record known here makes it
    };

    struct Result
    {
        Outcome outcome = Outcome::idle;

        /** What was heard, put back to 33 1/3, whether or not it is a tone we
            know. 0 when there was no steady tone. Worth showing when the outcome
            is unknownCarrier, since it usually means the pitch is not at zero or
            the turntable is at the other speed. */
        double measuredHz = 0.0;

        /** How loud the signal is, on the same scale as the gate level. */
        float level = 0.0f;

        /** The record's own tone at 33 1/3, its direction, and a gate 30 dB below
            its level. Only when found. The tone is the round figure rather than
            the measured one, so the error of one turntable's pitch is not stored
            as a property of the record. At 45 it still has to go through
            timecodeCarrierAt before it reaches the tracker. */
        double carrierAt33 = 0.0;
        TimecodeDirection direction = TimecodeDirection::clockwise;
        float gateLevel = 0.0f;
    };

    /** Starts listening. The speed the turntable is at has to be told rather than
        guessed: an ordinary record at 45 sounds close to a different make at 33. */
    void start (double newSampleRate, TimecodeRpm newRpm) noexcept;

    /** Stops listening and forgets what it heard. */
    void cancel() noexcept { result = {}; }

    /** Listens to one block. Neither pointer may be null unless numSamples is 0. */
    void process (const float* left, const float* right, int numSamples) noexcept;

    bool isListening() const noexcept { return result.outcome == Outcome::listening; }

    /** From 0 to 1, for a progress bar. */
    float getProgress() const noexcept;

    const Result& getResult() const noexcept { return result; }

private:
    static constexpr int numWindows = 200;

    void finish() noexcept;

    Result result;
    TimecodeRpm rpm = TimecodeRpm::thirtyThree;
    double sampleRate = 44100.0;
    double highPass = 0.0;

    double highPassLeft = 0.0, highPassRight = 0.0;
    double lastInputLeft = 0.0, lastInputRight = 0.0;
    double lastLeft = 0.0, lastRight = 0.0;
    bool hasInput = false;
    bool hasLastPoint = false;

    int samplesToSkip = 0;
    int samplesPerWindow = 1;
    int sampleInWindow = 0;
    int window = 0;
    double windowCycles = 0.0;
    std::array<double, numWindows> windowRates {};

    double leftPower = 0.0, rightPower = 0.0, sharedPower = 0.0;
    double levelTotal = 0.0;
};

} // namespace opendj
