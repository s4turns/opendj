/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/TimecodeSetupComponent.h"

#include <cmath>

namespace opendj
{

namespace
{
    const juce::Colour backgroundColour { 0xff1c1c22 };
    const juce::Colour fieldColour { 0xff111114 };
    const juce::Colour textColour { 0xffd8d8d8 };
    const juce::Colour accentColour { 0xff35c2f0 };
    const juce::Colour warningColour { 0xffe8a33d };
    const juce::Colour goodColour { 0xff27ae60 };

    juce::String describe (TimecodeTracker::Signal signal, double speed)
    {
        switch (signal)
        {
            case TimecodeTracker::Signal::none:        return "No signal";
            case TimecodeTracker::Signal::listening:   return "Listening...";
            case TimecodeTracker::Signal::good:        return "Record, speed " + juce::String (speed, 3);
            case TimecodeTracker::Signal::oneChannel:  return "Only one side is arriving";
            case TimecodeTracker::Signal::sameOnBoth:  return "Both sides are the same";
            case TimecodeTracker::Signal::notARecord:  return "Not a control record";
        }

        return {};
    }

    juce::String describe (const TimecodeCalibration::Result& result)
    {
        using Outcome = TimecodeCalibration::Outcome;

        switch (result.outcome)
        {
            case Outcome::idle:
            case Outcome::listening:
                return {};

            case Outcome::found:
                return "Found a " + juce::String (juce::roundToInt (result.carrierAt33)) + " Hz record.";

            case Outcome::silence:
                return "Nothing is arriving. Check the cables, the phono switch, and the inputs in Audio setup.";

            case Outcome::oneChannel:
                return "Only one side is arriving. Check both plugs.";

            case Outcome::sameOnBoth:
                return "Both sides carry the same signal: a mono input, or hum. A record needs a stereo pair.";

            case Outcome::noise:
                return "Something is arriving, but not a record playing steadily. Play it with the pitch at zero.";

            case Outcome::traktorMk2:
                return "This looks like a Traktor MK2 record, which OpenDJ cannot follow yet.";

            case Outcome::unknownCarrier:
                return "A steady " + juce::String (juce::roundToInt (result.measuredHz))
                     + " Hz tone, which no record known here makes. Is the pitch at zero, and the speed right?";
        }

        return {};
    }

    /** The signal drawn as left across and right up. A control record draws a
        ring, and how round it is says how well the turntable is set up. */
    class Scope final : public juce::Component
    {
    public:
        explicit Scope (TimecodeInput& input) : turntable (input) {}

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds().toFloat();
            g.setColour (fieldColour);
            g.fillRoundedRectangle (bounds, 4.0f);

            g.setColour (juce::Colours::white.withAlpha (0.08f));
            g.drawHorizontalLine (getHeight() / 2, 0.0f, bounds.getWidth());
            g.drawVerticalLine (getWidth() / 2, 0.0f, bounds.getHeight());

            std::array<TimecodeTracker::ScopePoint, TimecodeInput::numScopePoints> points {};
            turntable.getScope (points);

            // Scaled to the signal, so a quiet one still draws a ring, and its
            // loudness is the meter's business.
            auto loudest = 1.0e-6f;

            for (const auto& point : points)
                loudest = juce::jmax (loudest, std::abs (point.left), std::abs (point.right));

            const auto scale = 0.45f * juce::jmin (bounds.getWidth(), bounds.getHeight()) / loudest;
            const auto centre = bounds.getCentre();
            juce::Path trace;

            for (size_t i = 0; i < points.size(); ++i)
            {
                const juce::Point<float> at { centre.x + points[i].left * scale, centre.y - points[i].right * scale };

                if (i == 0)
                    trace.startNewSubPath (at);
                else
                    trace.lineTo (at);
            }

            g.setColour (accentColour.withAlpha (0.8f));
            g.strokePath (trace, juce::PathStrokeType (1.5f));
        }

    private:
        TimecodeInput& turntable;
    };

    /** How loud the signal is, with a mark where the gate is. */
    class Meter final : public juce::Component
    {
    public:
        explicit Meter (TimecodeInput& input) : turntable (input) {}

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds().toFloat();
            g.setColour (fieldColour);
            g.fillRoundedRectangle (bounds, 3.0f);

