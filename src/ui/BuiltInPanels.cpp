#include "ui/BuiltInPanels.h"
#include "ui/Rack.h"
#include "VocalPlugins.h"
#include "MasteringPlugin.h"
#include "RepairPlugin.h"
#include "PitchDetect.h"
#include "TunerPlugin.h"

namespace BuiltInPanels
{
namespace
{
    using Look = HardwareStyle::Look;

    // Common to the panels: the editor interface, a timer that keeps the controls on the plugin's values.
    class Panel : public te::Plugin::EditorComponent, protected juce::Timer
    {
    public:
        Panel()   { startTimerHz (20); }
        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void resized() final
        {
            layOut();

            // The IN switch: top right of a rack unit's faceplate, inside the ears.
            if (power != nullptr)
                power->setBounds (getWidth() - Rack::earWidth - 14 - 54, 9, 54, 22);
        }

    protected:
        juce::OwnedArray<Rack::Knob> knobs;
        juce::OwnedArray<Rack::LitButton> buttons;

        Rack::Knob& knob (Rack::Binding b, const juce::String& name, const Look& look, juce::Colour cap, int numbers = 5)
        {
            auto* k = knobs.add (new Rack::Knob (std::move (b), name, look, cap, numbers));
            addAndMakeVisible (k);
            return *k;
        }

        Rack::LitButton& button (const juce::String& text, juce::Colour lamp, std::function<bool()> on, std::function<void()> toggle)
        {
            auto* b = buttons.add (new Rack::LitButton (text, lamp, std::move (on), std::move (toggle)));
            addAndMakeVisible (b);
            return *b;
        }

        // A rack unit's IN switch (lit while the unit is in; out = bypassed), as on outboard gear.
        void addPowerSwitch (te::Plugin& p)
        {
            te::Plugin::Ptr ptr (&p);
            power = std::make_unique<Rack::LitButton> ("IN", juce::Colour (0xff3cff6a), [ptr] { return ptr->isEnabled(); }, [ptr]
            {
                ptr->edit.getUndoManager().beginNewTransaction (ptr->isEnabled() ? "Bypass" : "Enable");
                ptr->setEnabled (! ptr->isEnabled());
            });
            addAndMakeVisible (*power);
        }

        void timerCallback() override
        {
            for (auto* k : knobs)   k->refresh();
            for (auto* b : buttons) b->refresh();
            if (power != nullptr)   power->refresh();
            tick();
        }

        virtual void layOut() {}
        virtual void tick() {}

    private:
        std::unique_ptr<Rack::LitButton> power;

    protected:
    };

    //==============================================================================
    // Compressor/Limiter: a 2U rack unit, black anodised.
    class CompressorPanel : public Panel
    {
    public:
        explicit CompressorPanel (te::CompressorPlugin& c)
            : comp (c), look (HardwareStyle::makeLook (Look::Finish::anodised, Look::Knob::machined)), accent (0xffec5a52),
              meter ([this] { return modeIndex == 0 ? comp.meterGainReductionDb.load() : modeIndex == 1 ? comp.meterInputDb.load() : comp.meterOutputDb.load(); })
        {
            addAndMakeVisible (meter);
            setMeterMode (0);

            auto& threshold = knob (Rack::bind (comp.thresholdGain.getParameter()), "Threshold", look, juce::Colour (0xffd9d2bd));
            auto& ratio = knob (Rack::bind (comp.ratio.getParameter()), "Ratio", look, juce::Colour (0xffd9d2bd));
            knob (Rack::bind (comp.attackMs.getParameter()), "Attack", look, juce::Colour (0xffd9d2bd));
            knob (Rack::bind (comp.releaseMs.getParameter()), "Release", look, juce::Colour (0xffd9d2bd));
            knob (Rack::bind (comp.outputDb.getParameter()), "Output", look, juce::Colour (0xffd9d2bd));
            knob (Rack::bind (comp.sidechainDb.getParameter()), "S/C Gain", look, juce::Colour (0xffd9d2bd), 3);
            juce::ignoreUnused (threshold, ratio);

            const char* modes[] = { "GR", "IN", "OUT" };

            for (int i = 0; i < 3; ++i)
                button (modes[i], juce::Colour (0xfff2c46b), [this, i] { return modeIndex == i; }, [this, i] { setMeterMode (i); });

            auto* sc = &comp.useSidechainTrigger;
            auto* um = comp.getUndoManager();
            button ("SIDECHAIN", accent, [sc] { return sc->get(); }, [sc, um] { sc->setValue (! sc->get(), um); });

            addPowerSwitch (comp);
            setSize (860, 236);
        }

        void paint (juce::Graphics& g) override
        {
            inner = Rack::drawRackUnit (g, getLocalBounds(), look, "FC-2", "Compressor  /  Limiter", accent);

            // The GR lamp: amber from 1 dB of gain reduction, red past 6.
            const float gr = -comp.meterGainReductionDb.load();
            Rack::drawLamp (g, lampCentre, 5.5f, gr > 6.0f ? juce::Colour (0xffff3b30) : juce::Colour (0xffffb020), juce::jlimit (0.0f, 1.0f, gr / 3.0f));
            g.setColour (look.ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (9.0f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText ("GR", juce::Rectangle<float> (30.0f, 12.0f).withCentre (lampCentre.translated (0.0f, 13.0f)), juce::Justification::centred, false);
            g.drawText ("METER", juce::Rectangle<int> (meterButtons.getX(), meterButtons.getY() - 13, meterButtons.getWidth(), 12), juce::Justification::centred, false);
        }

        void layOut() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth, 0).reduced (16, 0).withTrimmedTop (40).withTrimmedBottom (14);

            // The meter at the left, its mode buttons under it.
            auto left = r.removeFromLeft (210);
            meter.setBounds (left.removeFromTop (132));
            meterButtons = left.withTrimmedTop (20).withHeight (22);

            for (int i = 0; i < 3; ++i)
                buttons[i]->setBounds (meterButtons.getX() + i * 70, meterButtons.getY(), 64, 22);

            r.removeFromLeft (14);

            // Threshold and ratio big; attack and release over the sidechain; output big; the GR lamp beside it.
            auto lampColumn = r.removeFromRight (34);
            lampCentre = { (float) lampColumn.getCentreX(), (float) lampColumn.getY() + 28.0f };
            auto place = [&] (int index, int width) { knobs[index]->setBounds (r.removeFromLeft (width).withHeight (width + 30)); };
            place (0, 120);
            place (1, 120);
            auto timing = r.removeFromLeft (170);
            knobs[2]->setBounds (timing.getX(), timing.getY(), 85, 96);
            knobs[3]->setBounds (timing.getX() + 85, timing.getY(), 85, 96);
            buttons[3]->setBounds (timing.getX() + 4, timing.getY() + 120, 80, 22);
            knobs[5]->setBounds (timing.getX() + 92, timing.getY() + 98, 72, 74);
            place (4, 120);
        }

    private:
        te::CompressorPlugin& comp;
        Look look;
        juce::Colour accent;
        Rack::VuMeter meter;
        int modeIndex = 0;
        juce::Rectangle<int> inner, meterButtons;
        juce::Point<float> lampCentre;

        void setMeterMode (int i)
        {
            modeIndex = i;
            meter.mode = i == 0 ? Rack::VuMeter::Mode::gainReduction : Rack::VuMeter::Mode::level;
            meter.caption = i == 0 ? "GAIN REDUCTION" : i == 1 ? "INPUT  VU" : "OUTPUT  VU";
            meter.repaint();

            for (auto* b : buttons)
                b->refresh();
        }

        void tick() override   { repaint (juce::Rectangle<float> (40.0f, 40.0f).withCentre (lampCentre).toNearestInt()); }
    };

    //==============================================================================
    // 4-Band Equaliser: a console EQ in blue-grey, the curve in the display; drag a band's point.
    class EqPanel : public Panel
    {
    public:
        explicit EqPanel (te::EqualiserPlugin& e)
            : eq (e), look (HardwareStyle::makeLook (Look::Finish::blueGrey, Look::Knob::console)), accent (0xff4fc3a1),
              display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawCurve (g, r, light); }, juce::Colour (0xff7df0c8))
        {
            display.signature = [this]
            {
                juce::String s;
                for (auto* p : eq.getAutomatableParameters()) s << p->getCurrentValue() << ",";
                return s + juce::String (dragging);
            };
            display.addMouseListener (this, false);
            addAndMakeVisible (display);

            struct Band { const char* title; te::AutomatableParameter::Ptr freq, gain, q; juce::Colour cap; };
            bands = { { "LOW SHELF", eq.loFreq, eq.loGain, eq.loQ, juce::Colour (0xff3a6fc4) },
                      { "LOW MID",   eq.midFreq1, eq.midGain1, eq.midQ1, juce::Colour (0xff2f9a50) },
                      { "HIGH MID",  eq.midFreq2, eq.midGain2, eq.midQ2, juce::Colour (0xff2f9a50) },
                      { "HIGH SHELF", eq.hiFreq, eq.hiGain, eq.hiQ, juce::Colour (0xffc8323a) } };

            for (auto& b : bands)
            {
                knob (Rack::bind (*b.gain), "Gain", look, b.cap);
                // (The engine's frequency range is linear: turned, a knob wants it logarithmic -- 630 Hz at 12 o'clock.)
                auto freq = Rack::bind (*b.freq);
                freq.range.setSkewForCentre (632.0);
                knob (std::move (freq), "Freq", look, juce::Colour (0xffd9d2bd), 3);
                knob (Rack::bind (*b.q), "Q", look, juce::Colour (0xff8f9499), 0);
            }

            auto* phase = &eq.phaseInvert;
            auto* um = eq.getUndoManager();
            button (juce::String::fromUTF8 ("\xc3\x98"), juce::Colour (0xfff2c46b), [phase] { return phase->get(); }, [phase, um] { phase->setValue (! phase->get(), um); });
            addPowerSwitch (eq);
            setSize (900, 396);
        }

