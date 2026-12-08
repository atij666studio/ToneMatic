#pragma once

#include <JuceHeader.h>
#include "pt/PTLookAndFeel.h"
#include "ui/HardwareStyle.h"

// The controls inside a built-in plugin's own window, as hardware: buttons are
// black keycaps (lit with a lamp when on), menus are little lit display
// windows, horizontal sliders are a slot with a metal thumb. Everything else
// (popup menus, text editors) stays as the app's. Set on the editor by
// PluginHosting::createEditorFor, for ToneMatic's own editors that don't set
// a look of their own.
class PanelLookAndFeel : public PTLookAndFeel
{
public:
    PanelLookAndFeel()
    {
        setColour (juce::ComboBox::textColourId, displayLight);
        setColour (juce::ComboBox::arrowColourId, displayLight);
        setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff0c0f0e));
        setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxTextColourId, displayLight);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colour (0xff0c0f0e));
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::black);
    }

    static PanelLookAndFeel& get()
    {
        static PanelLookAndFeel instance;
        return instance;
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (1.0f, 1.0f);
        const bool on = b.getToggleState();
        const auto onColour = b.findColour (juce::TextButton::buttonOnColourId);

        // The keycap: a shadow, the black cap lit from above, its top edge catching the light.
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillRoundedRectangle (r.translated (0.0f, down ? 0.5f : 1.5f), 3.0f);
        const auto face = r.withTrimmedBottom (down ? 0.0f : 1.0f).translated (0.0f, down ? 1.0f : 0.0f);
        const auto base = on ? onColour.withMultipliedBrightness (0.85f) : juce::Colour (0xff2a2c30);
        g.setGradientFill (juce::ColourGradient (base.brighter (over ? 0.35f : 0.22f), 0.0f, face.getY(), base.darker (0.35f), 0.0f, face.getBottom(), false));
        g.fillRoundedRectangle (face, 3.0f);
        g.setColour (juce::Colours::white.withAlpha (0.16f));
        g.drawHorizontalLine ((int) face.getY() + 1, face.getX() + 3.0f, face.getRight() - 3.0f);
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.drawRoundedRectangle (face, 3.0f, 1.0f);

        if (on)
        {
            g.setColour (onColour.brighter (0.4f).withAlpha (0.35f));
            g.drawRoundedRectangle (face.reduced (1.0f), 2.5f, 1.2f);
        }
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down) override
    {
        auto r = b.getLocalBounds().reduced (4, 0).translated (0, down ? 1 : 0);
        g.setColour (b.getToggleState() ? juce::Colours::white : juce::Colour (0xffd9dce0).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.45f));
        g.setFont (juce::Font (juce::FontOptions (juce::jlimit (8.0f, 11.0f, (float) b.getHeight() * 0.42f), juce::Font::bold)).withExtraKerningFactor (0.08f));
        g.drawFittedText (b.getButtonText().toUpperCase(), r, juce::Justification::centred, 1, 0.55f);
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box) override
    {
        auto r = juce::Rectangle<float> ((float) width, (float) height).reduced (1.0f);
        HardwareStyle::drawDisplayWindow (g, r, juce::Colour (0xff0c0f0e));

        juce::Path arrow;
        const float ax = r.getRight() - 12.0f, ay = r.getCentreY();
        arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
        g.setColour (box.findColour (juce::ComboBox::arrowColourId).withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.4f));
        g.fillPath (arrow);
    }

    juce::Font getComboBoxFont (juce::ComboBox& box) override
    {
        return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), juce::jlimit (10.0f, 13.0f, (float) box.getHeight() * 0.5f), juce::Font::bold));
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (6, 1, box.getWidth() - 24, box.getHeight() - 2);
        label.setFont (getComboBoxFont (box));
    }

    void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle style, juce::Slider& s) override
    {
        if (s.getProperties().contains ("tonematicFader") || (style != juce::Slider::LinearHorizontal && style != juce::Slider::LinearVertical))
            return PTLookAndFeel::drawLinearSlider (g, x, y, width, height, pos, minPos, maxPos, style, s);

        const bool horizontal = style == juce::Slider::LinearHorizontal;
        const auto area = juce::Rectangle<int> (x, y, width, height).toFloat();
        const auto slot = horizontal ? area.withSizeKeepingCentre (area.getWidth(), 5.0f) : area.withSizeKeepingCentre (5.0f, area.getHeight());
        HardwareStyle::drawFaderSlot (g, slot);

        // The travel so far, lit faintly in the track colour.
        const auto lit = s.findColour (juce::Slider::trackColourId);
        g.setColour (lit.withAlpha (0.55f));
        g.fillRoundedRectangle (horizontal ? slot.withRight (pos).reduced (0.0f, 1.5f) : slot.withTop (pos).reduced (1.5f, 0.0f), 1.0f);

        // The thumb: brushed metal with a line across it where it reads.
        const auto thumb = horizontal ? juce::Rectangle<float> (12.0f, juce::jmin (20.0f, area.getHeight())).withCentre ({ pos, area.getCentreY() })
                                      : juce::Rectangle<float> (juce::jmin (20.0f, area.getWidth()), 12.0f).withCentre ({ area.getCentreX(), pos });
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRoundedRectangle (thumb.translated (0.0f, 1.5f), 2.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe4e6e9), thumb.getX(), thumb.getY(), juce::Colour (0xff7d8187), thumb.getX(), thumb.getBottom(), false));
        g.fillRoundedRectangle (thumb, 2.0f);
        g.setColour (juce::Colour (0xff1c1e21));

        if (horizontal)
            g.fillRect (thumb.withSizeKeepingCentre (1.5f, thumb.getHeight() - 4.0f));
        else
            g.fillRect (thumb.withSizeKeepingCentre (thumb.getWidth() - 4.0f, 1.5f));
    }

private:
    const juce::Colour displayLight { 0xffffb54a };
};
