#pragma once

#include <JuceHeader.h>
#include "ui/HardwareStyle.h"

namespace te = tracktion;

// The parts the built-in plugins' hardware panels are made of (ui/BuiltInPanels):
// knobs with a printed scale, lit push buttons, rows of selector buttons, an
// analogue VU meter with real ballistics, a lit display window, and the rack
// unit around them (ears, mounting slots, screws, the maker's badge). Drawn
// with HardwareStyle's finishes and knobs, so a panel matches the rest of
// ToneMatic's gear. Every control drives the plugin's real parameter (or a
// stored value) through a Binding, each drag one undo step.
namespace Rack
{
    //==============================================================================
    // What a control drives.
    struct Binding
    {
        std::function<double()> get;
        std::function<void (double)> set;
        std::function<void()> begin, end;
        juce::NormalisableRange<double> range { 0.0, 1.0 };
        double defaultValue = 0.0;
        std::function<juce::String (double)> text;   // the value as the plugin prints it
    };

    inline Binding bind (te::AutomatableParameter& p)
    {
        te::AutomatableParameter::Ptr ptr (&p);
        Binding b;
        b.get = [ptr] { return (double) ptr->getCurrentValue(); };
        b.set = [ptr] (double v) { ptr->setParameter ((float) v, juce::sendNotification); };
        b.begin = [ptr] { ptr->parameterChangeGestureBegin(); };
        b.end = [ptr] { ptr->parameterChangeGestureEnd(); };
        b.range = { p.getValueRange().getStart(), p.getValueRange().getEnd(), (double) p.valueRange.interval, (double) p.valueRange.skew };
        b.defaultValue = p.getDefaultValue().value_or (p.getCurrentValue());
        b.text = [ptr] (double v) -> juce::String
        {
            return ptr->valueToStringFunction ? HardwareStyle::tidyNumber (ptr->valueToString ((float) v)) : juce::String (v, 2);
        };
        return b;
    }

    // A stored value that isn't an automatable parameter (the Delay's time): set through the undo manager.
    template <typename T>
    Binding bindValue (juce::CachedValue<T>& value, juce::UndoManager* um, juce::NormalisableRange<double> range, double defaultValue,
                       std::function<juce::String (double)> text, const juce::String& undoName)
    {
        Binding b;
        auto* v = &value;
        b.get = [v] { return (double) v->get(); };
        b.set = [v, um] (double x) { v->setValue ((T) x, um); };
        b.begin = [um, undoName] { if (um != nullptr) um->beginNewTransaction (undoName); };
        b.end = [] {};
        b.range = range;
        b.defaultValue = defaultValue;
        b.text = std::move (text);
        return b;
    }

    // A scale's printed number from the plugin's own text: "-24.0 dB" -> "-24", "2.00 : 1" -> "2", "1500 Hz" -> "1.5k".
    inline juce::String shortScale (const juce::String& text)
    {
        auto t = text.trim();
        int end = 0;

        while (end < t.length() && (juce::CharacterFunctions::isDigit (t[end]) || t[end] == '.' || (end == 0 && (t[end] == '-' || t[end] == '+'))))
            ++end;

        if (end == 0)
            return t.substring (0, 4);

        auto v = t.substring (0, end).getDoubleValue();
        const auto unit = t.substring (end).trim().toLowerCase();

        if (unit.startsWith ("k"))
            v *= 1000.0;   // ("1.5 kHz")

        // Round numbers, as a printed scale has: two significant figures, whole numbers from 3 up.
        if (std::abs (v) >= 10.0)
        {
            const double p = std::pow (10.0, std::floor (std::log10 (std::abs (v))) - 1.0);
            v = std::round (v / p) * p;
        }
        else if (std::abs (v) >= 3.0)
        {
            v = std::round (v);
        }

        if (std::abs (v) >= 1000.0)
            return juce::String (v / 1000.0, std::abs (v) >= 10000.0 || std::fmod (v, 1000.0) == 0.0 ? 0 : 1) + "k";

        if (std::abs (v) < 10.0 && std::abs (v - std::round (v)) > 0.05)
            return juce::String (v, 1);

        return juce::String (juce::roundToInt (v));
    }