        void paint (juce::Graphics& g) override
        {
            Rack::drawRackUnit (g, getLocalBounds(), look, "CE-4", "Four Band Equaliser", accent);

            for (size_t i = 0; i < bands.size(); ++i)
                Rack::drawSectionTitle (g, bandTitles[i].toFloat(), bands[i].title, look);

            g.setColour (look.ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (9.0f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText ("PHASE", buttons[0]->getBounds().translated (0, 24).withHeight (12), juce::Justification::centred, false);
        }

        void layOut() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth, 0).reduced (18, 0).withTrimmedTop (40).withTrimmedBottom (12);
            display.setBounds (r.removeFromTop (128));
            r.removeFromTop (8);
            auto phaseArea = r.removeFromRight (54);
            buttons[0]->setBounds (phaseArea.withSizeKeepingCentre (40, 24).withY (r.getY() + 70));
            const int w = r.getWidth() / 4;

            for (int i = 0; i < 4; ++i)
            {
                auto col = r.removeFromLeft (w).reduced (4, 0);
                bandTitles[(size_t) i] = col.removeFromTop (14);
                auto row = col.withTrimmedTop (4);
                const int gainWidth = row.getWidth() * 50 / 100;
                knobs[i * 3]->setBounds (row.removeFromLeft (gainWidth).withHeight (gainWidth + 30).translated (0, 8));
                auto right = row;
                knobs[i * 3 + 1]->setBounds (right.removeFromTop (108));
                knobs[i * 3 + 2]->setBounds (right.withHeight (64).withSizeKeepingCentre (60, 64).translated (0, -6));
            }
        }

