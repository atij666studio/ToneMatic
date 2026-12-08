#include "PTLookAndFeel.h"
#include "PTColours.h"
#include "../ui/HardwareStyle.h"
#include "../Language.h"

void PTLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                                      float sliderPos, float minSliderPos, float maxSliderPos,
                                      juce::Slider::SliderStyle style, juce::Slider& slider)
{
    if (style != juce::Slider::LinearVertical || ! (bool) slider.getProperties()["tonematicFader"])
        return LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);

    const float cx = (float) x + (float) width * (width > 44 ? 0.62f : 0.5f);

    // The dB scale, where there's room for it.
    if (width > 44)
    {
        g.setFont (juce::FontOptions (8.5f));

        for (float db : { 6.0f, 0.0f, -5.0f, -10.0f, -15.0f, -20.0f, -30.0f, -40.0f, -60.0f })
        {
            if (db < slider.getMinimum() || db > slider.getMaximum())
                continue;

            const float ty = (float) slider.getPositionOfValue (db);
            g.setColour (db == 0.0f ? PT::textSecondary : PT::textDimmed);
            g.fillRect (cx - 14.0f, ty, db == 0.0f ? 8.0f : 5.0f, 1.0f);
            g.drawText (db > 0.0f ? "+" + juce::String ((int) db) : juce::String ((int) db),
                        juce::Rectangle<float> ((float) x, ty - 6.0f, cx - 16.0f - (float) x, 12.0f), juce::Justification::centredRight);
        }
    }

    const float capW = juce::jmin (30.0f, (float) width - 6.0f);
    const bool active = slider.isMouseOverOrDragging();

    switch (PT::faderLook)
    {
        case PT::FaderLook::rounded:
        {
            // A thin groove and a rounded, lit pill with a reading line (Logic's way).
            g.setColour (PT::recessedBg.darker (0.4f));
            g.fillRoundedRectangle ({ cx - 2.0f, (float) y + 4.0f, 4.0f, (float) height - 8.0f }, 2.0f);
            const float capH = height > 140 ? 24.0f : 16.0f;
            auto cap = juce::Rectangle<float> (capW - 4.0f, capH).withCentre ({ cx, sliderPos });
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRoundedRectangle (cap.translated (0.0f, 2.0f), capH * 0.5f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd6d8dc).brighter (active ? 0.1f : 0.0f), 0.0f, cap.getY(),
                                                     juce::Colour (0xff8e9196), 0.0f, cap.getBottom(), false));
            g.fillRoundedRectangle (cap, capH * 0.5f);
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.drawRoundedRectangle (cap.reduced (0.5f), capH * 0.5f, 1.0f);
            g.fillRect (cap.reduced (5.0f, 0.0f).withHeight (1.5f).withCentre (cap.getCentre()));
            break;
        }

        case PT::FaderLook::minimal:
        {
            // A hairline track and a slim flat cap in the theme's colours (Reaper's way).
            g.setColour (PT::recessedBg.darker (0.3f));
            g.fillRect (juce::Rectangle<float> (cx - 1.5f, (float) y + 4.0f, 3.0f, (float) height - 8.0f));
            auto cap = juce::Rectangle<float> (capW - 6.0f, 10.0f).withCentre ({ cx, sliderPos });
            g.setColour (active ? PT::buttonFaceLit.brighter (0.2f) : PT::buttonFaceLit);
            g.fillRoundedRectangle (cap, juce::jmin (PT::cornerRadius, 3.0f));
            g.setColour (PT::toolSelected);
            g.fillRect (cap.reduced (2.0f, 0.0f).withHeight (2.0f).withCentre (cap.getCentre()));
            break;
        }

        case PT::FaderLook::console:
        default:
        {
            // The slot, then the cap: a console fader (HardwareStyle).
            HardwareStyle::drawFaderSlot (g, { cx - 3.0f, (float) y + 4.0f, 6.0f, (float) height - 8.0f });
            const float capH = height > 220 ? 34.0f : height > 140 ? 26.0f : 18.0f;
            HardwareStyle::drawFaderCap (g, { cx - capW * 0.5f, sliderPos - capH * 0.5f, capW, capH }, active);
            break;
        }
    }
}