    //==============================================================================
    // A knob: its name printed over it, a scale round it, the value shown while it's touched.
    class Knob : public juce::Component
    {
    public:
        Knob (Binding b, juce::String labelText, const HardwareStyle::Look& l, juce::Colour capColour, int printedNumbers = 5)
            : binding (std::move (b)), label (labelText.toUpperCase()), look (l), cap (capColour), numbers (printedNumbers)
        {
            lastValue = binding.get();
            setRepaintsOnMouseActivity (true);
            setTitle (labelText);          // (what a screen reader calls it)
            setWantsKeyboardFocus (true);  // arrow keys turn it (Shift: finer)
        }

        std::function<juce::String (double)> scaleText;   // (else shortScale of the plugin's text)
        bool labelBelow = false;

        void refresh()
        {
            const auto v = binding.get();

            if (std::abs (v - lastValue) > 1.0e-9)
            {
                lastValue = v;
                repaint();

                if (auto* handler = getAccessibilityHandler())
                    handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
            }
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            const float labelH = 13.0f;
            auto labelArea = labelBelow ? r.removeFromBottom (labelH) : r.removeFromTop (labelH);
            r.removeFromBottom (14.0f);   // (the value chip)

            const float radius = juce::jmin (r.getWidth() * 0.5f, r.getHeight() * 0.5f) - 2.0f;
            const auto centre = r.getCentre();
            const float pos = (float) binding.range.convertTo0to1 (juce::jlimit (binding.range.start, binding.range.end, binding.get()));
            const float angle = startAngle + pos * (endAngle - startAngle);

            // The printed scale: ticks round the knob, numbers at a few of them.
            // (A small knob prints only its ends and middle: more would run into its neighbours.)
            const int n = getWidth() < 100 ? juce::jmin (numbers, 3) : numbers;
            const float kr = n > 1 ? juce::jmax (8.0f, radius - 17.0f) : juce::jmax (8.0f, radius - 6.0f);   // (room left for the printed numbers)
            g.setColour (look.ink.withAlpha (0.8f));

            for (int i = 0; i <= 10; ++i)
            {
                const float a = startAngle + (endAngle - startAngle) * (float) i / 10.0f;
                const bool major = n > 1 && (i * (n - 1)) % 10 == 0;
                g.drawLine ({ centre.getPointOnCircumference (kr + 3.0f, a), centre.getPointOnCircumference (kr + (major ? 8.0f : 6.0f), a) }, major ? 1.4f : 1.0f);
            }

            if (n > 1)
            {
                g.setFont (juce::Font (juce::FontOptions (juce::jlimit (7.5f, 9.5f, radius * 0.2f), juce::Font::bold)));

                for (int i = 0; i < n; ++i)
                {
                    const float t = (float) i / (float) (n - 1);
                    const float a = startAngle + (endAngle - startAngle) * t;
                    const auto value = binding.range.convertFrom0to1 (t);
                    const auto s = scaleText ? scaleText (value) : (binding.text ? shortScale (binding.text (value)) : juce::String (value, 1));
                    const auto p = centre.getPointOnCircumference (kr + 15.0f, a);
                    g.drawText (s, juce::Rectangle<float> (30.0f, 10.0f).withCentre (p).constrainedWithin (getLocalBounds().toFloat()), juce::Justification::centred, false);
                }
            }

            HardwareStyle::drawKnob (g, centre, kr, angle, startAngle, endAngle, cap, isMouseOverOrDragging(), false, &look);

            // The name, printed.
            g.setColour (look.ink.withAlpha (0.92f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.1f));
            g.drawFittedText (label, labelArea.toNearestInt(), juce::Justification::centred, 1, 0.7f);

            // The value, while it's touched.
            if (isMouseOverOrDragging() && binding.text)
            {
                auto chip = getLocalBounds().toFloat().withTrimmedBottom (labelBelow ? labelH : 0.0f).removeFromBottom (14.0f).withSizeKeepingCentre (juce::jmin (getWidth() - 4.0f, 70.0f), 13.0f);
                g.setColour (juce::Colour (0xe0101113));
                g.fillRoundedRectangle (chip, 3.0f);
                g.setColour (juce::Colour (0xfff2c46b));
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::bold)));
                g.drawFittedText (binding.text (binding.get()), chip.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            dragStartValue = binding.range.convertTo0to1 (binding.get());
            dragStartY = e.position.y;
            dragStartX = e.position.x;

            if (binding.begin)
                binding.begin();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const double px = e.mods.isShiftDown() ? 900.0 : 220.0;   // (Shift: fine)
            const double delta = ((dragStartY - e.position.y) + (e.position.x - dragStartX) * 0.5) / px;
            setNormalised (dragStartValue + delta);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (binding.end)
                binding.end();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (binding.begin) binding.begin();
            binding.set (binding.defaultValue);
            if (binding.end) binding.end();
            refresh();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            nudge (w.deltaY * (e.mods.isShiftDown() ? 0.01 : 0.05));
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            const double step = key.getModifiers().isShiftDown() ? 0.01 : 0.05;
            const int code = key.getKeyCode();

            if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)  { nudge (step); return true; }
            if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey) { nudge (-step); return true; }
            if (code == juce::KeyPress::homeKey)                                    { nudge (-1.0); return true; }
            if (code == juce::KeyPress::endKey)                                     { nudge (1.0); return true; }
            return false;
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (false))
            {
                g.setColour (juce::Colours::white.withAlpha (0.55f));
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 4.0f, 1.0f);
            }
        }

        void focusGained (FocusChangeType) override   { repaint(); }
        void focusLost (FocusChangeType) override     { repaint(); }

        // Screen readers: a slider, its value as the plugin prints it.
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            struct Value : public juce::AccessibilityValueInterface
            {
                explicit Value (Knob& k) : knob (k) {}

                bool isReadOnly() const override                  { return false; }
                double getCurrentValue() const override           { return knob.binding.get(); }
                juce::String getCurrentValueAsString() const override
                {
                    return knob.binding.text ? knob.binding.text (knob.binding.get()) : juce::String (knob.binding.get(), 2);
                }
                void setValue (double v) override                 { knob.setNormalised (knob.binding.range.convertTo0to1 (juce::jlimit (knob.binding.range.start, knob.binding.range.end, v)), true); }
                void setValueAsString (const juce::String& s) override   { setValue (s.retainCharacters ("-+.0123456789").getDoubleValue()); }

                AccessibleValueRange getRange() const override
                {
                    const auto& r = knob.binding.range;
                    return { { r.start, r.end }, r.interval > 0.0 ? r.interval : (r.end - r.start) / 100.0 };
                }

                Knob& knob;
            };

            return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::slider, juce::AccessibilityActions(),
                                                                 juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
        }

        Binding binding;

    private:
        juce::String label;
        HardwareStyle::Look look;
        juce::Colour cap;
        int numbers;
        double lastValue = 0.0, dragStartValue = 0.0;
        float dragStartY = 0.0f, dragStartX = 0.0f;
        static constexpr float startAngle = juce::MathConstants<float>::pi * 1.22f, endAngle = juce::MathConstants<float>::pi * 2.78f;

        // (asOwnGesture: a change of its own -- one undo step -- rather than part of a drag)
        void setNormalised (double n, bool asOwnGesture = false)
        {
            auto v = binding.range.convertFrom0to1 (juce::jlimit (0.0, 1.0, n));
            v = binding.range.snapToLegalValue (v);

            if (asOwnGesture && binding.begin) binding.begin();
            binding.set (v);
            if (asOwnGesture && binding.end) binding.end();

            refresh();
            repaint();
        }

        void nudge (double normalisedDelta)
        {
            setNormalised (binding.range.convertTo0to1 (binding.get()) + normalisedDelta, true);
        }
    };

    //==============================================================================
    // A push button with a lamp: lit while on.
    class LitButton : public juce::Component
    {
    public:
        LitButton (juce::String text, juce::Colour lampColour, std::function<bool()> isOnFn, std::function<void()> toggleFn)
            : caption (std::move (text)), lamp (lampColour), isOn (std::move (isOnFn)), toggle (std::move (toggleFn))
        {
            setRepaintsOnMouseActivity (true);
            setTitle (caption);            // (what a screen reader calls it)
            setWantsKeyboardFocus (true);  // Space or Return presses it
        }

        void refresh()
        {
            if (isOn() != shown)
            {
                shown = isOn();
                repaint();

                if (auto* handler = getAccessibilityHandler())
                    handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
            }
        }

        void press()   { toggle(); refresh(); }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey)
            {
                press();
                return true;
            }

            return false;
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (false))
            {
                g.setColour (juce::Colours::white.withAlpha (0.55f));
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 4.0f, 1.0f);
            }
        }

        void focusGained (FocusChangeType) override   { repaint(); }
        void focusLost (FocusChangeType) override     { repaint(); }

        // Screen readers: a toggle button, on or off.
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            struct Handler : public juce::AccessibilityHandler
            {
                explicit Handler (LitButton& b)
                    : AccessibilityHandler (b, juce::AccessibilityRole::toggleButton,
                                            juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press, [&b] { b.press(); })),
                      button (b) {}

                juce::AccessibleState getCurrentState() const override
                {
                    auto state = AccessibilityHandler::getCurrentState().withCheckable();
                    return button.isOn() ? state.withChecked() : state;
                }

                LitButton& button;
            };

            return std::make_unique<Handler> (*this);
        }

        void paint (juce::Graphics& g) override
        {
            shown = isOn();
            auto r = getLocalBounds().toFloat().reduced (1.5f);
            auto cap = r.withTrimmedTop (r.getHeight() * 0.0f);

            // The cap: a dark square key, lit from inside when on.
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRoundedRectangle (cap.translated (0.0f, 1.2f), 3.0f);
            g.setGradientFill (juce::ColourGradient (shown ? lamp.brighter (0.25f) : juce::Colour (0xff3a3c40), cap.getX(), cap.getY(),
                                                     shown ? lamp.darker (0.45f) : juce::Colour (0xff1d1e21), cap.getX(), cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3.0f);

            if (shown)
            {
                g.setColour (lamp.withAlpha (0.35f));
                g.drawRoundedRectangle (cap.expanded (1.5f), 4.0f, 2.0f);
            }

            g.setColour (juce::Colours::white.withAlpha (isMouseOver() ? 0.22f : 0.12f));
            g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (shown ? juce::Colour (0xff141414) : juce::Colour (0xffd8d8d4));
            g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)).withExtraKerningFactor (0.08f));
            g.drawFittedText (caption, cap.toNearestInt().reduced (3, 0), juce::Justification::centred, 1, 0.6f);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (getLocalBounds().contains (e.getPosition()))
                press();
        }

    private:
        juce::String caption;
        juce::Colour lamp;
        std::function<bool()> isOn;
        std::function<void()> toggle;
        bool shown = false;
    };

    //==============================================================================
    // A lamp (LED): `level` 0..1 (off .. full), in its colour.
    inline void drawLamp (juce::Graphics& g, juce::Point<float> c, float r, juce::Colour colour, float level)
    {
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 2.5f, r * 2.0f + 2.5f).withCentre (c));
        const auto lit = colour.withMultipliedBrightness (0.35f + 0.65f * level);
        g.setGradientFill (juce::ColourGradient (lit.brighter (0.8f * level), c.x - r * 0.3f, c.y - r * 0.4f, lit.darker (0.6f), c.x + r, c.y + r, true));
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c));

        if (level > 0.05f)
        {
            g.setColour (colour.withAlpha (0.25f * level));
            g.fillEllipse (juce::Rectangle<float> (r * 5.0f, r * 5.0f).withCentre (c));
        }

        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.fillEllipse (juce::Rectangle<float> (r * 0.7f, r * 0.5f).withCentre (c.translated (-r * 0.3f, -r * 0.4f)));
    }

    //==============================================================================
    // An analogue VU meter: a cream face, a black needle with VU ballistics (300 ms), the scale for levels
    // (-20 .. +3 VU, 0 VU at the reference) or for gain reduction (0 at the right, needle falling left).
    class VuMeter : public juce::Component, private juce::Timer
    {
    public:
        enum class Mode { level, gainReduction };

        explicit VuMeter (std::function<float()> sourceDb) : source (std::move (sourceDb))   { startTimerHz (40); }

        Mode mode = Mode::level;
        float referenceDb = -18.0f;   // (level mode: the dBFS that reads 0 VU)
        juce::String caption { "VU" };

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();

            // The bezel and the face.
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.fillRoundedRectangle (r.translated (0.0f, 1.5f), 5.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2a2b2e), 0.0f, r.getY(), juce::Colour (0xff111214), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 5.0f);
            auto face = r.reduced (5.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff4e6bf), face.getCentreX(), face.getY() + face.getHeight() * 0.25f,
                                                     juce::Colour (0xffd7c08a), face.getCentreX(), face.getBottom() + face.getHeight() * 0.5f, true));
            g.fillRoundedRectangle (face, 3.0f);

            const auto pivot = juce::Point<float> (face.getCentreX(), face.getBottom() + face.getHeight() * 0.32f);
            const float radius = face.getHeight() * 1.02f;
            const float spread = 0.82f;   // (radians each side of straight up)
            auto angleAt = [&] (float t) { return -spread + t * 2.0f * spread; };
            const auto ink = juce::Colour (0xff1b1712);

            // The scale arc: black, then red past 0 VU (level mode).
            juce::Path arc, red;
            const float redStart = mode == Mode::level ? positionOf (0.0f) : 1.01f;
            arc.addCentredArc (pivot.x, pivot.y, radius * 0.78f, radius * 0.78f, 0.0f, angleAt (0.0f), angleAt (juce::jmin (1.0f, redStart)), true);
            g.setColour (ink);
            g.strokePath (arc, juce::PathStrokeType (1.4f));

            if (redStart < 1.0f)
            {
                red.addCentredArc (pivot.x, pivot.y, radius * 0.78f, radius * 0.78f, 0.0f, angleAt (redStart), angleAt (1.0f), true);
                g.setColour (juce::Colour (0xffc0262b));
                g.strokePath (red, juce::PathStrokeType (4.0f));
            }

            const auto marks = mode == Mode::level ? std::vector<std::pair<float, const char*>> { { -20, "20" }, { -10, "10" }, { -7, "7" }, { -5, "5" }, { -3, "3" }, { -2, "2" }, { -1, "1" }, { 0, "0" }, { 1, "1" }, { 2, "2" }, { 3, "3" } }
                                                   : std::vector<std::pair<float, const char*>> { { -20, "20" }, { -10, "10" }, { -7, "7" }, { -5, "5" }, { -3, "3" }, { -2, "2" }, { -1, "1" }, { 0, "0" } };
            g.setFont (juce::Font (juce::FontOptions (juce::jlimit (7.5f, 10.0f, face.getHeight() * 0.1f), juce::Font::bold)));

            for (auto& [value, text] : marks)
            {
                const float t = positionOf (value);
                const float a = angleAt (t);
                const bool redMark = mode == Mode::level && value > 0.0f;
                g.setColour (redMark ? juce::Colour (0xffc0262b) : ink);
                g.drawLine ({ pivot.getPointOnCircumference (radius * 0.78f, a), pivot.getPointOnCircumference (radius * 0.84f, a) }, 1.3f);
                g.drawText (text, juce::Rectangle<float> (18.0f, 10.0f).withCentre (pivot.getPointOnCircumference (radius * 0.91f, a)), juce::Justification::centred, false);
            }

            g.setColour (ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (juce::jlimit (8.0f, 11.0f, face.getHeight() * 0.09f), juce::Font::bold)).withExtraKerningFactor (0.14f));
            g.drawText (caption, face.withTrimmedTop (face.getHeight() * 0.7f).withTrimmedBottom (face.getHeight() * 0.06f), juce::Justification::centred, false);

            // The needle.
            const float a = angleAt (needle < 0.0f ? (mode == Mode::level ? 0.0f : 1.0f) : needle);
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (face.toNearestInt());
            g.setColour (juce::Colours::black.withAlpha (0.18f));
            g.drawLine ({ pivot.translated (2.0f, 2.0f), pivot.getPointOnCircumference (radius * 0.86f, a).translated (2.0f, 2.0f) }, 1.6f);
            g.setColour (juce::Colour (0xff111111));
            g.drawLine ({ pivot, pivot.getPointOnCircumference (radius * 0.86f, a) }, 1.4f);

            // The glass: a reflection over the top.
            g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.28f), 0.0f, face.getY(),
                                                     juce::Colours::white.withAlpha (0.0f), 0.0f, face.getCentreY(), false));
            g.fillRoundedRectangle (face.withHeight (face.getHeight() * 0.48f).reduced (2.0f, 1.0f), 3.0f);
        }

    private:
        std::function<float()> source;
        float needle = -1.0f;   // 0..1 across the scale (-1: not yet moved, at rest)

        // Where a value sits on the scale (0..1): VU's own spacing (dB to the needle's movement).
        float positionOf (float value) const
        {
            // Points of the classic VU scale: -20 at the left, 0 VU about 71 % across, +3 at the right.
            static const std::array<std::pair<float, float>, 9> level { { { -20.0f, 0.0f }, { -10.0f, 0.22f }, { -7.0f, 0.33f }, { -5.0f, 0.42f }, { -3.0f, 0.53f },
                                                                         { -2.0f, 0.59f }, { -1.0f, 0.65f }, { 0.0f, 0.71f }, { 3.0f, 1.0f } } };
            static const std::array<std::pair<float, float>, 8> gr { { { -20.0f, 0.0f }, { -10.0f, 0.3f }, { -7.0f, 0.42f }, { -5.0f, 0.53f }, { -3.0f, 0.68f },
                                                                      { -2.0f, 0.77f }, { -1.0f, 0.87f }, { 0.0f, 1.0f } } };
            auto lookup = [value] (const auto& table)
            {
                if (value <= table.front().first) return table.front().second;
                if (value >= table.back().first)  return table.back().second;

                for (size_t i = 1; i < table.size(); ++i)
                    if (value <= table[i].first)
                    {
                        const float t = (value - table[i - 1].first) / (table[i].first - table[i - 1].first);
                        return table[i - 1].second + t * (table[i].second - table[i - 1].second);
                    }

                return table.back().second;
            };

            return mode == Mode::level ? lookup (level) : lookup (gr);
        }

        void timerCallback() override
        {
            const float db = source ? source() : -100.0f;
            const float target = mode == Mode::level ? positionOf (db - referenceDb) : positionOf (juce::jmin (0.0f, db));
            // VU ballistics: about 300 ms to 99 % at 40 Hz updates; a hair of overshoot is left out.
            needle = needle < 0.0f ? (mode == Mode::level ? 0.0f : 1.0f) : needle;
            needle += (target - needle) * 0.28f;

            if (std::abs (target - needle) > 0.0005f)
                repaint();
        }
    };

    //==============================================================================
    // A lit display window: dark glass, contents drawn by `draw` in its light (amber by default).
    class Display : public juce::Component, private juce::Timer
    {
    public:
        explicit Display (std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)> drawFn, juce::Colour light = juce::Colour (0xffffb54a))
            : draw (std::move (drawFn)), glow (light)
        {
            startTimerHz (20);
        }

        std::function<juce::String()> signature;   // (repaints when it changes; else on every tick)

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (2.0f);
            HardwareStyle::drawDisplayWindow (g, r, juce::Colour (0xff0c0f0e));
            auto inner = r.reduced (6.0f, 5.0f);
            {
                juce::Graphics::ScopedSaveState s (g);
                g.reduceClipRegion (inner.toNearestInt());
                draw (g, inner, glow);

                // Faint scan lines, as on an old LCD / VFD.
                g.setColour (juce::Colours::black.withAlpha (0.18f));

                for (float y = inner.getY(); y < inner.getBottom(); y += 3.0f)
                    g.drawHorizontalLine ((int) y, inner.getX(), inner.getRight());
            }
        }

        juce::Colour glow;

    private:
        std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)> draw;
        juce::String lastSignature;

        void timerCallback() override
        {
            if (! signature)
            {
                repaint();
                return;
            }

            if (auto s = signature(); s != lastSignature)
            {
                lastSignature = s;
                repaint();
            }
        }
    };

    //==============================================================================
    // A rack unit: rack ears with mounting slots, the faceplate between them in the look's finish,
    // and the maker's badge: brand, model, what it is. Returns the area inside.
    constexpr int earWidth = 26;

    // A rack unit's ears (the same metal, a shade darker), each with two oval slots; returns what's between them.
    inline juce::Rectangle<int> drawRackEars (juce::Graphics& g, juce::Rectangle<int> area, const HardwareStyle::Look& look)
    {
        for (auto ear : { area.removeFromLeft (earWidth), area.removeFromRight (earWidth) })
        {
            auto e = ear.toFloat();
            g.setGradientFill (juce::ColourGradient (look.top.darker (0.35f), e.getX(), e.getY(), look.bottom.darker (0.45f), e.getX(), e.getBottom(), false));
            g.fillRect (e);
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.drawVerticalLine (ear.getX() == 0 ? ear.getRight() - 1 : ear.getX(), e.getY(), e.getBottom());

            for (float fy : { 0.18f, 0.82f })
            {
                const auto slot = juce::Rectangle<float> (9.0f, 15.0f).withCentre ({ e.getCentreX(), e.getY() + e.getHeight() * fy });
                g.setColour (juce::Colour (0xff08090a));
                g.fillRoundedRectangle (slot, 4.5f);
                g.setColour (juce::Colours::white.withAlpha (0.1f));
                g.drawRoundedRectangle (slot.translated (0.0f, 0.8f), 4.5f, 0.8f);
                HardwareStyle::drawScrew (g, slot.getCentre().translated (0.0f, 1.5f), 4.2f, 0.6f + fy);
            }
        }

        return area;
    }

    inline juce::Rectangle<int> drawRackUnit (juce::Graphics& g, juce::Rectangle<int> area, const HardwareStyle::Look& look,
                                              const juce::String& model, const juce::String& kind, juce::Colour accent)
    {
        area = drawRackEars (g, area, look);
        HardwareStyle::drawFaceplate (g, area, look);

        // The badge: the brand on a plate in the accent, the model in the panel's ink, what it is beside it.
        auto badge = area.reduced (16, 0).removeFromTop (34).withTrimmedTop (9);
        const auto brandArea = badge.removeFromLeft (92).toFloat().withHeight (18.0f);
        g.setGradientFill (juce::ColourGradient (accent.brighter (0.2f), 0.0f, brandArea.getY(), accent.darker (0.4f), 0.0f, brandArea.getBottom(), false));
        g.fillRoundedRectangle (brandArea, 2.5f);
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.drawRoundedRectangle (brandArea, 2.5f, 1.0f);
        g.setColour (juce::Colour (0xff111111));
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)).withExtraKerningFactor (0.22f));
        g.drawText ("TONEMATIC", brandArea, juce::Justification::centred, false);

        badge.removeFromLeft (12);
        const auto modelFont = juce::Font (juce::FontOptions (19.0f, juce::Font::bold)).withExtraKerningFactor (0.06f);
        g.setFont (modelFont);
        const int modelWidth = juce::GlyphArrangement::getStringWidthInt (modelFont, model);
        g.setColour (look.isLight() ? juce::Colours::white.withAlpha (0.4f) : juce::Colours::black.withAlpha (0.6f));
        g.drawText (model, badge.translated (0, 1).withHeight (20), juce::Justification::centredLeft, false);
        g.setColour (look.ink);
        g.drawText (model, badge.withHeight (20), juce::Justification::centredLeft, false);

        g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.18f));
        g.setColour (HardwareStyle::printedAccent (accent, look));
        g.drawText (kind.toUpperCase(), badge.withTrimmedLeft (modelWidth + 12).withHeight (20), juce::Justification::centredLeft, false);
        return area;
    }

    // An engraved section title over a group of controls, with a rule either side.
    inline void drawSectionTitle (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, const HardwareStyle::Look& look)
    {
        g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)).withExtraKerningFactor (0.2f));
        const float w = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), title) + 14.0f;
        const float y = r.getCentreY();
        g.setColour (look.ink.withAlpha (0.4f));
        g.drawLine (r.getX(), y, r.getCentreX() - w * 0.5f, y, 1.0f);
        g.drawLine (r.getCentreX() + w * 0.5f, y, r.getRight(), y, 1.0f);
        g.setColour (look.ink.withAlpha (0.85f));
        g.drawText (title, r, juce::Justification::centred, false);
    }
}