        // Dragging a band's point on the display: frequency left-right, gain up-down.
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.eventComponent != &display)
                return;

            dragging = -1;
            float best = 14.0f;

            for (size_t i = 0; i < bands.size(); ++i)
                if (const float d = pointFor (i).getDistanceFrom (e.getEventRelativeTo (&display).position); d < best)
                {
                    best = d;
                    dragging = (int) i;
                }

            if (dragging >= 0)
            {
                bands[(size_t) dragging].freq->parameterChangeGestureBegin();
                bands[(size_t) dragging].gain->parameterChangeGestureBegin();
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragging < 0 || e.eventComponent != &display)
                return;

            const auto p = e.getEventRelativeTo (&display).position;
            const auto plot = plotArea();
            const float f = 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, (p.x - plot.getX()) / plot.getWidth()));
            const float db = juce::jlimit (-20.0f, 20.0f, (plot.getCentreY() - p.y) / (plot.getHeight() * 0.5f) * 20.0f);
            bands[(size_t) dragging].freq->setParameter (f, juce::sendNotification);
            bands[(size_t) dragging].gain->setParameter (db, juce::sendNotification);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (dragging >= 0 && e.eventComponent == &display)
            {
                bands[(size_t) dragging].freq->parameterChangeGestureEnd();
                bands[(size_t) dragging].gain->parameterChangeGestureEnd();
            }

            dragging = -1;
        }

    private:
        struct Band { const char* title; te::AutomatableParameter::Ptr freq, gain, q; juce::Colour cap; };
        te::EqualiserPlugin& eq;
        Look look;
        juce::Colour accent;
        Rack::Display display;
        std::vector<Band> bands;
        std::array<juce::Rectangle<int>, 4> bandTitles;
        int dragging = -1;

        juce::Rectangle<float> plotArea() const   { return display.getLocalBounds().toFloat().reduced (10.0f, 9.0f).withTrimmedBottom (10.0f); }

        juce::Point<float> pointFor (size_t i) const
        {
            const auto plot = plotArea();
            const float f = bands[i].freq->getCurrentValue(), db = bands[i].gain->getCurrentValue();
            return { plot.getX() + plot.getWidth() * std::log (f / 20.0f) / std::log (1000.0f), plot.getCentreY() - db / 20.0f * plot.getHeight() * 0.5f };
        }

        void drawCurve (juce::Graphics& g, juce::Rectangle<float>, juce::Colour light)
        {
            const auto plot = plotArea().translated (-8.0f, -7.0f);   // (the display draws inside its own inset)
            g.setColour (light.withAlpha (0.12f));

            for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            {
                const float x = plot.getX() + plot.getWidth() * std::log (f / 20.0f) / std::log (1000.0f);
                g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
            }

            for (float db : { -12.0f, -6.0f, 6.0f, 12.0f })
                g.drawHorizontalLine ((int) (plot.getCentreY() - db / 20.0f * plot.getHeight() * 0.5f), plot.getX(), plot.getRight());

            g.setColour (light.withAlpha (0.3f));
            g.drawHorizontalLine ((int) plot.getCentreY(), plot.getX(), plot.getRight());
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.0f, juce::Font::plain)));
            g.setColour (light.withAlpha (0.5f));

            for (auto [f, t] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
                g.drawText (t, juce::Rectangle<float> (30.0f, 10.0f).withCentre ({ plot.getX() + plot.getWidth() * std::log (f / 20.0f) / std::log (1000.0f), plot.getBottom() + 7.0f }),
                            juce::Justification::centred, false);

            // The curve: the plugin's own response, a glow under a bright line.
            juce::Path curve;

            for (int i = 0; i <= (int) plot.getWidth(); i += 2)
            {
                const float f = 20.0f * std::pow (1000.0f, (float) i / plot.getWidth());
                const float db = juce::jlimit (-24.0f, 24.0f, eq.getDBGainAtFrequency (f));
                const juce::Point<float> p { plot.getX() + (float) i, plot.getCentreY() - db / 20.0f * plot.getHeight() * 0.5f };
                i == 0 ? curve.startNewSubPath (p) : curve.lineTo (p);
            }

            juce::Path fill (curve);
            fill.lineTo (plot.getRight(), plot.getCentreY());
            fill.lineTo (plot.getX(), plot.getCentreY());
            fill.closeSubPath();
            g.setColour (light.withAlpha (0.12f));
            g.fillPath (fill);
            g.setColour (light.withAlpha (0.25f));
            g.strokePath (curve, juce::PathStrokeType (5.0f));
            g.setColour (light);
            g.strokePath (curve, juce::PathStrokeType (1.6f));

            // The bands' points, numbered.
            for (size_t i = 0; i < bands.size(); ++i)
            {
                const auto p = pointFor (i).translated (-8.0f, -7.0f);
                g.setColour ((int) i == dragging ? juce::Colours::white : bands[i].cap.brighter (0.5f));
                g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (p));
                g.setColour (juce::Colours::black);
                g.setFont (juce::Font (juce::FontOptions (8.5f, juce::Font::bold)));
                g.drawText (juce::String ((int) i + 1), juce::Rectangle<float> (11.0f, 11.0f).withCentre (p), juce::Justification::centred, false);
            }
        }
    };

    //==============================================================================
    // Reverb: a digital reverb unit, charcoal with wooden cheeks, the room drawn in the display.
    class ReverbPanel : public Panel
    {
    public:
        explicit ReverbPanel (te::ReverbPlugin& r)
            : reverb (r), look (HardwareStyle::makeLook (Look::Finish::charcoal, Look::Knob::chickenHead, true)), accent (0xffa286f5),
              display ([this] (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour light) { drawRoom (g, area, light); }, juce::Colour (0xffb9a4ff))
        {
            display.signature = [this]
            {
                return juce::String (reverb.roomSizeParam->getCurrentValue()) + juce::String (reverb.dampParam->getCurrentValue())
                       + juce::String (reverb.widthParam->getCurrentValue()) + juce::String (reverb.wetParam->getCurrentValue())
                       + juce::String (reverb.dryParam->getCurrentValue()) + juce::String (reverb.modeParam->getCurrentValue());
            };
            addAndMakeVisible (display);

            const auto cap = juce::Colour (0xffd9d2bd);
            knob (Rack::bind (*reverb.roomSizeParam), "Size", look, cap);
            knob (Rack::bind (*reverb.dampParam), "Damping", look, cap);
            knob (Rack::bind (*reverb.widthParam), "Width", look, cap);
            knob (Rack::bind (*reverb.dryParam), "Dry", look, cap);
            knob (Rack::bind (*reverb.wetParam), "Wet", look, cap);

            auto mode = reverb.modeParam;
            button ("FREEZE", juce::Colour (0xff7fd3ff), [mode] { return mode->getCurrentValue() > 0.5f; },
                    [mode] { mode->parameterChangeGestureBegin(); mode->setParameter (mode->getCurrentValue() > 0.5f ? 0.0f : 1.0f, juce::sendNotification); mode->parameterChangeGestureEnd(); });
            addPowerSwitch (reverb);
            setSize (840, 226);
        }

        void paint (juce::Graphics& g) override
        {
            Rack::drawRackUnit (g, getLocalBounds(), look, "RV-480", "Digital Reverb", accent);
        }

        void layOut() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth + (int) HardwareStyle::woodCheekWidth, 0).reduced (16, 0).withTrimmedTop (40).withTrimmedBottom (14);
            auto left = r.removeFromLeft (270);
            display.setBounds (left.removeFromTop (136));
            buttons[0]->setBounds (left.withTrimmedTop (8).withHeight (24).withWidth (90));
            r.removeFromLeft (10);

            // Size and Wet the big ones; damping, width and dry between.
            const int big = 116, small = (r.getWidth() - big * 2) / 3;
            knobs[0]->setBounds (r.removeFromLeft (big).withHeight (big + 30));

            for (int i : { 1, 2, 3 })
                knobs[i]->setBounds (r.removeFromLeft (small).withHeight (small + 30).translated (0, 22));

            knobs[4]->setBounds (r.removeFromLeft (big).withHeight (big + 30));
        }

    private:
        te::ReverbPlugin& reverb;
        Look look;
        juce::Colour accent;
        Rack::Display display;

        // Freeverb's decay (its comb feedback from the room size; ~31 ms combs): RT60 in seconds.
        double decaySeconds() const
        {
            const double fb = 0.7 + 0.28 * reverb.roomSizeParam->getCurrentValue();
            return -3.0 * 0.031 / std::log10 (fb);
        }

        void drawRoom (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            const bool frozen = reverb.modeParam->getCurrentValue() > 0.5f;
            const double rt = decaySeconds();
            const float size = reverb.roomSizeParam->getCurrentValue();
            const char* kind = size < 0.25f ? "SMALL ROOM" : size < 0.5f ? "ROOM" : size < 0.72f ? "HALL" : size < 0.9f ? "LARGE HALL" : "CATHEDRAL";

            g.setColour (light);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 15.0f, juce::Font::bold)));
            g.drawText (frozen ? juce::String ("FROZEN") : juce::String (kind), r.withHeight (18.0f), juce::Justification::topLeft, false);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::bold)));
            g.drawText (frozen ? juce::String::fromUTF8 ("\xe2\x88\x9e") : juce::String (rt, rt < 10.0 ? 1 : 0) + " s", r.withHeight (18.0f), juce::Justification::topRight, false);

            // The decay: the tail falling off over 2 x RT60 shown, its top end (damping) dying faster.
            auto plot = r.withTrimmedTop (24.0f).withTrimmedBottom (14.0f);
            const double shown = frozen ? 4.0 : juce::jlimit (0.5, 20.0, rt * 1.4);
            const float damp = reverb.dampParam->getCurrentValue();
            juce::Path low, high;

            for (int i = 0; i <= (int) plot.getWidth(); ++i)
            {
                const double t = shown * i / plot.getWidth();
                const double env = frozen ? 1.0 : std::pow (10.0, -3.0 * t / rt);
                const double envHigh = frozen ? 0.6 : std::pow (10.0, -3.0 * t / (rt * (1.0 - 0.75 * damp)));
                const float x = plot.getX() + (float) i;
                const float yLow = plot.getBottom() - plot.getHeight() * (float) std::pow (env, 0.5);
                const float yHigh = plot.getBottom() - plot.getHeight() * 0.75f * (float) std::pow (envHigh, 0.5);
                i == 0 ? low.startNewSubPath (x, yLow) : low.lineTo (x, yLow);
                i == 0 ? high.startNewSubPath (x, yHigh) : high.lineTo (x, yHigh);
            }

            juce::Path area (low);
            area.lineTo (plot.getRight(), plot.getBottom());
            area.lineTo (plot.getX(), plot.getBottom());
            area.closeSubPath();
            g.setColour (light.withAlpha (0.16f));
            g.fillPath (area);
            g.setColour (light);
            g.strokePath (low, juce::PathStrokeType (1.6f));
            g.setColour (light.withAlpha (0.55f));
            g.strokePath (high, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved), juce::AffineTransform());

            // Width and the wet / dry balance along the bottom.
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.5f, juce::Font::plain)));
            g.setColour (light.withAlpha (0.75f));
            g.drawText ("WIDTH " + juce::String (juce::roundToInt (reverb.widthParam->getCurrentValue() * 100.0f)) + "%   HF DAMP " + juce::String (juce::roundToInt (damp * 100.0f)) + "%",
                        r.removeFromBottom (12.0f), juce::Justification::bottomLeft, false);
        }
    };

    //==============================================================================
    // Delay: a tape echo in hammertone green, reels in a window, the repeats in the display.
    class DelayPanel : public Panel
    {
    public:
        explicit DelayPanel (te::DelayPlugin& d)
            : delay (d), look (HardwareStyle::makeLook (Look::Finish::hammertone, Look::Knob::chickenHead)), accent (0xff58a6f5),
              display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawEchoes (g, r, light); }, juce::Colour (0xff8fe3ff))
        {
            display.signature = [this]
            {
                return juce::String (delay.lengthMs.get()) + "," + juce::String (delay.feedbackDb->getCurrentValue()) + "," + juce::String (delay.mixProportion->getCurrentValue())
                       + "," + juce::String (bpm());
            };
            addAndMakeVisible (display);

            const auto cap = juce::Colour (0xffd9d2bd);
            auto& time = knob (Rack::bindValue (delay.lengthMs, delay.getUndoManager(), juce::NormalisableRange<double> (1.0, 2000.0, 1.0, 0.45), 150.0,
                                                [] (double ms) { return juce::String (juce::roundToInt (ms)) + " ms"; }, "Delay Time"),
                               "Time", look, cap);
            time.scaleText = [] (double ms) { return ms >= 1000.0 ? juce::String (ms / 1000.0, 1) + "s" : juce::String (juce::roundToInt (ms)); };
            knob (Rack::bind (*delay.feedbackDb), "Feedback", look, cap);
            knob (Rack::bind (*delay.mixProportion), "Mix", look, cap);

            // Tempo-synced times: a press sets Time from the session's tempo.
            for (auto [name, beats] : { std::pair<const char*, double> { "1/4", 1.0 }, { "1/8.", 0.75 }, { "1/8", 0.5 }, { "1/4T", 2.0 / 3.0 }, { "1/16", 0.25 } })
            {
                const double b = beats;
                button (name, juce::Colour (0xfff2c46b),
                        [this, b] { return std::abs (delay.lengthMs.get() - msFor (b)) <= 1; },
                        [this, b, name = juce::String (name)]
                        {
                            if (auto* um = delay.getUndoManager())
                                um->beginNewTransaction ("Delay Time " + name);

                            delay.lengthMs.setValue (msFor (b), delay.getUndoManager());
                        });
            }

            addPowerSwitch (delay);
            setSize (840, 228);
        }

        void paint (juce::Graphics& g) override
        {
            Rack::drawRackUnit (g, getLocalBounds(), look, "TE-201", "Tape Echo", accent);
            drawReels (g, reelWindow.toFloat());
            g.setColour (look.ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (9.0f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText ("SYNC TO TEMPO", syncRow.withY (syncRow.getY() - 13).withHeight (12), juce::Justification::centredLeft, false);
        }

        void layOut() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth, 0).reduced (16, 0).withTrimmedTop (40).withTrimmedBottom (14);
            reelWindow = r.removeFromLeft (170).withHeight (128);
            r.removeFromLeft (12);
            auto mid = r.removeFromLeft (250);
            display.setBounds (mid.removeFromTop (128));
            syncRow = mid.withTrimmedTop (18).withHeight (22);

            for (int i = 0; i < 5; ++i)
                buttons[i]->setBounds (syncRow.getX() + i * 50, syncRow.getY(), 46, 22);

            r.removeFromLeft (14);
            knobs[0]->setBounds (r.removeFromLeft (136).withHeight (166));
            const int w = r.getWidth() / 2;
            knobs[1]->setBounds (r.removeFromLeft (w).withHeight (w + 30).withY (r.getY() + 20));
            knobs[2]->setBounds (r.withHeight (w + 30).withY (r.getY() + 20));
        }

    private:
        te::DelayPlugin& delay;
        Look look;
        juce::Colour accent;
        Rack::Display display;
        juce::Rectangle<int> reelWindow, syncRow;
        float reelAngle = 0.0f;

        double bpm() const   { return delay.edit.tempoSequence.getTempoAt (delay.edit.getTransport().getPosition()).getBpm(); }
        int msFor (double beats) const   { return juce::jlimit (1, 2000, juce::roundToInt (60000.0 / juce::jmax (20.0, bpm()) * beats)); }

        void tick() override
        {
            if (delay.edit.getTransport().isPlaying())
            {
                reelAngle += 0.12f;
                repaint (reelWindow);
            }
        }

        void drawReels (juce::Graphics& g, juce::Rectangle<float> r)
        {
            HardwareStyle::drawDisplayWindow (g, r, juce::Colour (0xff15171a));
            auto inside = r.reduced (8.0f);

            // Two reels (the take-up fuller), the tape between them past the heads.
            const float rad = inside.getHeight() * 0.36f;
            const juce::Point<float> a { inside.getX() + rad + 2.0f, inside.getY() + rad + 4.0f }, b { inside.getRight() - rad - 2.0f, inside.getY() + rad + 4.0f };
            const float fill[] = { 0.55f, 0.85f };
            int index = 0;

            for (auto c : { a, b })
            {
                const float tapeR = rad * fill[index++];
                g.setColour (juce::Colour (0xff3b2a1e));
                g.fillEllipse (juce::Rectangle<float> (tapeR * 2.0f, tapeR * 2.0f).withCentre (c));
                g.setColour (juce::Colour (0xffc9ccd1).withAlpha (0.85f));
                g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c), 1.6f);

                for (int s = 0; s < 3; ++s)
                {
                    const float ang = reelAngle * (index == 1 ? 1.0f : 0.7f) + (float) s * juce::MathConstants<float>::twoPi / 3.0f;
                    juce::Path spoke;
                    spoke.addPieSegment (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c), ang, ang + 0.55f, 0.32f);
                    g.setColour (juce::Colour (0xffb9bcc1));
                    g.fillPath (spoke);
                }

                g.setColour (juce::Colour (0xff2a2c30));
                g.fillEllipse (juce::Rectangle<float> (rad * 0.42f, rad * 0.42f).withCentre (c));
            }

            g.setColour (juce::Colour (0xff3b2a1e));
            const float headY = inside.getBottom() - 6.0f;
            g.drawLine (a.x - rad * 0.55f, a.y + rad * 0.2f, a.x - rad * 0.2f, headY, 1.6f);
            g.drawLine (a.x - rad * 0.2f, headY, b.x + rad * 0.2f, headY, 1.6f);
            g.drawLine (b.x + rad * 0.2f, headY, b.x + rad * 0.8f, b.y + rad * 0.1f, 1.6f);

            for (int h = 0; h < 3; ++h)
            {
                const auto head = juce::Rectangle<float> (12.0f, 8.0f).withCentre ({ inside.getCentreX() + (h - 1) * 18.0f, headY + 2.0f });
                g.setColour (juce::Colour (0xffa0a4aa));
                g.fillRoundedRectangle (head, 2.0f);
            }
        }

        void drawEchoes (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            const int ms = delay.lengthMs.get();
            const float fbDb = delay.feedbackDb->getCurrentValue();
            const float fb = fbDb > te::DelayPlugin::getMinDelayFeedbackDb() ? juce::Decibels::decibelsToGain (fbDb) : 0.0f;
            const float mix = delay.mixProportion->getCurrentValue();

            g.setColour (light);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 15.0f, juce::Font::bold)));
            g.drawText (juce::String (ms) + " ms", r.withHeight (18.0f), juce::Justification::topLeft, false);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::bold)));
            g.drawText (juce::String (bpm(), 1) + " BPM", r.withHeight (18.0f), juce::Justification::topRight, false);

            // The dry hit, then each repeat a bar, falling by the feedback, over 2 s.
            auto plot = r.withTrimmedTop (24.0f).withTrimmedBottom (4.0f);
            const double span = juce::jmax (500.0, juce::jmin (2000.0, ms * 8.0));
            g.setColour (light.withAlpha (0.4f));
            g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getY(), 3.0f, plot.getHeight()).withTop (plot.getBottom() - plot.getHeight() * (1.0f - mix)));
            float level = mix;

            for (double t = ms; t <= span && level > 0.01f; t += ms)
            {
                const float x = plot.getX() + plot.getWidth() * (float) (t / span);
                g.setColour (light.withAlpha (0.9f));
                g.fillRect (juce::Rectangle<float> (x, plot.getBottom() - plot.getHeight() * level, 3.0f, plot.getHeight() * level));
                level *= fb;

                if (fb <= 0.0f)
                    break;
            }
        }
    };

    //==============================================================================
    // Stompboxes: a die-cast pedal in the look's finish -- the LED, the knobs, a small display,
    // the name, and a chrome footswitch that bypasses it -- with jacks on the sides.
    class Footswitch : public juce::Component
    {
    public:
        explicit Footswitch (te::Plugin& p) : plugin (p)   { setRepaintsOnMouseActivity (true); }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            const auto c = r.getCentre();
            const float rad = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f - 3.0f;
            const bool down = isMouseButtonDown();

            // The hex nut, then the chrome dome.
            juce::Path nut;
            nut.addPolygon (c, 6, rad, 0.0f);
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillPath (nut, juce::AffineTransform::translation (0.0f, 2.0f));
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd9dce0), c.x, c.y - rad, juce::Colour (0xff6a6e74), c.x, c.y + rad, false));
            g.fillPath (nut);
            const float dome = rad * (down ? 0.6f : 0.64f);
            g.setGradientFill (juce::ColourGradient (juce::Colours::white, c.x - dome * 0.4f, c.y - dome * 0.5f, juce::Colour (0xff55595f), c.x + dome, c.y + dome, true));
            g.fillEllipse (juce::Rectangle<float> (dome * 2.0f, dome * 2.0f).withCentre (c));
            g.setColour (juce::Colours::black.withAlpha (0.45f));
            g.drawEllipse (juce::Rectangle<float> (dome * 2.0f, dome * 2.0f).withCentre (c), 1.0f);
        }

        void mouseDown (const juce::MouseEvent&) override   { repaint(); }

        void mouseUp (const juce::MouseEvent& e) override
        {
            repaint();

            if (getLocalBounds().contains (e.getPosition()))
                plugin.setEnabled (! plugin.isEnabled());
        }

    private:
        te::Plugin& plugin;
    };

    inline void drawPedal (juce::Graphics& g, juce::Rectangle<int> area, const Look& look, const juce::String& model, const juce::String& kind,
                           juce::Colour accent, juce::Rectangle<int> nameArea)
    {
        g.fillAll (juce::Colour (0xff1a1b1d));
        auto box = area.toFloat().reduced (14.0f, 6.0f);

        // The jacks on the sides (in, out), then the enclosure.
        for (auto x : { box.getX() - 9.0f, box.getRight() - 3.0f })
        {
            const auto jack = juce::Rectangle<float> (12.0f, 22.0f).withCentre ({ x + 6.0f, box.getY() + 70.0f });
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffc9ccd1), jack.getX(), 0.0f, juce::Colour (0xff6b6f75), jack.getRight(), 0.0f, false));
            g.fillRoundedRectangle (jack, 2.0f);
        }

        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillRoundedRectangle (box.translated (0.0f, 3.0f), 14.0f);
        g.setGradientFill (juce::ColourGradient (look.top.brighter (0.12f), box.getX(), box.getY(), look.bottom.darker (0.2f), box.getX(), box.getBottom(), false));
        g.fillRoundedRectangle (box, 14.0f);
        g.setTiledImageFill (HardwareStyle::panelGrain(), 0, 0, 0.5f);
        g.fillRoundedRectangle (box, 14.0f);
        g.setColour (juce::Colours::white.withAlpha (0.25f));
        g.drawRoundedRectangle (box.reduced (1.0f), 13.0f, 1.2f);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawRoundedRectangle (box, 14.0f, 1.0f);

        for (auto p : { box.getTopLeft().translated (12.0f, 12.0f), box.getTopRight().translated (-12.0f, 12.0f),
                        box.getBottomLeft().translated (12.0f, -12.0f), box.getBottomRight().translated (-12.0f, -12.0f) })
            HardwareStyle::drawScrew (g, p, 4.0f, 0.7f);

        // The name, printed big; the maker and what it is over it.
        g.setColour (look.ink);
        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)).withExtraKerningFactor (0.3f));
        g.drawText ("TONEMATIC", nameArea.removeFromTop (14), juce::Justification::centred, false);
        g.setFont (juce::Font (juce::FontOptions (26.0f, juce::Font::bold)).withExtraKerningFactor (0.06f));
        g.drawText (kind.toUpperCase(), nameArea.removeFromTop (30), juce::Justification::centred, false);
        g.setColour (look.ink.withAlpha (0.75f));
        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)).withExtraKerningFactor (0.2f));
        g.drawText (model, nameArea.removeFromTop (14), juce::Justification::centred, false);
    }

    class StompPanel : public Panel
    {
    public:
        StompPanel (te::Plugin& p, Look l, juce::String modelName, juce::String kindName, juce::Colour accentColour)
            : plugin (p), look (l), model (std::move (modelName)), kind (std::move (kindName)), accent (accentColour), footswitch (p)
        {
            addAndMakeVisible (footswitch);
        }

        void paint (juce::Graphics& g) override
        {
            drawPedal (g, getLocalBounds(), look, model, kind, accent, nameArea);
            Rack::drawLamp (g, ledCentre, 5.0f, juce::Colour (0xffff2d2d), plugin.isEnabled() ? 1.0f : 0.0f);
        }

    protected:
        te::Plugin& plugin;
        Look look;
        juce::String model, kind;
        juce::Colour accent;
        Footswitch footswitch;
        juce::Rectangle<int> nameArea;
        juce::Point<float> ledCentre;
        bool shownEnabled = true;

        // Standard places: the LED top centre, the knobs (laid out by the pedal), the display, the name, the footswitch.
        juce::Rectangle<int> layOutPedal (int displayHeight, juce::Rectangle<int>* display)
        {
            auto r = getLocalBounds().reduced (30, 22);
            ledCentre = { (float) r.getCentreX(), (float) r.getY() + 6.0f };
            r.removeFromTop (18);
            footswitch.setBounds (r.removeFromBottom (78).withSizeKeepingCentre (72, 72));
            nameArea = r.removeFromBottom (60);

            if (display != nullptr)
            {
                *display = r.removeFromBottom (displayHeight).reduced (8, 0);
                r.removeFromBottom (8);
            }

            return r;
        }

        void tick() override
        {
            if (plugin.isEnabled() != shownEnabled)
            {
                shownEnabled = plugin.isEnabled();
                repaint();
            }
        }
    };

    // A modulation display: the LFO's wave scrolling by at its rate, as deep as the depth.
    void drawLfo (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light, double rateHz, float depth01, double phaseSeconds, bool triangle)
    {
        juce::Path wave;
        const float mid = r.getCentreY(), amp = r.getHeight() * 0.42f * juce::jlimit (0.08f, 1.0f, depth01);

        for (int i = 0; i <= (int) r.getWidth(); ++i)
        {
            const double t = phaseSeconds + (double) i / r.getWidth() * 2.0;   // (2 s across)
            const double ph = std::fmod (t * rateHz, 1.0);
            const double v = triangle ? 1.0 - 4.0 * std::abs (ph - 0.5) : std::sin (ph * juce::MathConstants<double>::twoPi);
            const juce::Point<float> p { r.getX() + (float) i, mid - (float) v * amp };
            i == 0 ? wave.startNewSubPath (p) : wave.lineTo (p);
        }

        g.setColour (light.withAlpha (0.25f));
        g.strokePath (wave, juce::PathStrokeType (4.0f));
        g.setColour (light);
        g.strokePath (wave, juce::PathStrokeType (1.4f));
    }

    class ChorusPanel : public StompPanel
    {
    public:
        explicit ChorusPanel (te::ChorusPlugin& c)
            : StompPanel (c, HardwareStyle::makeLook (Look::Finish::powderBlue, Look::Knob::machined), "CE-2X  STEREO CHORUS", "Chorus", juce::Colour (0xff5fb0ff)),
              chorus (c), display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
              {
                  drawLfo (g, r, light, chorus.speedParam->getCurrentValue(), chorus.depthParam->getCurrentValue() / 20.0f,
                           juce::Time::getMillisecondCounterHiRes() * 0.001, false);
              }, juce::Colour (0xff8fe3ff))
        {
            addAndMakeVisible (display);
            const auto cap = juce::Colour (0xffd9d2bd);
            knob (Rack::bind (*chorus.depthParam), "Depth", look, cap, 3);
            knob (Rack::bind (*chorus.speedParam), "Rate", look, cap, 3);
            knob (Rack::bind (*chorus.widthParam), "Width", look, cap, 3);
            knob (Rack::bind (*chorus.mixParam), "Mix", look, cap, 3);
            setSize (320, 470);
        }

        void layOut() override
        {
            juce::Rectangle<int> d;
            auto r = layOutPedal (46, &d);
            display.setBounds (d);
            const int w = r.getWidth() / 2, h = r.getHeight() / 2;

            for (int i = 0; i < 4; ++i)
                knobs[i]->setBounds (r.getX() + (i % 2) * w, r.getY() + (i / 2) * h, w, h);
        }

    private:
        te::ChorusPlugin& chorus;
        Rack::Display display;
    };

    class PhaserPanel : public StompPanel
    {
    public:
        explicit PhaserPanel (te::PhaserPlugin& p)
            : StompPanel (p, HardwareStyle::makeLook (Look::Finish::pedalOrange, Look::Knob::ribbed), "PH-90  PHASE SHIFTER", "Phaser", juce::Colour (0xffffd27a)),
              phaser (p), display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
              {
                  // The notches sweeping: a comb of dips moving with the LFO.
                  const double t = juce::Time::getMillisecondCounterHiRes() * 0.001;
                  const double sweep = 0.5 + 0.5 * std::sin (t * phaser.rateParam->getCurrentValue() * juce::MathConstants<double>::twoPi);
                  const float depth = phaser.depthParam->getCurrentValue() / 12.0f, fb = phaser.feedbackParam->getCurrentValue();
                  juce::Path curve;

                  for (int i = 0; i <= (int) r.getWidth(); ++i)
                  {
                      const double x = (double) i / r.getWidth();
                      const double notch = std::cos ((x * 3.0 + sweep * depth * 2.0) * juce::MathConstants<double>::twoPi);
                      const float y = r.getY() + r.getHeight() * (0.25f + 0.6f * (float) std::pow (std::abs (notch), 1.0 + 6.0 * fb) * (notch < 0 ? 1.0f : 0.15f));
                      i == 0 ? curve.startNewSubPath (r.getX() + (float) i, y) : curve.lineTo (r.getX() + (float) i, y);
                  }

                  g.setColour (light.withAlpha (0.25f));
                  g.strokePath (curve, juce::PathStrokeType (4.0f));
                  g.setColour (light);
                  g.strokePath (curve, juce::PathStrokeType (1.4f));
              }, juce::Colour (0xffffc46b))
        {
            addAndMakeVisible (display);
            const auto cap = juce::Colour (0xff1d1e21);
            knob (Rack::bind (*phaser.rateParam), "Rate", look, cap, 3);
            knob (Rack::bind (*phaser.depthParam), "Depth", look, cap, 3);
            knob (Rack::bind (*phaser.feedbackParam), "Feedback", look, cap, 3);
            setSize (320, 450);
        }

        void layOut() override
        {
            juce::Rectangle<int> d;
            auto r = layOutPedal (46, &d);
            display.setBounds (d);
            // Rate big in the middle, depth and feedback either side, lower.
            const int big = juce::jmin (r.getWidth() / 2, r.getHeight());
            knobs[0]->setBounds (r.withSizeKeepingCentre (big, big).withY (r.getY()));
            const int small = r.getWidth() / 3;
            knobs[1]->setBounds (r.getX() - 6, r.getBottom() - small - 4, small, small + 8);
            knobs[2]->setBounds (r.getRight() - small + 6, r.getBottom() - small - 4, small, small + 8);
        }

    private:
        te::PhaserPlugin& phaser;
        Rack::Display display;
    };

    class FilterPanel : public StompPanel
    {
    public:
        explicit FilterPanel (te::LowPassPlugin& f)
            : StompPanel (f, HardwareStyle::makeLook (Look::Finish::olive, Look::Knob::chickenHead), "FL-12  FILTER", "Filter", juce::Colour (0xff3cc8c8)),
              filter (f), display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawResponse (g, r, light); }, juce::Colour (0xff7df0c8))
        {
            display.signature = [this] { return juce::String (filter.frequency->getCurrentValue()) + filter.mode.get(); };
            addAndMakeVisible (display);
            auto freq = Rack::bind (*filter.frequency);
            freq.range.setSkewForCentre (470.0);   // (10 Hz .. 22 kHz, logarithmic under the hand)
            knob (std::move (freq), "Cutoff", look, juce::Colour (0xffd9d2bd), 5);

            auto* mode = &filter.mode;
            auto* um = filter.getUndoManager();
            button ("LOW PASS", juce::Colour (0xfff2c46b), [mode] { return mode->get() != "highpass"; }, [mode, um] { mode->setValue ("lowpass", um); });
            button ("HIGH PASS", juce::Colour (0xfff2c46b), [mode] { return mode->get() == "highpass"; }, [mode, um] { mode->setValue ("highpass", um); });
            setSize (320, 470);
        }

        void layOut() override
        {
            juce::Rectangle<int> d;
            auto r = layOutPedal (56, &d);
            display.setBounds (d);
            auto buttonsRow = r.removeFromBottom (26);
            buttons[0]->setBounds (buttonsRow.removeFromLeft (buttonsRow.getWidth() / 2).reduced (6, 0));
            buttons[1]->setBounds (buttonsRow.reduced (6, 0));
            const int s = juce::jmin (r.getWidth(), r.getHeight());
            knobs[0]->setBounds (r.withSizeKeepingCentre (s, s));
        }

    private:
        te::LowPassPlugin& filter;
        Rack::Display display;

        void drawResponse (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            const float fc = filter.frequency->getCurrentValue();
            const bool low = filter.isLowPass();
            juce::Path curve;

            for (int i = 0; i <= (int) r.getWidth(); ++i)
            {
                const float f = 20.0f * std::pow (1000.0f, (float) i / r.getWidth());
                const float ratio = low ? f / fc : fc / f;
                const float db = -10.0f * std::log10 (1.0f + std::pow (ratio, 4.0f));   // (12 dB/oct, as the plugin's biquad)
                const float y = r.getY() + 6.0f + (-db / 36.0f) * (r.getHeight() - 8.0f);
                i == 0 ? curve.startNewSubPath (r.getX() + (float) i, y) : curve.lineTo (r.getX() + (float) i, juce::jmin (r.getBottom(), y));
            }

            g.setColour (light.withAlpha (0.25f));
            g.strokePath (curve, juce::PathStrokeType (4.0f));
            g.setColour (light);
            g.strokePath (curve, juce::PathStrokeType (1.4f));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::bold)));
            g.drawText ((fc >= 1000.0f ? juce::String (fc / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (fc)) + " Hz") + (low ? "  LP" : "  HP"),
                        r, juce::Justification::topRight, false);
        }
    };

    class PitchPanel : public StompPanel
    {
    public:
        explicit PitchPanel (te::PitchShiftPlugin& p)
            : StompPanel (p, HardwareStyle::makeLook (Look::Finish::blueGrey, Look::Knob::machined), "PS-5  PITCH SHIFTER", "Pitch", juce::Colour (0xff4cc2e0)),
              shifter (p), display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawInterval (g, r, light); }, juce::Colour (0xff8fe3ff))
        {
            display.signature = [this] { return juce::String (shifter.semitones->getCurrentValue()); };
            addAndMakeVisible (display);
            auto semis = Rack::bind (*shifter.semitones);
            auto& k = knob (std::move (semis), "Semitones", look, juce::Colour (0xffd9d2bd), 5);
            k.scaleText = [] (double v) { return (v > 0.0 ? "+" : "") + juce::String (juce::roundToInt (v)); };

            auto step = [this] (float by)
            {
                return [this, by]
                {
                    auto s = shifter.semitones;
                    const auto range = s->getValueRange();
                    s->parameterChangeGestureBegin();
                    s->setParameter (juce::jlimit (range.getStart(), range.getEnd(), std::round (s->getCurrentValue()) + by), juce::sendNotification);
                    s->parameterChangeGestureEnd();
                };
            };

            button ("-12", juce::Colour (0xfff2c46b), [] { return false; }, step (-12.0f));
            button ("-1", juce::Colour (0xfff2c46b), [] { return false; }, step (-1.0f));
            button ("+1", juce::Colour (0xfff2c46b), [] { return false; }, step (1.0f));
            button ("+12", juce::Colour (0xfff2c46b), [] { return false; }, step (12.0f));
            setSize (320, 480);
        }

        void layOut() override
        {
            juce::Rectangle<int> d;
            auto r = layOutPedal (56, &d);
            display.setBounds (d);
            auto row = r.removeFromBottom (24);
            const int w = row.getWidth() / 4;

            for (int i = 0; i < 4; ++i)
                buttons[i]->setBounds (row.removeFromLeft (w).reduced (4, 0));

            const int s = juce::jmin (r.getWidth(), r.getHeight() - 6);
            knobs[0]->setBounds (r.withSizeKeepingCentre (s, s));
        }

    private:
        te::PitchShiftPlugin& shifter;
        Rack::Display display;

        void drawInterval (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            const float v = shifter.semitones->getCurrentValue();
            const int n = juce::roundToInt (v);
            static const char* names[] = { "UNISON", "MINOR 2ND", "MAJOR 2ND", "MINOR 3RD", "MAJOR 3RD", "4TH", "TRITONE", "5TH", "MINOR 6TH", "MAJOR 6TH", "MINOR 7TH", "MAJOR 7TH", "OCTAVE" };
            const int a = std::abs (n);
            const juce::String name = a == 0 ? juce::String ("ORIGINAL") : a % 12 == 0 ? juce::String (a / 12) + (a / 12 == 1 ? " OCTAVE" : " OCTAVES")
                                                                         : juce::String (names[a % 12]) + (a > 12 ? " +" + juce::String (a / 12) + " OCT" : juce::String());
            g.setColour (light);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 22.0f, juce::Font::bold)));
            g.drawText ((v > 0.0f ? "+" : "") + juce::String (v, std::abs (v - (float) n) < 0.01f ? 0 : 2), r.removeFromLeft (r.getWidth() * 0.45f), juce::Justification::centredLeft, false);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::bold)));
            g.drawText (name + (n > 0 ? "  UP" : n < 0 ? "  DOWN" : ""), r, juce::Justification::centredRight, false);
        }
    };

    //==============================================================================
    // Doubler: a 1U vocal processor, the two copies drawn in the display left and right, late and detuned.
    class DoublerPanel : public Panel
    {
    public:
        explicit DoublerPanel (DoublerPlugin& d)
            : doubler (d), look (HardwareStyle::makeLook (Look::Finish::brushed, Look::Knob::machined)), accent (0xff4cc2e0),
              display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawVoices (g, r, light); }, juce::Colour (0xff8fe3ff))
        {
            display.signature = [this] { juce::String s; for (auto* p : doubler.getAutomatableParameters()) s << p->getCurrentValue() << ","; return s; };
            addAndMakeVisible (display);
            const auto cap = juce::Colour (0xff1d1e21);
            knob (Rack::bind (*doubler.mix), "Mix", look, cap);
            knob (Rack::bind (*doubler.detune), "Detune", look, cap);
            knob (Rack::bind (*doubler.delay), "Delay", look, cap);
            knob (Rack::bind (*doubler.width), "Width", look, cap);
            addPowerSwitch (doubler);
            setSize (820, 200);
        }

        void paint (juce::Graphics& g) override   { Rack::drawRackUnit (g, getLocalBounds(), look, "VX-2", "Vocal Doubler", accent); }

        void layOut() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth, 0).reduced (16, 0).withTrimmedTop (40).withTrimmedBottom (12);
            display.setBounds (r.removeFromLeft (250));
            r.removeFromLeft (16);
            const int w = r.getWidth() / 4;

            for (auto* k : knobs)
                k->setBounds (r.removeFromLeft (w).withHeight (juce::jmin (w + 30, r.getHeight())));
        }

    private:
        DoublerPlugin& doubler;
        Look look;
        juce::Colour accent;
        Rack::Display display;

        void drawVoices (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            const float width = doubler.width->getCurrentValue() / 100.0f, delay = doubler.delay->getCurrentValue(), detune = doubler.detune->getCurrentValue();
            const float mix = doubler.mix->getCurrentValue() / 100.0f;
            g.setColour (light.withAlpha (0.35f));
            g.drawVerticalLine ((int) r.getCentreX(), r.getY() + 14.0f, r.getBottom());
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.5f, juce::Font::plain)));
            g.drawText ("L", r.withHeight (12.0f), juce::Justification::topLeft, false);
            g.drawText ("R", r.withHeight (12.0f), juce::Justification::topRight, false);
            g.drawText ("+" + juce::String (juce::roundToInt (delay)) + " ms  " + juce::String (detune, 1) + " ct", r.withHeight (12.0f), juce::Justification::centredTop, false);

            // The lead in the middle; the copies out to the width, lower as the mix falls.
            auto dot = [&] (float x, float size, float alpha)
            {
                g.setColour (light.withAlpha (alpha));
                g.fillEllipse (juce::Rectangle<float> (size, size).withCentre ({ x, r.getCentreY() + 8.0f }));
            };

            dot (r.getCentreX(), 18.0f, 0.95f);
            const float spread = r.getWidth() * 0.42f * width;
            dot (r.getCentreX() - spread, 6.0f + 12.0f * mix, 0.4f + 0.5f * mix);
            dot (r.getCentreX() + spread, 6.0f + 12.0f * mix, 0.4f + 0.5f * mix);
        }
    };

    //==============================================================================
    // Mastering: a 2U mastering processor -- twin VUs (in, out) and the limiter's GR, then the chain's sections.
    class MasteringPanel : public Panel
    {
    public:
        explicit MasteringPanel (MasteringPlugin& m)
            : master (m), look (HardwareStyle::makeLook (Look::Finish::brushed, Look::Knob::machined)), accent (0xffdcaa48),
              inMeter ([this] { return master.meterInputDb.load(); }), outMeter ([this] { return master.meterOutputDb.load(); }),
              limitMeter ([this] { return master.meterLimiterDb.load(); })
        {
            inMeter.caption = "INPUT";
            outMeter.caption = "OUTPUT";
            limitMeter.caption = "LIMIT";
            limitMeter.mode = Rack::VuMeter::Mode::gainReduction;

            for (auto* m2 : { &inMeter, &outMeter, &limitMeter })
                addAndMakeVisible (m2);

            using P = MasteringPlugin;
            const struct { P::Param p; const char* name; juce::Colour cap; } controls[] =
            {
                // Row 1: filter, match, tone.
                { P::lowCut, "Low Cut", juce::Colour (0xff1d1e21) }, { P::matchAmount, "Match EQ", juce::Colour (0xff8a6fc4) },
                { P::low, "Low", juce::Colour (0xff3a6fc4) }, { P::lowMid, "Low-Mid", juce::Colour (0xff2f9a50) },
                { P::presence, "Presence", juce::Colour (0xff2f9a50) }, { P::air, "Air", juce::Colour (0xffc8323a) },
                // Row 2: dynamics, image.
                { P::glue, "Glue", juce::Colour (0xff1d1e21) }, { P::punch, "Punch", juce::Colour (0xff1d1e21) },
                { P::glueLow, "Low", juce::Colour (0xff3a6fc4) }, { P::glueMid, "Mid", juce::Colour (0xff2f9a50) },
                { P::glueHigh, "High", juce::Colour (0xffc8323a) }, { P::width, "Width", juce::Colour (0xff1d1e21) },
                // Row 3: colour, output, compare.
                { P::character, "Character", juce::Colour (0xffd29458) }, { P::warmth, "Drive", juce::Colour (0xffd29458) },
                { P::excite, "Excite", juce::Colour (0xffd29458) }, { P::loudness, "Loudness", juce::Colour (0xffd9d2bd) },
                { P::ceiling, "Ceiling", juce::Colour (0xffd9d2bd) }, { P::compareGain, "Level", juce::Colour (0xff1d1e21) },
            };

            for (auto& c : controls)
            {
                auto& k = knob (Rack::bind (master.getParam (c.p)), c.name, look, c.cap, c.p == P::character ? 4 : 3);

                // Each character printed at its own step, short enough to fit.
                if (c.p == P::character)
                    k.scaleText = [] (double v) { return juce::StringArray { "Clean", "Tape", "Tube", "Trans" }[juce::jlimit (0, 3, juce::roundToInt (v))]; };
            }

            auto& cmp = master.getParam (P::compare);
            button ("COMPARE", juce::Colour (0xfff2c46b), [&cmp] { return cmp.getCurrentValue() >= 0.5f; },
                    [&cmp] { cmp.parameterChangeGestureBegin(); cmp.setParameter (cmp.getCurrentValue() >= 0.5f ? 0.0f : 1.0f, juce::sendNotification); cmp.parameterChangeGestureEnd(); });
            addPowerSwitch (master);
            setSize (1060, 420);
        }

        void paint (juce::Graphics& g) override
        {
            Rack::drawRackUnit (g, getLocalBounds(), look, "MX-1", "Mastering Processor", accent);

            for (auto& [area, title] : sections)
                Rack::drawSectionTitle (g, area.toFloat(), title, look);
        }

        void layOut() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth, 0).reduced (16, 0).withTrimmedTop (40).withTrimmedBottom (12);
            auto meters = r.removeFromLeft (300);
            auto top = meters.removeFromTop (118);
            inMeter.setBounds (top.removeFromLeft (148));
            outMeter.setBounds (top.withTrimmedLeft (4));
            meters.removeFromTop (10);
            limitMeter.setBounds (meters.removeFromLeft (148).withHeight (84));
            buttons[0]->setBounds (meters.withTrimmedLeft (16).withHeight (26).withWidth (110).translated (0, 20));
            r.removeFromLeft (16);

            // Three rows: FILTER + MATCH + TONE, DYNAMICS + IMAGE, COLOUR + OUTPUT + COMPARE.
            sections.clear();
            const int knobW = (r.getWidth()) / 6, rowH = (r.getHeight()) / 3;
            auto row1 = r.removeFromTop (rowH), row2 = r.removeFromTop (rowH), row3 = r;
            auto placeRow = [&] (juce::Rectangle<int> row, std::initializer_list<std::pair<const char*, std::vector<int>>> groups)
            {
                for (auto& [title, indices] : groups)
                {
                    auto group = row.removeFromLeft (knobW * (int) indices.size());
                    sections.push_back ({ group.removeFromTop (14).reduced (4, 0), title });

                    for (int i : indices)
                        knobs[i]->setBounds (group.removeFromLeft (knobW).withHeight (juce::jmin (knobW + 26, group.getHeight())));
                }
            };

            placeRow (row1, { { "FILTER", { 0 } }, { "MATCH", { 1 } }, { "TONE", { 2, 3, 4, 5 } } });
            placeRow (row2, { { "GLUE", { 6, 7 } }, { "BANDS", { 8, 9, 10 } }, { "IMAGE", { 11 } } });
            placeRow (row3, { { "COLOUR", { 12, 13, 14 } }, { "OUTPUT", { 15, 16 } }, { "COMPARE", { 17 } } });
        }

    private:
        MasteringPlugin& master;
        Look look;
        juce::Colour accent;
        Rack::VuMeter inMeter, outMeter, limitMeter;
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> sections;
    };

    //==============================================================================
    // Repair: a 2U restoration unit -- de-click and de-clip, a readout of what it has fixed.
    class RepairPanel : public Panel
    {
    public:
        explicit RepairPanel (RepairPlugin& r)
            : repair (r), look (HardwareStyle::makeLook (Look::Finish::charcoal, Look::Knob::machined)), accent (0xff58b8d2),
              readout ([this] (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour light) { drawReadout (g, area, light); }, juce::Colour (0xff7fd8f0))
        {
            using P = RepairPlugin;
            knob (Rack::bind (repair.getParam (P::clickSensitivity)), "De-click", look, juce::Colour (0xff3a6fc4));
            knob (Rack::bind (repair.getParam (P::clipLevel)), "Clip Level", look, juce::Colour (0xffc8323a), 3);
            knob (Rack::bind (repair.getParam (P::output)), "Output", look, juce::Colour (0xffd9d2bd), 3);

            for (auto [param, text] : { std::pair { P::declip, "DE-CLIP" }, std::pair { P::listen, "LISTEN" } })
            {
                auto& p = repair.getParam (param);
                button (text, param == P::listen ? juce::Colour (0xfff2c46b) : accent, [&p] { return p.getCurrentValue() >= 0.5f; },
                        [&p] { p.parameterChangeGestureBegin(); p.setParameter (p.getCurrentValue() >= 0.5f ? 0.0f : 1.0f, juce::sendNotification); p.parameterChangeGestureEnd(); });
            }

            readout.signature = [this] { return juce::String (repair.getClicksRepaired()) + "/" + juce::String (repair.getClipsRepaired()); };
            addAndMakeVisible (readout);
            addPowerSwitch (repair);
            setSize (760, 236);
        }

        void paint (juce::Graphics& g) override
        {
            Rack::drawRackUnit (g, getLocalBounds(), look, "RP-2", "Restoration  /  De-click  De-clip", accent);

            for (auto& [area, title] : sections)
                Rack::drawSectionTitle (g, area.toFloat(), title, look);
        }

        void layOut() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth, 0).reduced (16, 0).withTrimmedTop (44).withTrimmedBottom (14);
            sections.clear();
            auto section = [&] (int width, const char* title)
            {
                auto s = r.removeFromLeft (width);
                r.removeFromLeft (12);
                sections.push_back ({ s.removeFromTop (14).reduced (4, 0), title });
                return s;
            };

            auto clicks = section (120, "CLICKS");
            knobs[0]->setBounds (clicks.withHeight (146));
            auto clipping = section (130, "CLIPPING");
            buttons[0]->setBounds (clipping.removeFromTop (34).reduced (14, 4));
            knobs[1]->setBounds (clipping.withHeight (120));
            auto out = section (120, "OUTPUT");
            knobs[2]->setBounds (out.withHeight (146));
            auto fixed = r.withTrimmedTop (14);
            buttons[1]->setBounds (fixed.removeFromBottom (30).withSizeKeepingCentre (110, 26));
            readout.setBounds (fixed.reduced (4, 10));
        }

    private:
        RepairPlugin& repair;
        Look look;
        juce::Colour accent;
        Rack::Display readout;
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> sections;

        void drawReadout (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour light)
        {
            auto rows = area.reduced (6.0f, 2.0f);
            const float h = rows.getHeight() / 2.0f;

            for (auto [label, count] : { std::pair { "CLICKS FIXED", repair.getClicksRepaired() }, std::pair { "PEAKS RESTORED", repair.getClipsRepaired() } })
            {
                auto row = rows.removeFromTop (h);
                g.setColour (light.withAlpha (0.6f));
                g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
                g.drawText (label, row.removeFromTop (16.0f), juce::Justification::centredLeft);
                g.setColour (light);
                g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 22.0f, juce::Font::bold));
                g.drawText (juce::String (count), row, juce::Justification::centredLeft);
            }
        }
    };

    //==============================================================================
    // Tuner: a pedal tuner -- the note big in the display, a strip of LEDs for the cents (green in the
    // middle when in tune), the reference A4 on a knob, mute-while-tuning on a lit button.
    class TunerPanel : public StompPanel
    {
    public:
        explicit TunerPanel (TunerPlugin& t)
            : StompPanel (t, HardwareStyle::makeLook (Look::Finish::charcoal, Look::Knob::ribbed), "TU-3  CHROMATIC TUNER", "Tuner", juce::Colour (0xff3cd070)),
              tuner (t), display ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawNote (g, r, light); }, juce::Colour (0xff7dff9a))
        {
            addAndMakeVisible (display);
            auto ref = Rack::bind (*tuner.reference);
            ref.defaultValue = 440.0;
            auto& k = knob (std::move (ref), "A4 Ref", look, juce::Colour (0xff1d1e21), 3);
            k.scaleText = [] (double v) { return juce::String (juce::roundToInt (v)); };

            auto mute = tuner.mute;
            button ("MUTE", juce::Colour (0xffff4a3a), [mute] { return mute->getCurrentValue() >= 0.5f; },
                    [mute] { mute->parameterChangeGestureBegin(); mute->setParameter (mute->getCurrentValue() >= 0.5f ? 0.0f : 1.0f, juce::sendNotification); mute->parameterChangeGestureEnd(); });
            detector.prepare ((int) buffer.size());
            setSize (320, 460);
        }

        void paint (juce::Graphics& g) override
        {
            StompPanel::paint (g);

            // The LED strip: 21 lamps, -50 .. +50 cents.
            const float c = juce::jlimit (-50.0f, 50.0f, smoothedCents);
            const int lit = frequency > 0.0f ? juce::roundToInt ((c + 50.0f) / 5.0f) : -1;

            for (int i = 0; i <= 20; ++i)
            {
                const float x = strip.getX() + strip.getWidth() * (float) i / 20.0f;
                const auto colour = i == 10 ? juce::Colour (0xff3cff6a) : std::abs (i - 10) <= 3 ? juce::Colour (0xffffc43a) : juce::Colour (0xffff3a2a);
                Rack::drawLamp (g, { x, strip.getCentreY() }, i == 10 ? 4.5f : 3.5f, colour, i == lit || (i == 10 && lit >= 0 && std::abs (c) <= 3.0f) ? 1.0f : 0.0f);
            }
        }

        void layOut() override
        {
            juce::Rectangle<int> d;
            auto r = layOutPedal (96, &d);
            display.setBounds (d);
            strip = r.removeFromBottom (20).reduced (14, 0).toFloat();
            r.removeFromBottom (6);
            buttons[0]->setBounds (r.removeFromRight (r.getWidth() / 2).withSizeKeepingCentre (86, 26));
            knobs[0]->setBounds (r.withSizeKeepingCentre (juce::jmin (r.getWidth(), r.getHeight()), juce::jmin (r.getWidth(), r.getHeight())));
        }

    private:
        TunerPlugin& tuner;
        Rack::Display display;
        juce::Rectangle<float> strip;
        std::vector<float> buffer = std::vector<float> (4096);
        PitchDetector detector;
        float frequency = 0.0f, smoothedCents = 0.0f;
        int silentFrames = 0;

        void tick() override
        {
            StompPanel::tick();
            tuner.copyLatest (buffer.data(), (int) buffer.size());
            const auto f = detector.detect (buffer.data(), (int) buffer.size(), tuner.getSampleRate(), 27.0f, 2100.0f);   // (A0 .. C7)

            if (f > 0.0f)
            {
                const double midi = 69.0 + 12.0 * std::log2 (f / tuner.getReference());
                const float cents = (float) ((midi - std::round (midi)) * 100.0);
                const bool sameNote = frequency > 0.0f && std::abs (std::log2 (f / frequency)) < 1.0 / 24.0;
                smoothedCents = sameNote ? smoothedCents * 0.6f + cents * 0.4f : cents;
                frequency = f;
                silentFrames = 0;
            }
            else if (++silentFrames > 10)   // (holds the last reading briefly)
            {
                frequency = 0.0f;
            }

            repaint (strip.toNearestInt().expanded (8));
        }

        void drawNote (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            const auto mono = juce::Font::getDefaultMonospacedFontName();

            if (frequency <= 0.0f)
            {
                g.setColour (light.withAlpha (0.35f));
                g.setFont (juce::Font (juce::FontOptions (mono, 44.0f, juce::Font::bold)));
                g.drawText ("--", r.withTrimmedBottom (16.0f), juce::Justification::centred, false);
                g.setFont (juce::Font (juce::FontOptions (mono, 10.0f, juce::Font::bold)));
                g.drawText ("PLAY A SINGLE NOTE   A4=" + juce::String (tuner.getReference(), 1), r, juce::Justification::centredBottom, false);
                return;
            }

            const double midi = 69.0 + 12.0 * std::log2 (frequency / tuner.getReference());
            const int nearest = (int) std::round (midi);
            const bool inTune = std::abs (smoothedCents) <= 3.0f;
            const auto colour = inTune ? light : std::abs (smoothedCents) <= 15.0f ? juce::Colour (0xffffc43a) : juce::Colour (0xffff5a3a);
            g.setColour (colour);
            g.setFont (juce::Font (juce::FontOptions (mono, 50.0f, juce::Font::bold)));
            auto noteArea = r.withTrimmedBottom (16.0f);
            g.drawText (names[((nearest % 12) + 12) % 12], noteArea, juce::Justification::centred, false);
            g.setFont (juce::Font (juce::FontOptions (mono, 14.0f, juce::Font::bold)));
            g.drawText (juce::String (nearest / 12 - 1), noteArea.withTrimmedLeft (noteArea.getWidth() * 0.5f + 34.0f), juce::Justification::centredLeft, false);
            g.setFont (juce::Font (juce::FontOptions (mono, 10.0f, juce::Font::bold)));
            g.setColour (light.withAlpha (0.8f));
            g.drawText (juce::String (frequency, 1) + " HZ   " + (smoothedCents >= 0 ? "+" : "") + juce::String (smoothedCents, 1) + " CT",
                        r, juce::Justification::centredBottom, false);
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> create (te::Plugin& p)
{
    if (auto* c = dynamic_cast<te::CompressorPlugin*> (&p))  return std::make_unique<CompressorPanel> (*c);
    if (auto* e = dynamic_cast<te::EqualiserPlugin*> (&p))   return std::make_unique<EqPanel> (*e);
    if (auto* r = dynamic_cast<te::ReverbPlugin*> (&p))      return std::make_unique<ReverbPanel> (*r);
    if (auto* d = dynamic_cast<te::DelayPlugin*> (&p))       return std::make_unique<DelayPanel> (*d);
    if (auto* c = dynamic_cast<te::ChorusPlugin*> (&p))      return std::make_unique<ChorusPanel> (*c);
    if (auto* f = dynamic_cast<te::PhaserPlugin*> (&p))      return std::make_unique<PhaserPanel> (*f);
    if (auto* l = dynamic_cast<te::LowPassPlugin*> (&p))     return std::make_unique<FilterPanel> (*l);
    if (auto* s = dynamic_cast<te::PitchShiftPlugin*> (&p))  return std::make_unique<PitchPanel> (*s);
    if (auto* v = dynamic_cast<DoublerPlugin*> (&p))         return std::make_unique<DoublerPanel> (*v);
    if (auto* m = dynamic_cast<MasteringPlugin*> (&p))       return std::make_unique<MasteringPanel> (*m);
    if (auto* r = dynamic_cast<RepairPlugin*> (&p))          return std::make_unique<RepairPanel> (*r);
    if (auto* t = dynamic_cast<TunerPlugin*> (&p))          return std::make_unique<TunerPanel> (*t);
    return nullptr;
}
}