PTLookAndFeel::PTLookAndFeel()
{
    refreshColours();
}

// From the palette as the current theme set it (Themes.h).
void PTLookAndFeel::refreshColours()
{
    // JUCE's own widgets (the menu bar above all) draw from the colour scheme;
    // set it first, as it resets every colour below.
    setColourScheme ({ PT::windowBg, PT::panelBg, PT::headerBg, PT::gridLine, PT::textPrimary,
                       PT::buttonFace, PT::textPrimary, PT::toolSelected, PT::textPrimary });

    setColour (juce::PopupMenu::backgroundColourId, PT::panelBg);
    setColour (juce::PopupMenu::textColourId, PT::textPrimary);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, PT::toolSelected);
    setColour (juce::PopupMenu::headerTextColourId, PT::textSecondary);
    setColour (juce::TextEditor::backgroundColourId, PT::recessedBg);
    setColour (juce::TextEditor::textColourId, PT::textPrimary);
    // A visible edge, so a dialog's empty field reads as one (dark on dark, it didn't).
    setColour (juce::TextEditor::outlineColourId, PT::textDimmed.withAlpha (0.7f));
    setColour (juce::TextEditor::focusedOutlineColourId, PT::toolSelected);
    // Selected text (renaming a track, a clip, a field): a light block with
    // dark text, plain to see -- JUCE's default is barely there on a dark field.
    setColour (juce::TextEditor::highlightColourId, PT::textPrimary);
    setColour (juce::TextEditor::highlightedTextColourId, PT::recessedBg);
    setColour (juce::CaretComponent::caretColourId, PT::textPrimary);

    // Table headers (Plugin Manager, Album Assembly...): dark like the rest, not JUCE's light grey.
    setColour (juce::TableHeaderComponent::backgroundColourId, PT::headerBg);
    setColour (juce::TableHeaderComponent::textColourId, PT::textSecondary);
    setColour (juce::TableHeaderComponent::outlineColourId, PT::recessedBg);
    setColour (juce::TableHeaderComponent::highlightColourId, PT::buttonFaceLit);
    setColour (juce::ListBox::backgroundColourId, PT::recessedBg);
    setColour (juce::ResizableWindow::backgroundColourId, PT::windowBg);

    setColour (juce::Label::textColourId, PT::textPrimary);

    // A label being typed into (renaming a track...): its own dark field with
    // light text, whatever the label's colours -- the track name's light field
    // left the typing white on white.
    setColour (juce::Label::backgroundWhenEditingColourId, PT::recessedBg);
    setColour (juce::Label::textWhenEditingColourId, PT::textPrimary);
    setColour (juce::Label::outlineWhenEditingColourId, PT::toolSelected);

    setColour (juce::TextButton::buttonColourId, PT::buttonFace);
    setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
    setColour (juce::TextButton::textColourOffId, PT::textPrimary);
    setColour (juce::TextButton::textColourOnId, PT::textPrimary);

    setColour (juce::Slider::trackColourId, PT::recessedBg);
    setColour (juce::Slider::thumbColourId, PT::textSecondary);
    setColour (juce::Slider::backgroundColourId, PT::recessedBg);
    setColour (juce::Slider::rotarySliderOutlineColourId, PT::recessedBg.darker (0.3f));

    setColour (juce::DocumentWindow::backgroundColourId, PT::windowBg);
    setColour (juce::AlertWindow::backgroundColourId, PT::panelBg);
    setColour (juce::AlertWindow::textColourId, PT::textPrimary);
    setColour (juce::AlertWindow::outlineColourId, PT::buttonFace);

    // The rest of JUCE's own pieces, in the theme rather than their defaults.
    setColour (juce::ToggleButton::textColourId, PT::textPrimary);
    setColour (juce::ToggleButton::tickColourId, juce::Colours::white);
    setColour (juce::ToggleButton::tickDisabledColourId, PT::textDimmed);
    setColour (juce::ProgressBar::backgroundColourId, PT::recessedBg);
    setColour (juce::ProgressBar::foregroundColourId, PT::toolSelected);
    setColour (juce::TooltipWindow::backgroundColourId, PT::headerBg);
    setColour (juce::TooltipWindow::textColourId, PT::textPrimary);
    setColour (juce::TooltipWindow::outlineColourId, PT::buttonFace);
    setColour (juce::BubbleComponent::backgroundColourId, PT::panelBg);
    setColour (juce::BubbleComponent::outlineColourId, PT::buttonFace);
    setColour (juce::TreeView::backgroundColourId, PT::recessedBg);
    setColour (juce::TreeView::linesColourId, PT::textDimmed);
    setColour (juce::TreeView::selectedItemBackgroundColourId, PT::toolSelected);
    setColour (juce::DirectoryContentsDisplayComponent::textColourId, PT::textPrimary);
    setColour (juce::DirectoryContentsDisplayComponent::highlightColourId, PT::toolSelected);
    setColour (juce::DirectoryContentsDisplayComponent::highlightedTextColourId, juce::Colours::white);
    setColour (juce::ListBox::outlineColourId, PT::recessedBg);
    setColour (juce::ListBox::textColourId, PT::textPrimary);
    setColour (juce::GroupComponent::outlineColourId, PT::buttonFace);
    setColour (juce::GroupComponent::textColourId, PT::textSecondary);
    setColour (juce::HyperlinkButton::textColourId, PT::toolSelected.brighter (0.4f));

    setColour (juce::ComboBox::backgroundColourId, PT::buttonFace);
    setColour (juce::ComboBox::textColourId, PT::textPrimary);

    setColour (juce::ScrollBar::thumbColourId, PT::buttonFaceLit);
    setColour (juce::ColourSelector::backgroundColourId, PT::panelBg);
    setColour (juce::ColourSelector::labelTextColourId, PT::textPrimary);

    // The theme's font, everywhere the default one is asked for.
    setDefaultSansSerifTypefaceName (PT::fontName);
}

