#pragma once

#include <JuceHeader.h>
#include "pt/PTColours.h"
#include "ui/HardwareStyle.h"

namespace te = tracktion;

// A rotary knob bound to one plugin parameter, for ToneMatic's own plugin
// windows, in the hardware style (ui/HardwareStyle.h): a skirted metal knob
// with an accent value arc, its name engraved under it and an LCD readout
// (double-click it to type a value). Drag (Shift for fine), double-click the
// knob to reset. Call refresh() from a timer so automation shows.
class ParamKnob : public juce::Component
{
public:
    ParamKnob (te::AutomatableParameter& p, juce::String label, juce::Colour accent,
               const HardwareStyle::Look& look = HardwareStyle::defaultLook()) : param (p)
    {
        lookAndFeel.accent = accent;
        lookAndFeel.look = look;
        slider.setName (p.getParameterName());   // picks the knob's cap colour (HardwareStyle::capColourFor)
        slider.setTitle (label);                 // (what a screen reader calls it)
        slider.setLookAndFeel (&lookAndFeel);
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        slider.setNormalisableRange (juce::NormalisableRange<double> (p.getValueRange().getStart(), p.getValueRange().getEnd(),
                                                                      (double) p.valueRange.interval, (double) p.valueRange.skew));
        slider.setMouseDragSensitivity (220);
        slider.setVelocityModeParameters (0.4, 1, 0.0, false, juce::ModifierKeys::shiftModifier);
        slider.setScrollWheelEnabled (false);
        slider.setValue (p.getCurrentValue(), juce::dontSendNotification);
        slider.setDoubleClickReturnValue (true, p.getDefaultValue().value_or (p.getCurrentValue()));
        slider.onValueChange = [this] { param.setParameter ((float) slider.getValue(), juce::sendNotification); updateValue(); };
        slider.onDragStart = [this] { param.parameterChangeGestureBegin(); };
        slider.onDragEnd = [this] { param.parameterChangeGestureEnd(); };
        addAndMakeVisible (slider);

        name.setText (label.toUpperCase(), juce::dontSendNotification);
        HardwareStyle::styleCaption (name, look);
        addAndMakeVisible (name);

        HardwareStyle::styleReadout (value, accent);
        value.setEditable (false, true, false);
        value.setTooltip ("Double-click to type a value");
        value.onTextChange = [this]
        {
            const auto range = param.getValueRange();
            auto typed = param.stringToValueFunction != nullptr ? param.stringToValue (value.getText()) : value.getText().getFloatValue();
            param.setParameter (juce::jlimit (range.getStart(), range.getEnd(), typed), juce::sendNotification);
            refresh();
            updateValue();
        };
        addAndMakeVisible (value);
        updateValue();
    }

    ~ParamKnob() override
    {
        slider.setLookAndFeel (nullptr);
    }

    // For ranges best heard on a curve (a frequency, a time): the knob's middle there.
    void setSkewFromMidPoint (double mid)   { slider.setSkewFactorFromMidPoint (mid); }

    void refresh()
    {
        if (! slider.isMouseButtonDown() && slider.getValue() != param.getCurrentValue())
            slider.setValue (param.getCurrentValue(), juce::dontSendNotification);

        updateValue();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (4, 2);
        value.setBounds (r.removeFromBottom (18).reduced (6, 0));
        name.setBounds (r.removeFromBottom (17));
        const int side = juce::jmin (r.getWidth(), r.getHeight());
        slider.setBounds (r.withSizeKeepingCentre (side, side));
    }

private:
    te::AutomatableParameter& param;
    HardwareStyle::KnobLookAndFeel lookAndFeel;
    juce::Slider slider;
    juce::Label name, value;

    void updateValue()
    {
        if (value.isBeingEdited())
            return;

        auto text = HardwareStyle::tidyNumber (param.getCurrentValueAsStringWithLabel());

        if (value.getText() != text)
            value.setText (text, juce::dontSendNotification);
    }
};