            // From -70 dB to 0 dB.
            const auto place = [&bounds] (float level)
            {
                const auto decibels = juce::Decibels::gainToDecibels (level, -70.0f);
                return bounds.getWidth() * (decibels + 70.0f) / 70.0f;
            };

            const auto level = turntable.getLevel();
            const auto gate = turntable.getGateLevel();

            g.setColour (level > gate ? goodColour : warningColour);
            g.fillRoundedRectangle (bounds.withWidth (place (level)), 3.0f);

            g.setColour (textColour);
            g.drawVerticalLine ((int) place (gate), bounds.getY(), bounds.getBottom());
        }

    private:
        TimecodeInput& turntable;
    };
}

//==============================================================================

class TimecodeSetupComponent::Column final : public juce::Component
{
public:
    Column (AudioEngine& engineToUse, int deckIndex)
        : engine (engineToUse), index (deckIndex), turntable (engine.getTimecode (deckIndex)),
          scope (turntable), meter (turntable)
    {
        title.setText (juce::String ("Deck ") + (char) ('A' + index), juce::dontSendNotification);
        title.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        title.setColour (juce::Label::textColourId, textColour);
        addAndMakeVisible (title);

        follow.setButtonText ("Vinyl");
        follow.setTooltip ("The record moves this deck's track");
        follow.onClick = [this] { engine.getDeck (index).setRecordControlled (follow.getToggleState()); };
        addAndMakeVisible (follow);

        addAndMakeVisible (scope);
        addAndMakeVisible (meter);

        for (auto* label : { &status, &record, &inputsLabel, &speedLabel })
        {
            label->setColour (juce::Label::textColourId, textColour);
            label->setFont (juce::FontOptions (13.0f));
            addAndMakeVisible (*label);
        }

        record.setColour (juce::Label::textColourId, juce::Colours::grey);
        record.setJustificationType (juce::Justification::topLeft);
        record.setMinimumHorizontalScale (1.0f);

        inputsLabel.setText ("Inputs", juce::dontSendNotification);
        speedLabel.setText ("Speed", juce::dontSendNotification);

        for (int pair = 0; pair < AudioEngine::maxInputChannels / 2; ++pair)
            inputs.addItem (juce::String (2 * pair + 1) + " and " + juce::String (2 * pair + 2), pair + 1);

        inputs.setSelectedId (turntable.getInputPair() + 1, juce::dontSendNotification);
        inputs.onChange = [this] { turntable.setInputPair (inputs.getSelectedId() - 1); };
        addAndMakeVisible (inputs);

        rpm.addItem ("33", 1);
        rpm.addItem ("45", 2);
        rpm.setSelectedId (turntable.getRpm() == TimecodeRpm::fortyFive ? 2 : 1, juce::dontSendNotification);
        rpm.onChange = [this]
        {
            turntable.setRpm (rpm.getSelectedId() == 2 ? TimecodeRpm::fortyFive : TimecodeRpm::thirtyThree);
        };
        addAndMakeVisible (rpm);

        calibrate.setButtonText ("Calibrate");
        calibrate.setTooltip ("Play the record forwards with the pitch at zero, then press this");
        calibrate.onClick = [this]
        {
            if (turntable.getCalibration().result.outcome == TimecodeCalibration::Outcome::listening)
            {
                turntable.cancelCalibration();
                return;
            }

            turntable.startCalibration();
            calibrating = true;
        };
        addAndMakeVisible (calibrate);

        refresh();
    }

    ~Column() override
    {
        if (calibrating)
            turntable.cancelCalibration();
    }