void PTLookAndFeel::drawAlertBox (juce::Graphics& g, juce::AlertWindow& alert,
                                  const juce::Rectangle<int>&, juce::TextLayout& textLayout)
{
    auto bounds = alert.getLocalBounds().toFloat();
    g.setColour (alert.findColour (juce::AlertWindow::backgroundColourId));
    g.fillRoundedRectangle (bounds, 4.0f);
    g.setColour (alert.findColour (juce::AlertWindow::outlineColourId));
    g.drawRoundedRectangle (bounds.reduced (0.5f), 4.0f, 1.0f);

    // The text sits where AlertWindow laid it out: 80 pixels in when there's an icon.
    const bool hasIcon = alert.getAlertType() != juce::MessageBoxIconType::NoIcon;

    if (hasIcon)
    {
        const bool warning = alert.getAlertType() == juce::MessageBoxIconType::WarningIcon;
        const auto badge = juce::Rectangle<float> (26.0f, 26.0f).withCentre ({ 40.0f, 42.0f });
        g.setColour (warning ? PT::muteLit : PT::toolSelected);
        g.fillEllipse (badge);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        g.drawText (warning ? "!" : alert.getAlertType() == juce::MessageBoxIconType::InfoIcon ? "i" : "?",
                    badge, juce::Justification::centred, false);
    }

    g.setColour (alert.findColour (juce::AlertWindow::textColourId));
    textLayout.draw (g, juce::Rectangle<float> (hasIcon ? 80.0f : 0.0f, 30.0f, bounds.getWidth() - (hasIcon ? 80.0f : 0.0f),
                                                 bounds.getHeight() - (float) getAlertWindowButtonHeight() - 20.0f));
}

