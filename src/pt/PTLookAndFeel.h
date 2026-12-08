#pragma once

#include <JuceHeader.h>

// Global look and feel: mostly a colour scheme (see PTColours.h) applied
// via standard JUCE ColourIds, plus flatter/squarer buttons than JUCE's
// default rounded ones -- Pro Tools' own buttons are close to rectangular
// with only a tiny corner radius. Component-specific chrome (transport
// buttons, tool selectors, the big counter, track headers, clips) is drawn
// by those components directly against the PT:: palette rather than here;
// this class covers the defaults everything else falls back to.
class PTLookAndFeel : public juce::LookAndFeel_V4
{
public:
    PTLookAndFeel();

    // Re-reads the palette (after a theme change, Themes.h).
    void refreshColours();

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                                bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;

    // LookAndFeel_V4's default text indent is corner-radius-based, sized
    // for normal-width buttons -- it eats most of the space on our small
    // square R/S/M/I track-header buttons, leaving no room even for a
    // single character. A small fixed indent plus auto-fit text fixes
    // that without affecting the rest of the app's buttons.
    void drawButtonText (juce::Graphics&, juce::TextButton&,
                          bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;

    // Text on buttons, check boxes, labels (not editable ones), combo boxes, list items,
    // group boxes and tooltips is drawn in the chosen language (Language::display) --
    // the components keep their English text, so nothing that reads it back changes.
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;
    void drawComboBoxTextWhenNothingSelected (juce::Graphics&, juce::ComboBox&, juce::Label&) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                            bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* textColour) override;
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                    int& idealWidth, int& idealHeight) override;
    void drawGroupComponentOutline (juce::Graphics&, int w, int h, const juce::String& text, const juce::Justification&,
                                    juce::GroupComponent&) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;

    // Mixer faders (sliders with the "tonematicFader" property, in dB): a dark
    // groove, a dB scale beside it and a hardware-style cap, as on a console.
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;

    // Pan knobs (sliders with the "tonematicPan" property): a small grey
    // hardware knob with a white pointer and L / C / R ticks, as on PT's and
    // Logic's mixers -- no glowing ring.
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float startAngle, float endAngle, juce::Slider&) override;

    // Message boxes ("Save changes?", warnings, progress windows): the theme's
    // panel with a small badge for the kind of message -- not JUCE's
    // oversized teal "?" and red "!".
    void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;

    // Check boxes: a square in the theme's colours, filled with the accent and a
    // white tick when on (JUCE's is a pale outline with a thin tick).
    void drawTickBox (juce::Graphics&, juce::Component&, float x, float y, float w, float h,
                      bool ticked, bool isEnabled, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
};