    void refresh()
    {
        const auto on = engine.getDeck (index).isRecordControlled();
        follow.setToggleState (on, juce::dontSendNotification);

        const auto signal = turntable.getSignal();

        if (signal == TimecodeTracker::Signal::none && engine.getNumInputChannels() == 0)
        {
            status.setText ("Turn inputs on in Audio setup", juce::dontSendNotification);
            status.setColour (juce::Label::textColourId, warningColour);
        }
        else
        {
            status.setText (describe (signal, turntable.getSpeed()), juce::dontSendNotification);
            status.setColour (juce::Label::textColourId, signal == TimecodeTracker::Signal::good ? goodColour : textColour);
        }

        const auto calibration = turntable.getCalibration();
        const auto listening = calibration.result.outcome == TimecodeCalibration::Outcome::listening;

        calibrate.setButtonText (listening ? "Listening " + juce::String (juce::roundToInt (calibration.progress * 100.0f)) + "%"
                                           : juce::String ("Calibrate"));

        // What was found goes in at once, and is kept when the application is.
        if (calibrating && ! listening)
        {
            calibrating = false;
            turntable.applyCalibration();
            lastOutcome = describe (calibration.result);
        }

        record.setText ((lastOutcome.isEmpty() ? juce::String() : lastOutcome + " ")
                            + juce::String (juce::roundToInt (turntable.getCarrierAt33())) + " Hz, "
                            + (turntable.getDirection() == TimecodeDirection::clockwise ? "clockwise" : "anticlockwise")
                            + ", gate " + juce::String (juce::roundToInt (juce::Decibels::gainToDecibels (turntable.getGateLevel()))) + " dB.",
                        juce::dontSendNotification);

        scope.repaint();
        meter.repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (juce::Colours::white.withAlpha (0.04f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8);

        auto top = area.removeFromTop (24);
        follow.setBounds (top.removeFromRight (70));
        title.setBounds (top);

        area.removeFromTop (6);
        scope.setBounds (area.removeFromTop (area.getWidth()).reduced (4));
        area.removeFromTop (6);
        meter.setBounds (area.removeFromTop (8));
        area.removeFromTop (4);
        status.setBounds (area.removeFromTop (20));
        area.removeFromTop (4);

        auto row = area.removeFromTop (24);
        inputsLabel.setBounds (row.removeFromLeft (52));
        inputs.setBounds (row);
        area.removeFromTop (4);

        row = area.removeFromTop (24);
        speedLabel.setBounds (row.removeFromLeft (52));
        rpm.setBounds (row);
        area.removeFromTop (8);

        calibrate.setBounds (area.removeFromTop (26));
        area.removeFromTop (4);
        record.setBounds (area);
    }

private:
    AudioEngine& engine;
    const int index;
    TimecodeInput& turntable;

    juce::Label title, status, record, inputsLabel, speedLabel;
    juce::ToggleButton follow;
    Scope scope;
    Meter meter;
    juce::ComboBox inputs, rpm;
    juce::TextButton calibrate;
    bool calibrating = false;
    juce::String lastOutcome;
};

//==============================================================================

TimecodeSetupComponent::TimecodeSetupComponent (AudioEngine& engineToUse)
    : engine (engineToUse)
{
    explanation.setText ("Turntables with control records can play the decks. Choose each turntable's inputs, "
                         "play its record with the pitch at zero and press Calibrate. While Vinyl is on, the "
                         "record moves the track: it plays, scratches and stops as the record does. Where the "
                         "needle is dropped does not yet choose a place in the track.",
                         juce::dontSendNotification);
    explanation.setColour (juce::Label::textColourId, juce::Colours::grey);
    explanation.setFont (juce::FontOptions (13.0f));
    explanation.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (explanation);

    for (int i = 0; i < AudioEngine::numDecks; ++i)
    {
        engine.getTimecode (i).setWatched (true);
        columns[(size_t) i] = std::make_unique<Column> (engine, i);
        addAndMakeVisible (*columns[(size_t) i]);
    }

    startTimerHz (30);
}

TimecodeSetupComponent::~TimecodeSetupComponent()
{
    stopTimer();

    for (int i = 0; i < AudioEngine::numDecks; ++i)
        engine.getTimecode (i).setWatched (false);
}

void TimecodeSetupComponent::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);
}

void TimecodeSetupComponent::resized()
{
    auto area = getLocalBounds().reduced (10);
    explanation.setBounds (area.removeFromTop (54));
    area.removeFromTop (6);

    const auto width = (area.getWidth() - 3 * 8) / AudioEngine::numDecks;

    for (auto& column : columns)
    {
        column->setBounds (area.removeFromLeft (width));
        area.removeFromLeft (8);
    }
}

void TimecodeSetupComponent::timerCallback()
{
    for (auto& column : columns)
        column->refresh();
}

juce::DialogWindow* TimecodeSetupComponent::show (AudioEngine& engine)
{
    auto content = std::make_unique<TimecodeSetupComponent> (engine);
    content->setSize (780, 470);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (content.release());
    options.dialogTitle = "Control records";
    options.dialogBackgroundColour = backgroundColour;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    return options.launchAsync();
}

} // namespace opendj