void PTLookAndFeel::drawTickBox (juce::Graphics& g, juce::Component& component, float x, float y, float w, float h,
                                 bool ticked, bool isEnabled, bool highlighted, bool /*down*/)
{
    const auto box = juce::Rectangle<float> (x, y, w, h).reduced (0.5f);
    const float alpha = isEnabled ? 1.0f : 0.45f;

    g.setColour ((ticked ? PT::toolSelected : PT::recessedBg).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (box, 2.5f);
    g.setColour ((ticked ? PT::toolSelected.brighter (0.3f) : highlighted ? PT::textSecondary : PT::textDimmed).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (box, 2.5f, 1.0f);

    if (ticked)
    {
        juce::Path tick;
        tick.startNewSubPath (box.getX() + box.getWidth() * 0.24f, box.getCentreY() + box.getHeight() * 0.02f);
        tick.lineTo (box.getX() + box.getWidth() * 0.43f, box.getBottom() - box.getHeight() * 0.27f);
        tick.lineTo (box.getRight() - box.getWidth() * 0.22f, box.getY() + box.getHeight() * 0.27f);
        g.setColour (juce::Colours::white.withMultipliedAlpha (alpha));
        g.strokePath (tick, juce::PathStrokeType (juce::jmax (1.5f, w * 0.13f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::ignoreUnused (component);
}

juce::Font PTLookAndFeel::getAlertWindowTitleFont()     { return juce::FontOptions (17.0f, juce::Font::bold); }
juce::Font PTLookAndFeel::getAlertWindowMessageFont()   { return juce::FontOptions (14.0f); }

void PTLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button,
                                     bool /*shouldDrawButtonAsHighlighted*/, bool /*shouldDrawButtonAsDown*/)
{
    auto font = getTextButtonFont (button, button.getHeight());
    g.setFont (font);
    g.setColour (button.findColour (button.getToggleState() ? juce::TextButton::textColourOnId
                                                              : juce::TextButton::textColourOffId)
                     .withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f));

    auto bounds = button.getLocalBounds().reduced (3, 0);

    // drawFittedText shrinks the font to fit rather than truncating with
    // an ellipsis -- what we want for a "Select"/"Scrub"-width label on a
    // narrow button, and for a single "R"/"S"/"M"/"I" it just renders at
    // full size since it already fits.
    g.drawFittedText (Language::display (button.getButtonText()), bounds, juce::Justification::centred, 1, 0.7f);
}

void PTLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                                      bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown)
{
    // (LookAndFeel_V4's, with the text in the chosen language)
    const auto fontSize = juce::jmin (15.0f, (float) button.getHeight() * 0.75f);
    const auto tickWidth = fontSize * 1.1f;

    drawTickBox (g, button, 4.0f, ((float) button.getHeight() - tickWidth) * 0.5f, tickWidth, tickWidth, button.getToggleState(),
                 button.isEnabled(), shouldDrawButtonAsHighlighted, shouldDrawButtonAsDown);

    g.setColour (button.findColour (juce::ToggleButton::textColourId));
    g.setFont (fontSize);

    if (! button.isEnabled())
        g.setOpacity (0.5f);

    g.drawFittedText (Language::display (button.getButtonText()),
                      button.getLocalBounds().withTrimmedLeft (juce::roundToInt (tickWidth) + 10).withTrimmedRight (2),
                      juce::Justification::centredLeft, 10);
}

void PTLookAndFeel::drawLabel (juce::Graphics& g, juce::Label& label)
{
    // A label the user can type into holds their own text (a name, a value): left as it is.
    if (label.isEditable() || label.isBeingEdited())
        return LookAndFeel_V4::drawLabel (g, label);

    // (LookAndFeel_V2's, with the text in the chosen language)
    g.fillAll (label.findColour (juce::Label::backgroundColourId));

    const auto alpha = label.isEnabled() ? 1.0f : 0.5f;
    const juce::Font font (getLabelFont (label));
    const auto textArea = getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());

    g.setColour (label.findColour (juce::Label::textColourId).withMultipliedAlpha (alpha));
    g.setFont (font);
    g.drawFittedText (Language::display (label.getText()), textArea, label.getJustificationType(),
                      juce::jmax (1, (int) ((float) textArea.getHeight() / font.getHeight())), label.getMinimumHorizontalScale());

    g.setColour (label.findColour (juce::Label::outlineColourId).withMultipliedAlpha (alpha));
    g.drawRect (label.getLocalBounds());
}

void PTLookAndFeel::drawComboBoxTextWhenNothingSelected (juce::Graphics& g, juce::ComboBox& box, juce::Label& label)
{
    // (LookAndFeel_V2's, with the text in the chosen language)
    g.setColour (findColour (juce::ComboBox::textColourId).withMultipliedAlpha (0.5f));

    const auto font = label.getLookAndFeel().getLabelFont (label);
    const auto textArea = getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());

    g.setFont (font);
    g.drawFittedText (Language::display (box.getTextWhenNothingSelected()), textArea, label.getJustificationType(),
                      juce::jmax (1, (int) ((float) textArea.getHeight() / font.getHeight())), label.getMinimumHorizontalScale());
}

void PTLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                       bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                                       const juce::String& shortcutKeyText, const juce::Drawable* icon, const juce::Colour* textColour)
{
    LookAndFeel_V4::drawPopupMenuItem (g, area, isSeparator, isActive, isHighlighted, isTicked, hasSubMenu, Language::display (text),
                                       shortcutKeyText, icon, textColour);
}

