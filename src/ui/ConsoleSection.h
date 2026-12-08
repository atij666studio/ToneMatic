#pragma once

#include <JuceHeader.h>
#include "../ConsolePlugin.h"
#include "../pt/PTColours.h"
#include "HardwareStyle.h"

namespace te = tracktion;

// The console knobs: HardwareStyle's knurled knob with a coloured cap --
// red for the highs, green and blue for the mids and lows, cream for
// filters and the compressor (the slider's "capColour" property).
struct ConsoleKnobLookAndFeel : public juce::LookAndFeel_V4
{
    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (1.0f);
        const auto cap = juce::Colour ((juce::uint32) (juce::int64) s.getProperties().getWithDefault ("capColour", (juce::int64) 0xffd9d2bd));
        HardwareStyle::drawKnob (g, bounds.getCentre(), juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f,
                                 startAngle + pos * (endAngle - startAngle), startAngle, endAngle, cap, s.isMouseOverOrDragging());
    }
};

// The console channel on a mixer strip: trim and filters, the 4-band EQ and
// the compressor of the track's ConsolePlugin (made the first time a knob is
// turned, so untouched sessions stay as they are).
class ConsoleSection : public juce::Component
{
public:
    explicit ConsoleSection (te::Track& t) : track (t)
    {
        const std::pair<ConsolePlugin::Index, juce::uint32> knobs[] =
        {
            { ConsolePlugin::trim,   0xffbfc3c7 }, { ConsolePlugin::hpf,    0xffd9d2bd }, { ConsolePlugin::lpf,    0xffd9d2bd },
            { ConsolePlugin::hfGain, 0xffc8323a }, { ConsolePlugin::hfFreq, 0xff8e2a2f },
            { ConsolePlugin::hmGain, 0xff2f9a50 }, { ConsolePlugin::hmFreq, 0xff236f3b },
            { ConsolePlugin::lmGain, 0xff2f9a50 }, { ConsolePlugin::lmFreq, 0xff236f3b },
            { ConsolePlugin::lfGain, 0xff3a6fc4 }, { ConsolePlugin::lfFreq, 0xff2a508e },
            { ConsolePlugin::compThreshold, 0xffd9d2bd }, { ConsolePlugin::compMakeup, 0xffbfc3c7 },
        };

        for (auto [index, colour] : knobs)
        {
            auto& c = ConsolePlugin::controls[index];
            auto* s = sliders.add (new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox));
            indices.add (index);
            s->setLookAndFeel (&lookAndFeel);
            s->getProperties().set ("capColour", (juce::int64) colour);
            s->setScrollWheelEnabled (false);
            s->setRange (c.min, c.max);

            if (juce::String (c.unit) == "Hz")
                s->setSkewFactorFromMidPoint (std::sqrt (c.min * c.max));

            s->setValue (c.defaultValue, juce::dontSendNotification);
            s->setDoubleClickReturnValue (true, c.defaultValue);
            s->setPopupDisplayEnabled (true, true, nullptr);
            s->textFromValueFunction = [index] (double v) { return describe (index, (float) v); };
            s->setTooltip (juce::String (c.name) + " -- drag up / down; double-click for " + describe (index, c.defaultValue));
            s->setTitle (c.name);   // (what a screen reader calls it)
            s->onDragStart = [this, index] { gesture (index, true); };
            s->onDragEnd   = [this, index] { gesture (index, false); };
            s->onValueChange = [this, s, index] { set (index, (float) s->getValue()); };
            addAndMakeVisible (s);
        }

