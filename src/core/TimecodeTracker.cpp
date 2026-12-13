/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/TimecodeTracker.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace opendj
{

namespace
{
    constexpr double twoPi = 2.0 * std::numbers::pi;

    // Takes off any steady offset, and the slow wander that a code written in
    // the loudness of each cycle puts into a channel when the record changes
    // speed. The same filter on both channels moves them both by the same part
    // of a cycle, so it leaves the quarter cycle between them alone. It is not
    // higher because a filter remembers the signal it has just had: when a
    // record stops or turns round, the signal fades to nothing and that memory
    // is all that is left, and the higher the filter, the bigger it is. Rumble
    // is left to the follower, which does not mind it while it is quieter than
    // the record.
    constexpr double highPassHz = 20.0;

    // How quickly the follower answers, in radians a second, and how much it is
    // damped. Higher follows a scratch more closely; lower lets less surface
    // noise through to the speed. Not yet tried on a real record.
    constexpr double followerBandwidth = 250.0;
    constexpr double followerDamping = 0.707;
    constexpr double followerPull = 2.0 * followerDamping * followerBandwidth;
    constexpr double followerPush = followerBandwidth * followerBandwidth;

    // The signal has to stay above the gate this long to count, and below half
    // of it this long to be over. The second is long enough to sit out a speck
    // of dust.
    constexpr double gateOpenSeconds = 0.005;
    constexpr double gateCloseSeconds = 0.02;
    constexpr double gateCloseRatio = 0.5;

    // One sample on the wrong side of the gate takes back this many on the right
    // side. Crackle in a silent groove then cannot hold the gate open, nor a
    // single noisy sample keep it shut.
    constexpr int gateTakeBack = 4;

    // A needle coming down thumps. The first window is thrown away, and each one
    // after it measures the speed the follower is started at, so that the track
    // comes in at full speed instead of winding up to it.
    constexpr double settleWindowSeconds = 0.01;
    constexpr int settleWindowsNeeded = 3;

    // A record that stops under the needle falls silent too. When it was going
    // this slowly, what comes next is taken to be the same record moving off,
    // and followed at once: waiting for it to settle would lose the start of the
    // movement every time a DJ lets go of a record.
    constexpr double stoppedSpeed = 0.25;

    // Faster than this, a record cannot be in the middle of turning round.
    constexpr double flipSpeed = 0.2;

    // How long the follower is believed before its signal is judged again.
    constexpr double trustSeconds = 0.1;

    // The speed over the last couple of milliseconds: what a step is judged
    // against, and what the follower starts at when a record moves off from a
    // standstill.
    constexpr double quickSpeedSeconds = 0.002;

    // A signal a twentieth as loud as it has lately been is mostly noise or the
    // filter's memory, whatever the gate says, and where it points is not
    // believed. Higher makes the gaps in a scratch longer, and the guess across
    // them worse; lower lets noise through. The level it is compared with rises
    // over a few milliseconds, so one loud click does not lift it, and falls
    // over a tenth of a second, so the moment in a scratch when the record turns
    // round is well below it.
    constexpr double leastOfEnvelope = 0.05;
    constexpr double envelopeRiseSeconds = 0.005;
    constexpr double envelopeFallSeconds = 0.1;

    // The fastest a record is believed to speed up or slow down, in its own
    // speed a second: a scratch from twice backwards to four times forwards,
    // twelve times a second, reaches about 230. It is measured over the time
    // below against the speed of the last two milliseconds.
    //
    // Only a change of more than a share of the speed counts, since the quieter
    // cycles of the code bend the circle a little on every turn, and at speed
    // that alone can look like a hard change of speed.
    constexpr double fastestAcceleration = 300.0;
    constexpr double largestChange = 0.3;
    constexpr double fastStepSeconds = 0.00025;

    // A level this much below its last half millisecond has fallen away, not
    // faded.
    constexpr double suddenFall = 0.25;
    constexpr double recentLevelSeconds = 0.0005;

    // Slower than this, a change too sudden to believe is let pass once it is
    // over.
    constexpr double doubtSpeed = 0.5;

    // How near the guess the point has to be going, after that, as a share of
    // the guessed speed plus the record's own.
    constexpr double agreement = 0.15;

    // Over what time the signal is judged, and over what time the follower has
    // to agree with it. The second is short so that a hard scratch, which the
    // follower lags behind, still counts as agreement.
    constexpr double evidenceSeconds = 0.05;
    constexpr double coherenceSeconds = 0.001;

    // Judging the signal needs this much to go on, as a share of what a full
    // window of it would be: noise is mostly not believed at all, and leaves
    // too little.
    constexpr double leastEvidence = 0.2;

    // The limits it is judged by. Losing a signal takes worse than refusing one,
    // so a worn record does not come and go. The first is the share of the power
    // in the quieter channel, the second how alike the two are, and the third how
    // steadily the point goes round.
    constexpr double leastShareToStart = 0.15, leastShareToKeep = 0.08;
    constexpr double mostAlikeToStart = 0.8, mostAlikeToKeep = 0.9;
    constexpr double leastCoherenceToStart = 0.6, leastCoherenceToKeep = 0.4;

    // Slower than this is standing still.
    constexpr double stillSpeed = 0.01;
    constexpr double turningHoldSeconds = 0.25;

    constexpr double slowestSteadySpeed = 0.5;
    constexpr double fastestSteadySpeed = 2.0;
    constexpr double steadySeconds = 0.5;
    constexpr double steadyTolerance = 0.05;
    constexpr double unsteadyTolerance = 0.1;

    constexpr double tickSeconds = 0.001;
    constexpr double meterSeconds = 0.05;
    constexpr double scopeSeconds = 0.0001;

    // Nothing that is audio is anywhere near this far above full scale.
    constexpr double largestSample = 64.0;

    // How long calibration waits for the filter before it starts listening.
    constexpr double calibrationSettleSeconds = 0.03;

    // -60 dBFS, below which a gate would open on the noise of the input itself.
    constexpr float lowestGate = 0.001f;

    /** False also for a sample that is not a number, which no comparison holds
        for. */
    inline bool isAudio (double sample) noexcept
    {
        return std::abs (sample) <= largestSample;
    }

    inline double usableSampleRate (double sampleRate) noexcept
    {
        return sampleRate >= 1000.0 && sampleRate <= 10.0e6 ? sampleRate : 44100.0;
    }

    inline int samplesIn (double seconds, double sampleRate) noexcept
    {
        return std::max (1, (int) std::lround (seconds * sampleRate));
    }

    /** How far a running average moves towards each new value, for it to look
        back over this long. */
    inline double averaging (double seconds, double sampleRate) noexcept
    {
        return 1.0 - std::exp (-1.0 / (seconds * sampleRate));
    }

    inline double highPassCoefficient (double sampleRate) noexcept
    {
        return std::exp (-twoPi * highPassHz / sampleRate);
    }

    /** The numbers a filter decays to in silence are a great deal slower to work
        with than any others, and there is nothing in them. */
    inline double withoutDust (double value) noexcept
    {
        return std::abs (value) < 1.0e-15 ? 0.0 : value;
    }

    /** How far round the second point is from the first, in cycles, from -0.5 to
        0.5, with anticlockwise counted up. */
    inline double cyclesBetween (double fromLeft, double fromRight, double toLeft, double toRight) noexcept
    {
        const auto cross = fromLeft * toRight - fromRight * toLeft;
        const auto dot = fromLeft * toLeft + fromRight * toRight;
        return std::atan2 (cross, dot) / twoPi;
    }

    /** A cartridge measures how fast the stylus moves, so when the record
        changes direction its signal turns upside down: half a turn in one step,
        though the record has hardly moved. No hand changes the speed by a
        quarter of a cycle a sample from one sample to the next, so a step that
        far from the speed of the moment before is that, and is taken away. */
    inline double nearestTurn (double step, double expected) noexcept
    {
        if (step - expected > 0.25)
            return step - 0.5;

        if (step - expected < -0.25)
            return step + 0.5;

        return step;
    }

    /** How alike two channels are, from 0 to 1, the same upside down counting as
        alike. */
    inline double likeness (double leftPower, double rightPower, double shared) noexcept
    {
        const auto scale = std::sqrt (leftPower * rightPower);
        return scale > 0.0 ? std::abs (shared) / scale : 1.0;
    }
}

//==============================================================================

TimecodeTracker::TimecodeTracker() noexcept { prepare (44100.0); }

void TimecodeTracker::prepare (double newSampleRate) noexcept
{
    sampleRate = usableSampleRate (newSampleRate);
    secondsPerSample = 1.0 / sampleRate;

    coefficients.highPass = highPassCoefficient (sampleRate);
    coefficients.quickSpeed = averaging (quickSpeedSeconds, sampleRate);
    coefficients.coherence = averaging (coherenceSeconds, sampleRate);
    coefficients.evidence = averaging (evidenceSeconds, sampleRate);
    coefficients.meter = averaging (meterSeconds, sampleRate);
    coefficients.envelopeRise = averaging (envelopeRiseSeconds, sampleRate);
    coefficients.envelopeFall = averaging (envelopeFallSeconds, sampleRate);
    coefficients.fastStep = averaging (fastStepSeconds, sampleRate);
    coefficients.recentLevel = averaging (recentLevelSeconds, sampleRate);

    coefficients.gateOpen = samplesIn (gateOpenSeconds, sampleRate);
    coefficients.gateClose = samplesIn (gateCloseSeconds, sampleRate);
    coefficients.settleWindow = samplesIn (settleWindowSeconds, sampleRate);
    coefficients.trust = samplesIn (trustSeconds, sampleRate);
    coefficients.tick = samplesIn (tickSeconds, sampleRate);
    coefficients.scope = samplesIn (scopeSeconds, sampleRate);

    reset();
}

void TimecodeTracker::setSettings (const TimecodeSettings& newSettings) noexcept
{
    const auto turned = newSettings.direction != settings.direction;

    settings = newSettings;

    if (! (settings.carrierHz >= 1.0 && settings.carrierHz <= 1.0e6))
        settings.carrierHz = TimecodeSettings{}.carrierHz;

    // Written so that a gate that is not a number ends up as the lowest one.
    if (! (settings.gateLevel >= lowestGate))
        settings.gateLevel = lowestGate;

    if (turned)
        reset();
}

void TimecodeTracker::reset() noexcept
{
    highPassLeft = highPassRight = 0.0;
    hasInput = false;
    hasLastPoint = false;
    hasPreviousPoint = false;
    fastStep = slowStep = 0.0;
    recentLevel = 0.0;

    closeGate();
    stoppedUnderNeedle = false;
    envelope = 0.0;

    tickCount = 0;
    ticksStill = 0;
    turning = false;

    meterLevel = 0.0;
    scope.fill ({});
    scopePosition = 0;
    scopeCount = 0;
}

double TimecodeTracker::speed() const noexcept
{
    return stage == Stage::following ? velocity / settings.carrierHz : 0.0;
}

//==============================================================================

PlatterMotion TimecodeTracker::process (const float* left, const float* right, int numSamples) noexcept
{
    PlatterMotion motion;
    motion.startSpeed = speed();

    for (int i = 0; i < numSamples; ++i)
        processSample ((double) left[i], (double) right[i], motion);

    motion.secondsMoved /= settings.carrierHz;
    motion.endSpeed = speed();
    motion.present = stage == Stage::following;
    motion.turning = turning;
    motion.steady = steady;
    motion.steadySpeed = steady ? averageSpeed : 0.0;

    return motion;
}

/** One sample. `motion.secondsMoved` gathers cycles here rather than seconds. */
void TimecodeTracker::processSample (double left, double right, PlatterMotion& motion) noexcept
{
    auto level = 0.0;
    const auto readable = isAudio (left) && isAudio (right);

    if (readable)
    {
        if (hasInput)
        {
            highPassLeft = withoutDust (coefficients.highPass * (highPassLeft + left - lastInputLeft));
            highPassRight = withoutDust (coefficients.highPass * (highPassRight + right - lastInputRight));
        }

        lastInputLeft = left;
        lastInputRight = right;
        hasInput = true;

        level = std::sqrt (highPassLeft * highPassLeft + highPassRight * highPassRight);
    }

    meterLevel = withoutDust (meterLevel + coefficients.meter * (level - meterLevel));

    if (readable && --scopeCount <= 0)
    {
        scopeCount = coefficients.scope;
        scope[(size_t) scopePosition] = { (float) highPassLeft, (float) highPassRight };
        scopePosition = (scopePosition + 1) % numScopePoints;
    }

    if (readable)
    {
        const auto rate = level > envelope ? coefficients.envelopeRise : coefficients.envelopeFall;
        envelope = withoutDust (envelope + rate * (level - envelope));
    }

    const auto gate = (double) settings.gateLevel;
    const auto audible = level >= gate * gateCloseRatio;

    // How fast the point has gone round over the last fraction of a millisecond,
    // and over the last two. The difference is how fast it is speeding up, and
    // no hand speeds a record up or slows it down that quickly. Noise does, and
    // so does the signal stopping dead, when a filter's memory of it stays put.
    if (audible && hasPreviousPoint)
    {
        auto step = cyclesBetween (previousLeft, previousRight, highPassLeft, highPassRight);

        if (settings.direction == TimecodeDirection::clockwise)
            step = -step;

        if (std::abs (slowStep) * sampleRate < flipSpeed * settings.carrierHz)
            step = nearestTurn (step, slowStep);

        fastStep += coefficients.fastStep * (step - fastStep);
        slowStep += coefficients.quickSpeed * (step - slowStep);
    }

    previousLeft = highPassLeft;
    previousRight = highPassRight;
    hasPreviousPoint = audible;

    const auto acceleration = (fastStep - slowStep) * sampleRate / (quickSpeedSeconds - fastStepSeconds);
    auto believable = std::abs (acceleration) < fastestAcceleration * settings.carrierHz
                   || std::abs (fastStep - slowStep) < largestChange * std::abs (slowStep);

    // Nor does a record's signal fall away all at once: a cartridge's level goes
    // with the speed, and the speed cannot. Dust and a jolted needle do this, and
    // it shows a little sooner than the speed does.
    if (level < suddenFall * recentLevel)
        believable = false;

    if (readable)
        recentLevel += coefficients.recentLevel * (level - recentLevel);

    // At speed, where a speck of dust costs most, the point is then not believed
    // again until it goes the way the guess across the gap does: soon after,
    // both speeds have settled on whatever the point is doing, and the change no
    // longer shows. Not near a standstill, where a record turning round looks
    // much the same and the guess is the weaker of the two.
    const auto atSpeed = std::abs (slowStep) * sampleRate > doubtSpeed * settings.carrierHz;

    if (! believable)
    {
        doubting = doubting || (atSpeed && stage == Stage::following);
    }
    else if (doubting && coasting)
    {
        const auto guessed = coastSpeedNow();
        const auto difference = std::abs (fastStep * sampleRate - guessed);
        believable = difference < agreement * (std::abs (guessed) + settings.carrierHz);
        doubting = ! believable;
    }

    const auto loudEnough = audible && level >= leastOfEnvelope * envelope && believable;

    // How far round the point went, in cycles.
    auto cycles = 0.0;

    if (loudEnough)
    {
        if (hasLastPoint)
        {
            auto measured = cyclesBetween (lastLeft, lastRight, highPassLeft, highPassRight);

            if (settings.direction == TimecodeDirection::clockwise)
                measured = -measured;

            if (coasting)
            {
                // One statement each: endCoasting() reads the total coastStep()
                // adds to, and the two sides of a + run in whichever order the
                // compiler likes.
                const auto step = coastStep();
                cycles = step + endCoasting (measured);
            }
            else
            {
                // Only near a standstill, which is where a record turns round.
                // Anywhere else it would bend noise towards the speed it already
                // has, and the speed would wander off with the noise.
                const auto nearlyStill = std::abs (quickSpeed) * sampleRate < flipSpeed * settings.carrierHz;
                cycles = nearlyStill ? nearestTurn (measured, quickSpeed) : measured;

                if (gapWaiting)
                    cycles += settleGap (cycles);

                quickSpeed += coefficients.quickSpeed * (cycles - quickSpeed);
            }
        }

        lastLeft = highPassLeft;
        lastRight = highPassRight;
        hasLastPoint = true;
    }
    else if (stage != Stage::closed && hasLastPoint)
    {
        // Too faint to believe: a speck of dust, the needle in the air, or the
        // moment in a scratch when the record changes direction and the signal
        // falls to nothing. The record is taken to carry on as it was going.
        if (! coasting)
            startCoasting();

        cycles = coastStep();

        if (coastSamples == coefficients.gateClose)
        {
            if (stage == Stage::following)
            {
                stopCoasting();
            }
            else
            {
                // Still settling, so there is nothing to carry on from: the next
                // point that can be believed starts afresh.
                coasting = false;
                doubting = false;
                hasLastPoint = false;
            }
        }
    }
    else
    {
        hasLastPoint = false;
    }

    // The gate itself goes by the level alone, so that a record that is slowing
    // to a stop is not counted as lost while it can still be heard.
    if (stage == Stage::closed)
    {
        gateCount = level >= gate ? gateCount + 1 : std::max (0, gateCount - gateTakeBack);

        if (gateCount >= coefficients.gateOpen)
        {
            openGate();

            if (stage == Stage::following)
                startFollowing (motion);
        }
    }
    else
    {
        if (stage == Stage::settling)
        {
            settle (cycles);

            if (stage == Stage::following)
                startFollowing (motion);
        }
        else
        {
            motion.secondsMoved += follow (cycles);
        }

        if (loudEnough)
            gatherEvidence (highPassLeft, highPassRight, level);

        gateCount = audible ? std::max (0, gateCount - gateTakeBack) : gateCount + 1;

        if (gateCount >= coefficients.gateClose)
            closeGate();
    }

    if (++tickCount >= coefficients.tick)
    {
        tickCount = 0;
        tick();
    }
}

//==============================================================================

void TimecodeTracker::openGate() noexcept
{
    gateCount = 0;
    startSettling();

    if (stoppedUnderNeedle)
    {
        velocity = quickSpeed * sampleRate;
        trustCount = coefficients.trust;
        verdict = Signal::good;
        stage = Stage::following;
    }
}

void TimecodeTracker::closeGate() noexcept
{
    const auto lastSpeed = coasting ? coastSpeedNow() : quickSpeed * sampleRate;

    stoppedUnderNeedle = stage == Stage::following && std::abs (lastSpeed) < stoppedSpeed * settings.carrierHz;

    stage = Stage::closed;
    verdict = Signal::none;
    gateCount = 0;
    trustCount = 0;
    velocity = 0.0;
    ahead = 0.0;
    quickSpeed = 0.0;
    coasting = false;
    resting = false;
    doubting = false;
    gapWaiting = false;
    hasLastPoint = false;
    steady = false;
    steadyTicks = 0;
    clearEvidence();
}

void TimecodeTracker::startCoasting() noexcept
{
    coasting = true;
    gapWaiting = false;
    coastSamples = 0;
    coastCycles = 0.0;

    // The follower knows the speed and, from how far it lags, the acceleration.
    // Before it has settled, only the last moment's speed can be had.
    if (stage == Stage::following)
    {
        coastSpeed = velocity + followerPull * ahead;
        coastAcceleration = followerPush * ahead;
    }
    else
    {
        coastSpeed = quickSpeed * sampleRate;
        coastAcceleration = 0.0;
    }
}

/** The speed the record is guessed to have reached in the gap. A record that is
    slowing down is taken to stop rather than to turn round, since nothing says
    which it did until the signal comes back. */
double TimecodeTracker::coastSpeedNow() const noexcept
{
    const auto speedNow = coastSpeed + coastAcceleration * (double) coastSamples * secondsPerSample;
    return speedNow * coastSpeed > 0.0 ? speedNow : 0.0;
}

double TimecodeTracker::coastStep() noexcept
{
    const auto step = coastSpeedNow() * secondsPerSample;
    ++coastSamples;
    coastCycles += step;
    return step;
}

/** Back from a gap, with `measured` the turn from the last point before it to
    this one. Answers how far the guess was out, if that can be told yet. */
double TimecodeTracker::endCoasting (double measured) noexcept
{
    coasting = false;
    const auto speedNow = coastSpeedNow();
    quickSpeed = speedNow * secondsPerSample;

    // After a rest, the record may have been anywhere in the meantime.
    if (resting)
    {
        resting = false;
        return 0.0;
    }

    // Through a moment of dust at speed, the point shows where the record is to
    // within a whole turn, and the guess is far better than that.
    if (speedNow != 0.0)
    {
        const auto missed = measured - coastCycles;
        return missed - std::round (missed);
    }

    // The record came to a standstill in the gap, and whether it then went on or
    // came back, the next step will show.
    gapWaiting = true;
    gapMeasured = measured;
    gapGuessed = coastCycles;
    gapForwards = coastSpeed > 0.0;
    return 0.0;
}

/** The first step after a gap the record stopped in, which shows the way it went
    on. Answers the correction to what was reported for the gap.

    The guess is that it came away from the standstill as it went into it: as
    far again if it carried on, and back to where it started if it turned
    round. A cartridge measures how fast the stylus moves, so a record that turns
    round turns its signal upside down, and then the point only shows where the
    record is to within half a turn; otherwise to within a whole one. Either way
    the guess is much closer than that. */
double TimecodeTracker::settleGap (double step) noexcept
{
    gapWaiting = false;

    const auto carriedOn = gapForwards ? step > 0.0 : step < 0.0;
    const auto guess = carriedOn ? 2.0 * gapGuessed : 0.0;
    const auto missed = gapMeasured - guess;
    const auto moved = guess + (carriedOn ? missed - std::round (missed)
                                          : missed - 0.5 * std::round (missed / 0.5));

    return moved - gapGuessed;
}

/** A gap that has gone on as long as the gate waits. If the guess has the record
    still or nearly so, it is taken to be resting under the needle; otherwise the
    signal is lost. */
void TimecodeTracker::stopCoasting() noexcept
{
    if (std::abs (coastSpeedNow()) >= stoppedSpeed * settings.carrierHz)
    {
        closeGate();
        return;
    }

    resting = true;
    doubting = false;
    coastSpeed = 0.0;
    coastAcceleration = 0.0;
}

void TimecodeTracker::startSettling() noexcept
{
    stage = Stage::settling;
    verdict = Signal::listening;
    settleCount = 0;
    settleWindows = 0;
    settleCycles = 0.0;
    velocity = 0.0;
    ahead = 0.0;
    steady = false;
    steadyTicks = 0;
    clearEvidence();
}

void TimecodeTracker::settle (double cycles) noexcept
{
    // The follower runs already, though nothing it says goes to the deck, since
    // how well it agrees with the signal is part of judging it.
    follow (cycles);
    settleCycles += cycles;

    if (++settleCount < coefficients.settleWindow)
        return;

    velocity = settleCycles * sampleRate / (double) settleCount;
    ahead = 0.0;
    settleCycles = 0.0;
    settleCount = 0;

    if (++settleWindows == 1)
    {
        clearEvidence();
        return;
    }

    if (settleWindows < settleWindowsNeeded)
        return;

    verdict = judge (false);

    if (verdict == Signal::good)
    {
        stage = Stage::following;
        trustCount = 0;
    }
}

/** The speed the deck is told a block began at must not be the standstill before
    the signal came, or it would wind the track up to speed. */
void TimecodeTracker::startFollowing (PlatterMotion& motion) noexcept
{
    motion.startSpeed = speed();
}

double TimecodeTracker::follow (double cycles) noexcept
{
    // The distance between the record and the follower is kept, rather than the
    // position of either, so nothing grows however long the record plays.
    ahead += cycles;

    const auto moved = (velocity + followerPull * ahead) * secondsPerSample;
    velocity += followerPush * ahead * secondsPerSample;
    ahead -= moved;

    return moved;
}

//==============================================================================

void TimecodeTracker::clearEvidence() noexcept
{
    leftShare = 0.0;
    sharedPart = 0.0;
    coherentX = 0.0;
    coherentY = 0.0;
    coherence = 0.0;
    evidenceWeight = 0.0;
    coherenceWeight = 0.0;
}

void TimecodeTracker::gatherEvidence (double left, double right, double level) noexcept
{
    if (level <= 0.0)
        return;

    // Only the direction of the point counts, not how far out it is. A loud
    // signal would otherwise outvote the hiss that follows it for a long time.
    const auto x = left / level;
    const auto y = right / level;

    // The averages start from nothing, so the weights that would bring them up to
    // size are averaged alongside.
    const auto rate = coefficients.evidence;
    leftShare += rate * (x * x - leftShare);
    sharedPart += rate * (x * y - sharedPart);
    evidenceWeight += rate * (1.0 - evidenceWeight);

    // With a control record the follower is never far from the signal, or is off
    // by much the same amount for a while. With hiss it is off by anything at
    // all, and these average to nothing.
    const auto angle = twoPi * ahead;
    coherentX += coefficients.coherence * (std::cos (angle) - coherentX);
    coherentY += coefficients.coherence * (std::sin (angle) - coherentY);
    coherenceWeight += coefficients.coherence * (1.0 - coherenceWeight);

    const auto size = (coherentX * coherentX + coherentY * coherentY) / (coherenceWeight * coherenceWeight);
    coherence += rate * (std::min (1.0, size) - coherence);

    if (trustCount > 0)
        --trustCount;
}

TimecodeTracker::Signal TimecodeTracker::judge (bool alreadyBelieved) const noexcept
{
    if (evidenceWeight < leastEvidence)
        return alreadyBelieved ? Signal::good : Signal::notARecord;

    const auto left = leftShare / evidenceWeight;
    const auto right = 1.0 - left;

    if (std::min (left, right) < (alreadyBelieved ? leastShareToKeep : leastShareToStart))
        return Signal::oneChannel;

    if (likeness (left, right, sharedPart / evidenceWeight) > (alreadyBelieved ? mostAlikeToKeep : mostAlikeToStart))
        return Signal::sameOnBoth;

    if (coherence / evidenceWeight < (alreadyBelieved ? leastCoherenceToKeep : leastCoherenceToStart))
        return Signal::notARecord;

    return Signal::good;
}

TimecodeTracker::Signal TimecodeTracker::getSignal() const noexcept { return verdict; }

//==============================================================================

/** The decisions that need making often, but not for every sample. */
void TimecodeTracker::tick() noexcept
{
    if (stage == Stage::following && trustCount <= 0)
    {
        const auto judged = judge (true);

        if (judged != Signal::good)
        {
            startSettling();
            verdict = judged;
        }
    }

    const auto current = speed();

    if (std::abs (current) > stillSpeed)
    {
        ticksStill = 0;
        turning = true;
    }
    else if (turning && ++ticksStill * tickSeconds >= turningHoldSeconds)
    {
        turning = false;
    }

    // The average starts again at each change of speed, so it is never an average
    // of the old speed and the new.
    const auto ticksNeeded = (int) (steadySeconds / tickSeconds);
    const auto inRange = current >= slowestSteadySpeed && current <= fastestSteadySpeed;
    const auto tolerance = steady ? unsteadyTolerance : steadyTolerance;

    if (! inRange)
    {
        steady = false;
        steadyTicks = 0;
    }
    else if (steadyTicks == 0 || std::abs (current - averageSpeed) > tolerance * averageSpeed)
    {
        steady = false;
        steadyTicks = 1;
        averageSpeed = current;
    }
    else
    {
        steadyTicks = std::min (ticksNeeded, steadyTicks + 1);
        averageSpeed += (current - averageSpeed) / (double) steadyTicks;

        if (steadyTicks == ticksNeeded)
            steady = true;
    }
}

void TimecodeTracker::getScope (std::array<ScopePoint, numScopePoints>& points) const noexcept
{
    for (int i = 0; i < numScopePoints; ++i)
        points[(size_t) i] = scope[(size_t) ((scopePosition + i) % numScopePoints)];
}

//==============================================================================

void TimecodeCalibration::start (double newSampleRate, TimecodeRpm newRpm) noexcept
{
    result = {};
    result.outcome = Outcome::listening;

    rpm = newRpm;
    sampleRate = usableSampleRate (newSampleRate);
    highPass = highPassCoefficient (sampleRate);

    highPassLeft = highPassRight = 0.0;
    hasInput = false;
    hasLastPoint = false;

    // Until the filter has got over any steady offset.
    samplesToSkip = samplesIn (calibrationSettleSeconds, sampleRate);
    samplesPerWindow = samplesIn (secondsNeeded / numWindows, sampleRate);
    sampleInWindow = 0;
    window = 0;
    windowCycles = 0.0;
    windowRates.fill (0.0);

    leftPower = rightPower = sharedPower = 0.0;
    levelTotal = 0.0;
}

float TimecodeCalibration::getProgress() const noexcept
{
    if (result.outcome == Outcome::idle)
        return 0.0f;

    return isListening() ? (float) window / (float) numWindows : 1.0f;
}

void TimecodeCalibration::process (const float* left, const float* right, int numSamples) noexcept
{
    for (int i = 0; i < numSamples && isListening(); ++i)
    {
        const auto inputLeft = (double) left[i];
        const auto inputRight = (double) right[i];

        // A sample that is not a number is left out, as if it had never come.
        if (! isAudio (inputLeft) || ! isAudio (inputRight))
            continue;

        if (hasInput)
        {
            highPassLeft = withoutDust (highPass * (highPassLeft + inputLeft - lastInputLeft));
            highPassRight = withoutDust (highPass * (highPassRight + inputRight - lastInputRight));
        }

        lastInputLeft = inputLeft;
        lastInputRight = inputRight;
        hasInput = true;

        if (samplesToSkip > 0)
        {
            --samplesToSkip;
            continue;
        }

        if (hasLastPoint)
            windowCycles += cyclesBetween (lastLeft, lastRight, highPassLeft, highPassRight);

        lastLeft = highPassLeft;
        lastRight = highPassRight;
        hasLastPoint = true;

        leftPower += highPassLeft * highPassLeft;
        rightPower += highPassRight * highPassRight;
        sharedPower += highPassLeft * highPassRight;
        levelTotal += std::sqrt (highPassLeft * highPassLeft + highPassRight * highPassRight);

        if (++sampleInWindow < samplesPerWindow)
            continue;

        windowRates[(size_t) window] = windowCycles * sampleRate / (double) samplesPerWindow;
        windowCycles = 0.0;
        sampleInWindow = 0;

        if (++window == numWindows)
            finish();
    }
}

void TimecodeCalibration::finish() noexcept
{
    const auto numSamples = (double) samplesPerWindow * (double) numWindows;
    const auto level = levelTotal / numSamples;
    result.level = (float) level;

    if (level < (double) lowestGate)
    {
        result.outcome = Outcome::silence;
        return;
    }

    if (std::min (leftPower, rightPower) < leastShareToStart * (leftPower + rightPower))
    {
        result.outcome = Outcome::oneChannel;
        return;
    }

    if (likeness (leftPower, rightPower, sharedPower) > mostAlikeToStart)
    {
        result.outcome = Outcome::sameOnBoth;
        return;
    }

    // The middle one of the windows is right even if a click or a jump spoiled
    // some. A tone agrees with it nearly all the way through; noise, music and a
    // record still getting up to speed do not.
    auto sorted = windowRates;
    std::sort (sorted.begin(), sorted.end());
    const auto middle = sorted[sorted.size() / 2];

    auto total = 0.0;
    auto agreeing = 0;

    for (const auto rate : windowRates)
    {
        if (std::abs (rate - middle) <= 0.1 * std::abs (middle))
        {
            total += rate;
            ++agreeing;
        }
    }

    if (agreeing < numWindows * 9 / 10)
    {
        result.outcome = Outcome::noise;
        return;
    }

    const auto rate = total / (double) agreeing;
    const auto at33 = std::abs (rate) / timecodeCarrierAt (rpm, 1.0);
    result.measuredHz = at33;

    const auto isNear = [at33] (double carrier, double tolerance)
    {
        return std::abs (at33 - carrier) <= tolerance * carrier;
    };

    for (const auto carrier : { 1000.0, 1300.0, 2000.0 })
    {
        if (isNear (carrier, 0.1))
        {
            result.outcome = Outcome::found;
            result.carrierAt33 = carrier;
            result.direction = rate < 0.0 ? TimecodeDirection::clockwise : TimecodeDirection::anticlockwise;
            result.gateLevel = std::max (lowestGate, (float) (0.03 * level));
            return;
        }
    }

    // Closer than the others have to be: a 2000 Hz record on a turntable at 45
    // sounds at 2700, and telling its owner it is a Traktor MK2 would be wrong.
    const auto isMk2 = isNear (2500.0, 0.07) || isNear (3000.0, 0.07);
    result.outcome = isMk2 ? Outcome::traktorMk2 : Outcome::unknownCarrier;
}

} // namespace opendj