void PTLookAndFeel::getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                               int& idealWidth, int& idealHeight)
{
    LookAndFeel_V4::getIdealPopupMenuItemSize (Language::display (text), isSeparator, standardMenuItemHeight, idealWidth, idealHeight);
}

void PTLookAndFeel::drawGroupComponentOutline (juce::Graphics& g, int w, int h, const juce::String& text,
                                               const juce::Justification& justification, juce::GroupComponent& group)
{
    LookAndFeel_V4::drawGroupComponentOutline (g, w, h, Language::display (text), justification, group);
}

juce::Rectangle<int> PTLookAndFeel::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea)
{
    return LookAndFeel_V4::getTooltipBounds (Language::display (tipText), screenPos, parentArea);
}

void PTLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    LookAndFeel_V4::drawTooltip (g, Language::display (text), width, height);
}

void PTLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
                                           bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown)
{
    // The theme's buttons: flat (Pro Tools, Reaper), raised (Logic, Cubase) or glossy, at its corner radius.
    HardwareStyle::drawThemedButton (g, button.getLocalBounds().toFloat(), backgroundColour,
                                     shouldDrawButtonAsHighlighted, shouldDrawButtonAsDown);
}

void PTLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                      float sliderPos, float startAngle, float endAngle, juce::Slider& slider)
{
    if (! (bool) slider.getProperties()["tonematicPan"])
        return LookAndFeel_V4::drawRotarySlider (g, x, y, width, height, sliderPos, startAngle, endAngle, slider);

    auto area = juce::Rectangle<int> (x, y, width, height).toFloat();
    const auto centre = area.getCentre();
    const float radius = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - 4.0f;
    const float angle = startAngle + sliderPos * (endAngle - startAngle);

    auto pointAt = [centre] (float a, float dist)
    {
        return centre.getPointOnCircumference (dist, a);
    };

    // L, C and R ticks just outside the knob.
    g.setColour (PT::textSecondary.withAlpha (0.7f));

    for (auto a : { startAngle, (startAngle + endAngle) * 0.5f, endAngle })
        g.drawLine ({ pointAt (a, radius + 1.5f), pointAt (a, radius + 4.0f) }, 1.2f);

    if (PT::knobLook == PT::KnobLook::flat)
    {
        // A flat disc, the value as an arc from the centre (Logic's, Reaper's way).
        const float r = radius - 1.0f;
        g.setColour (PT::recessedBg);
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (centre));
        g.setColour (slider.isMouseOverOrDragging() ? PT::buttonFaceLit.brighter (0.15f) : PT::buttonFaceLit);
        g.fillEllipse (juce::Rectangle<float> (r * 1.4f, r * 1.4f).withCentre (centre));

        const float mid = (startAngle + endAngle) * 0.5f;
        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, r - 1.5f, r - 1.5f, 0.0f, juce::jmin (mid, angle), juce::jmax (mid, angle), true);
        g.setColour (slider.isEnabled() ? PT::toolSelected : PT::textDimmed);
        g.strokePath (arc, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour (PT::textPrimary);
        g.drawLine ({ pointAt (angle, r * 0.15f), pointAt (angle, r * 0.7f) }, 1.6f);
        return;
    }

    // The knob itself: the console knob, with a grey cap.
    HardwareStyle::drawKnob (g, centre, radius, angle, startAngle, endAngle,
                             slider.isEnabled() ? juce::Colour (0xffbfc3c7) : juce::Colour (0xff6a6d72),
                             slider.isMouseOverOrDragging(), false);
}