        for (auto* b : { &eqButton, &compButton, &modeButton })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (b);
        }

        eqButton.setClickingTogglesState (true);
        compButton.setClickingTogglesState (true);
        eqButton.setTooltip ("EQ in / out");
        compButton.setTooltip ("Compressor in / out (set its threshold below 0 dB to hear it work)");
        modeButton.setTooltip ("Compressor mode: Leveler (gentle, slow), Compressor, Limiter");
        eqButton.onClick   = [this] { setNow (ConsolePlugin::eqIn, eqButton.getToggleState() ? 1.0f : 0.0f, "EQ In"); };
        compButton.onClick = [this] { setNow (ConsolePlugin::compIn, compButton.getToggleState() ? 1.0f : 0.0f, "Compressor In"); };
        modeButton.onClick = [this]
        {
            auto* c = ConsolePlugin::get (track, false);
            const int mode = c != nullptr ? juce::roundToInt (c->getValue (ConsolePlugin::compMode)) : 1;
            setNow (ConsolePlugin::compMode, (float) ((mode + 1) % 3), "Compressor Mode");
        };

        refresh();
    }

    ~ConsoleSection() override
    {
        for (auto* s : sliders)
            s->setLookAndFeel (nullptr);
    }

    static constexpr int preferredHeight = 268;

    // Follows the plugin (automation, undo, another view) unless a knob is held.
    void refresh()
    {
        auto* c = ConsolePlugin::get (track, false);

        for (int i = 0; i < sliders.size(); ++i)
            if (! sliders[i]->isMouseButtonDown())
            {
                const auto index = (ConsolePlugin::Index) indices[i];
                const auto v = c != nullptr ? c->getValue (index) : ConsolePlugin::controls[index].defaultValue;

                if (std::abs (sliders[i]->getValue() - v) > 1.0e-4)
                    sliders[i]->setValue (v, juce::dontSendNotification);
            }

        const bool eqIn = c == nullptr || c->getValue (ConsolePlugin::eqIn) >= 0.5f;
        const bool compIn = c != nullptr && c->getValue (ConsolePlugin::compIn) >= 0.5f;
        const int mode = c != nullptr ? juce::roundToInt (c->getValue (ConsolePlugin::compMode)) : 1;
        style (eqButton, "EQ", eqIn);
        style (compButton, "COMP", compIn);
        modeButton.setButtonText (mode == 0 ? "LEV" : mode == 1 ? "CMP" : "LIM");
        modeButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a2c2f));
        modeButton.setColour (juce::TextButton::textColourOffId, PT::textSecondary);

        const float gr = c != nullptr ? c->getGainReductionDb() : 0.0f;

        if (std::abs (gr - shownReduction) > 0.1f)
        {
            shownReduction = gr;
            repaint (grMeter);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (3, 2);
        auto knob = [this] (int i) { return sliders[i]; };

        // Trim and the filters.
        r.removeFromTop (11);
        auto row = r.removeFromTop (28);
        const int third = row.getWidth() / 3;
        knob (0)->setBounds (row.removeFromLeft (third));
        knob (1)->setBounds (row.removeFromLeft (third));
        knob (2)->setBounds (row);
        r.removeFromTop (12);

        // The EQ bands: gain (big), frequency (small).
        bandLabels.clear();

        for (int band = 0; band < 4; ++band)
        {
            auto line = r.removeFromTop (30);
            bandLabels.add (line.removeFromLeft (20));
            const int big = juce::jmin (30, line.getWidth() * 3 / 5);
            knob (3 + band * 2)->setBounds (line.removeFromLeft (big));
            knob (4 + band * 2)->setBounds (line.withSizeKeepingCentre (juce::jmin (22, line.getWidth()), 22));
        }

        r.removeFromTop (2);
        eqButton.setBounds (r.removeFromTop (15).reduced (8, 0));
        r.removeFromTop (6);

        // The compressor: threshold, makeup, mode, in, and its meter.
        r.removeFromTop (10);
        row = r.removeFromTop (30);
        knob (11)->setBounds (row.removeFromLeft (row.getWidth() / 2));
        knob (12)->setBounds (row);
        grMeter = r.removeFromTop (6).reduced (4, 1);
        r.removeFromTop (2);
        auto buttons = r.removeFromTop (15);
        modeButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (1, 0));
        compButton.setBounds (buttons.reduced (1, 0));
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (juce::Colour (0xff35383c));
        g.fillRoundedRectangle (area, 4.0f);
        g.setColour (juce::Colour (0xff4a4e53));
        g.drawRoundedRectangle (area, 4.0f, 1.0f);

        g.setColour (juce::Colour (0xffa3a8ad));
        g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
        const int w = getWidth();
        g.drawText ("TRIM    HP    LP", juce::Rectangle<int> (0, 2, w, 10), juce::Justification::centred);

        const char* bands[] = { "HF", "HMF", "LMF", "LF" };

        for (int i = 0; i < bandLabels.size(); ++i)
            g.drawText (bands[i], bandLabels[i], juce::Justification::centred);

        g.drawText ("THRESH   GAIN", juce::Rectangle<int> (0, sliders[11]->getY() - 10, w, 10), juce::Justification::centred);

        // Gain reduction, filling from the right.
        g.setColour (juce::Colour (0xff1c1d1f));
        g.fillRect (grMeter);
        const float fraction = juce::jlimit (0.0f, 1.0f, shownReduction / 20.0f);
        g.setColour (juce::Colour (0xffe8a33a));
        g.fillRect (grMeter.toFloat().withLeft ((float) grMeter.getRight() - grMeter.getWidth() * fraction));
    }

private:
    te::Track& track;
    ConsoleKnobLookAndFeel lookAndFeel;
    juce::OwnedArray<juce::Slider> sliders;
    juce::Array<int> indices;
    juce::TextButton eqButton, compButton, modeButton;
    juce::Array<juce::Rectangle<int>> bandLabels;
    juce::Rectangle<int> grMeter;
    float shownReduction = 0.0f;

    static juce::String describe (int index, float v)
    {
        auto& c = ConsolePlugin::controls[index];

        if (juce::String (c.unit) == "Hz")
        {
            if (index == ConsolePlugin::hpf && v <= 20.5f)    return "HP off";
            if (index == ConsolePlugin::lpf && v >= 19900.0f) return "LP off";
            return v >= 1000.0f ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz";
        }

        if (index == ConsolePlugin::compThreshold && v >= -0.05f)
            return "0 dB (no compression)";

        return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
    }

    static void style (juce::TextButton& b, const juce::String& text, bool on)
    {
        b.setButtonText (text);
        b.setToggleState (on, juce::dontSendNotification);
        b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a2c2f));
        b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3f9a55));
        b.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        b.setColour (juce::TextButton::textColourOffId, PT::textSecondary);
    }

    void gesture (int index, bool begin)
    {
        if (begin)
            track.edit.getUndoManager().beginNewTransaction (ConsolePlugin::controls[index].name);

        if (auto* c = ConsolePlugin::get (track, begin))
            if (auto* p = c->getParameter ((ConsolePlugin::Index) index))
            {
                if (begin) p->parameterChangeGestureBegin();
                else       p->parameterChangeGestureEnd();
            }
    }

    void set (int index, float value)
    {
        if (auto* c = ConsolePlugin::get (track, true))
            if (auto* p = c->getParameter ((ConsolePlugin::Index) index))
                p->setParameter (value, juce::sendNotification);
    }

    void setNow (int index, float value, const juce::String& undoName)
    {
        track.edit.getUndoManager().beginNewTransaction (undoName);
        set (index, value);
        refresh();
    }
};
