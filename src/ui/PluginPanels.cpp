#include "PluginPanels.h"
#include "HardwareStyle.h"
#include "../ParamKnob.h"

namespace PluginPanels
{
namespace
{
    using Look = HardwareStyle::Look;
    using F = Look::Finish;
    using K = Look::Knob;

    enum class Kind { knob, big, toggle, choice };

    struct Control
    {
        const char* param;            // the plugin's parameter name
        const char* label = nullptr;  // printed under it (nullptr: the name)
        Kind kind = Kind::knob;
    };

    struct Section
    {
        const char* title;
        std::vector<Control> controls;
    };

    struct Layout
    {
        const char* match;            // the plugin's name contains this
        const char* title;            // on the nameplate
        const char* subtitle;
        Look look;
        const char* category;         // its accent colour (HardwareStyle::accentFor)
        std::vector<std::vector<Section>> rows;
    };

    constexpr auto big = Kind::big;
    constexpr auto toggle = Kind::toggle;
    constexpr auto choice = Kind::choice;

    const std::vector<Layout>& layouts()
    {
        static const std::vector<Layout> all =
        {
            { "Dragonfly Hall", "Dragonfly Hall", "Reverb  /  Michael Willis & Rob van den Berg",
              HardwareStyle::makeLook (F::brushed, K::ribbed), "Reverb",
              {
                  { { "Levels", { { "Dry Level", "Dry" }, { "Early Level", "Early" }, { "Late Level", "Late" }, { "Early Send", "Early Send" } } },
                    { "Space", { { "Size", nullptr, big }, { "Width" }, { "Predelay" }, { "Diffuse" } } } },
                  { { "Decay", { { "Decay", nullptr, big }, { "Modulation" }, { "Spin" }, { "Wander" } } },
                    { "Tone", { { "Low Cut" }, { "Low Cross" }, { "Low Mult" }, { "High Cut" }, { "High Cross" }, { "High Mult" } } } },
              } },

            { "Dragonfly Room", "Dragonfly Room", "Reverb  /  Michael Willis",
              HardwareStyle::makeLook (F::cream, K::chickenHead), "Reverb",
              {
                  { { "Levels", { { "Dry Level", "Dry" }, { "Early Level", "Early" }, { "Early Send" }, { "Late Level", "Late" } } },
                    { "Room", { { "Size", nullptr, big }, { "Decay", nullptr, big }, { "Width" }, { "Predelay" }, { "Diffuse" } } } },
                  { { "Motion", { { "Spin" }, { "Wander" } } },
                    { "Tone", { { "Low Cut" }, { "Low Boost" }, { "Boost Freq" }, { "High Cut" }, { "Early Damp" }, { "Late Damp" } } } },
              } },

            { "Dragonfly Plate", "Dragonfly Plate", "Reverb  /  Michael Willis",
              HardwareStyle::makeLook (F::anodised, K::machined), "Reverb",
              {
                  { { "Plate", { { "Algorithm", nullptr, choice }, { "Decay", nullptr, big }, { "Predelay" }, { "Width" } } },
                    { "Levels", { { "Dry Level", "Dry" }, { "Wet Level", "Wet" } } } },
                  { { "Tone", { { "Low Cut" }, { "High Cut" }, { "Dampen" } } } },
              } },

            { "Dragonfly Early", "Dragonfly Early", "Early Reflections  /  Michael Willis",
              HardwareStyle::makeLook (F::olive, K::ribbed), "Reverb",
              {
                  { { "Room", { { "Program", "Space", choice }, { "Size", nullptr, big }, { "Width" } } },
                    { "Levels", { { "Dry Level", "Dry" }, { "Wet Level", "Wet" } } } },
                  { { "Tone", { { "Low Cut" }, { "High Cut" } } } },
              } },

            { "CHOWTapeModel", "Chow Tape", "Tape machine  /  chowdsp",
              HardwareStyle::makeLook (F::cream, K::chickenHead, true), "Tape",
              {
                  { { "Input", { { "Input Filters On/Off", "Filters", toggle }, { "Input Gain", "Gain", big }, { "Input Low Cut", "Low Cut" },
                                 { "Input High Cut", "High Cut" }, { "Input Cut Makeup", "Makeup", toggle } } },
                    { "Tape", { { "Tape On/Off", "On", toggle }, { "Tape Drive", "Drive", big }, { "Tape Saturation", "Saturation", big },
                                { "Tape Bias", "Bias" }, { "Tape Mode", "Mode", choice } } },
                    { "Output", { { "Dry/Wet", "Mix" }, { "Output Gain", "Gain", big } } } },
                  { { "Tone", { { "Tone On/Off", "On", toggle }, { "Tone Bass", "Bass" }, { "Tone Treble", "Treble" }, { "Tone Transition Frequency", "Transition" } } },
                    { "Compression", { { "Compression On/Off", "On", toggle }, { "Compression Amount", "Amount" }, { "Compression Attack", "Attack" },
                                       { "Compression Release", "Release" } } },
                    { "Stereo", { { "Mid/Side Mode", "M/S", toggle }, { "Stereo Balance", "Balance" }, { "Stereo Makeup", "Makeup", toggle } } } },
                  { { "Loss", { { "Loss On/Off", "On", toggle }, { "Tape Speed", "Speed" }, { "Tape Spacing", "Spacing" }, { "Tape Thickness", "Thickness" },
                                { "Playhead Gap", "Gap" }, { "Azimuth" } } },
                    { "Wow / Flutter", { { "Wow/Flutter On/Off", "On", toggle }, { "Wow Rate" }, { "Wow Depth" }, { "Wow Variance", "Variance" },
                                         { "Wow Drift", "Drift" }, { "Flutter Rate" }, { "Flutter Depth" } } } },
                  { { "Degrade", { { "Degrade On/Off", "On", toggle }, { "Degrade Depth", "Depth" }, { "Degrade Amount", "Amount" },
                                   { "Degrade Variance", "Variance" }, { "Degrade Envelope", "Envelope" }, { "Degrade Point1x", "0.1x", toggle } } },
                    { "Chew", { { "Chew On/Off", "On", toggle }, { "Chew Depth", "Depth" }, { "Chew Freq", "Freq" }, { "Chew Variance", "Variance" } } },
                    { "Oversampling", { { "Oversampling Factor", "Factor", choice }, { "Oversampling Mode", "Mode", choice } } } },
              } },

            { "ZaMultiComp", "ZaMultiComp", "Three-band compressor  /  Damien Zammit",
              HardwareStyle::makeLook (F::blueGrey, K::machined), "Dynamics",
              {
                  { { "Low band", { { "ZamComp 1 ON", "On", toggle }, { "Listen 1", "Listen", toggle }, { "Threshold 1", "Threshold", big }, { "Ratio1", "Ratio" },
                                    { "Knee1", "Knee" }, { "Attack1", "Attack" }, { "Release1", "Release" }, { "Makeup 1", "Makeup" } } } },
                  { { "Mid band", { { "ZamComp 2 ON", "On", toggle }, { "Listen 2", "Listen", toggle }, { "Threshold 2", "Threshold", big }, { "Ratio2", "Ratio" },
                                    { "Knee2", "Knee" }, { "Attack2", "Attack" }, { "Release2", "Release" }, { "Makeup 2", "Makeup" } } } },
                  { { "High band", { { "ZamComp 3 ON", "On", toggle }, { "Listen 3", "Listen", toggle }, { "Threshold 3", "Threshold", big }, { "Ratio3", "Ratio" },
                                     { "Knee3", "Knee" }, { "Attack3", "Attack" }, { "Release3", "Release" }, { "Makeup 3", "Makeup" } } } },
                  { { "Crossovers", { { "Crossover freq 1", "Low / Mid" }, { "Crossover freq 2", "Mid / High" } } },
                    { "Output", { { "Detection (MAX/avg)", "Max / Avg", toggle }, { "Master Trim", "Trim", big } } } },
              } },

            { "ZamComp", "ZamComp", "Compressor  /  Damien Zammit",
              HardwareStyle::makeLook (F::anodised, K::machined), "Dynamics",
              {
                  { { "Compressor", { { "Threshold", nullptr, big }, { "Ratio", nullptr, big }, { "Knee" } } },
                    { "Timing", { { "Attack" }, { "Release" }, { "Slew" } } },
                    { "Output", { { "Makeup", nullptr, big }, { "Stereo Detection", "Stereo Link", toggle }, { "Sidechain", nullptr, toggle } } } },
              } },

            { "ZamEQ2", "ZamEQ2", "Equaliser  /  Damien Zammit",
              HardwareStyle::makeLook (F::blueGrey, K::console), "EQ",
              {
                  { { "Input", { { "Input gain", "Input" } } },
                    { "Low shelf", { { "Boost/Cut L", "Gain", big }, { "Frequency L", "Freq" } } },
                    { "Peak 1", { { "Boost/Cut 1", "Gain", big }, { "Frequency 1", "Freq" }, { "Bandwidth 1", "Width" } } } },
                  { { "Peak 2", { { "Boost/Cut 2", "Gain", big }, { "Frequency 2", "Freq" }, { "Bandwidth 2", "Width" } } },
                    { "High shelf", { { "Boost/Cut H", "Gain", big }, { "Frequency H", "Freq" } } },
                    { "Output", { { "Output gain", "Output" } } } },
              } },

            { "ZamTube", "ZamTube", "Valve preamp  /  Damien Zammit",
              HardwareStyle::makeLook (F::oxblood, K::chickenHead), "Amps",
              {
                  { { "Input", { { "Input level", "Input" }, { "Insane Boost", "Boost", toggle } } },
                    { "Tube", { { "Tube Drive", "Drive", big } } },
                    { "Tone stack", { { "Bass" }, { "Mids" }, { "Treble" }, { "Tone Stack Model", "Model", choice } } } },
              } },

            { "ZamGate", "ZamGate", "Gate  /  Damien Zammit",
              HardwareStyle::makeLook (F::anodised, K::machined), "Dynamics",
              {
                  { { "Gate", { { "Threshold", nullptr, big }, { "Max gate close", "Range" }, { "Mode open/shut", "Shut", toggle } } },
                    { "Timing", { { "Attack" }, { "Release" } } },
                    { "Output", { { "Makeup" }, { "Sidechain", nullptr, toggle } } } },
              } },

            { "ZamDelay", "ZamDelay", "Delay  /  Damien Zammit",
              HardwareStyle::makeLook (F::hammertone, K::ribbed), "Delay",
              {
                  { { "Delay", { { "Time", nullptr, big }, { "Feedback", nullptr, big }, { "Invert", nullptr, toggle } } },
                    { "Sync", { { "Sync BPM", "Sync", toggle }, { "Divisor", nullptr, choice } } },
                    { "Output", { { "LPF", "Tone" }, { "Dry/Wet", "Mix" }, { "Output Gain", "Gain" } } } },
              } },

            { "ZaMaxim", "ZaMaxim", "Maximiser  /  Damien Zammit",
              HardwareStyle::makeLook (F::brushed, K::machined), "Mastering",
              {
                  { { "Limiter", { { "Input Gain", "Drive", big }, { "Threshold", "Ceiling", big }, { "Release" } } } },
              } },

            { "x42-eq", "x42 Parametric EQ", "Equaliser  /  Robin Gareus",
              HardwareStyle::makeLook (F::charcoal, K::console), "EQ",
              {
                  { { "Filters", { { "Highpass", "HP", toggle }, { "Highpass Frequency", "HP Freq" }, { "Highpass Resonance", "HP Q" },
                                   { "Lowpass", "LP", toggle }, { "Lowpass Frequency", "LP Freq" }, { "Lowpass Resonance", "LP Q" } } },
                    { "Output", { { "Gain", "Output" }, { "Bypass", nullptr, toggle } } } },
                  { { "Low shelf", { { "Lowshelf", "On", toggle }, { "Lowshelf Gain", "Gain", big }, { "Lowshelf Frequency", "Freq" }, { "Lowshelf Bandwidth", "Width" } } },
                    { "Band 1", { { "Section 1", "On", toggle }, { "Gain 1", "Gain", big }, { "Frequency 1", "Freq" }, { "Bandwidth 1", "Width" } } },
                    { "Band 2", { { "Section 2", "On", toggle }, { "Gain 2", "Gain", big }, { "Frequency 2", "Freq" }, { "Bandwidth 2", "Width" } } } },
                  { { "Band 3", { { "Section 3", "On", toggle }, { "Gain 3", "Gain", big }, { "Frequency 3", "Freq" }, { "Bandwidth 3", "Width" } } },
                    { "Band 4", { { "Section 4", "On", toggle }, { "Gain 4", "Gain", big }, { "Frequency 4", "Freq" }, { "Bandwidth 4", "Width" } } },
                    { "High shelf", { { "Highshelf", "On", toggle }, { "Highshelf Gain", "Gain", big }, { "Highshelf Frequency", "Freq" }, { "Highshelf Bandwidth", "Width" } } } },
              } },

            { "x42-dpl", "x42 Peak Limiter", "Limiter  /  Robin Gareus",
              HardwareStyle::makeLook (F::anodised, K::machined), "Mastering",
              {
                  { { "Limiter", { { "Input Gain", "Input", big }, { "Threshold", "Ceiling", big }, { "Release Time", "Release" },
                                   { "True Peak", nullptr, toggle }, { "Bypass", nullptr, toggle } } } },
              } },

            { "x42-comp", "x42 Compressor", "Dynamics  /  Robin Gareus",
              HardwareStyle::makeLook (F::charcoal, K::console), "Dynamics",
              {
                  { { "Compressor", { { "Threshold", nullptr, big }, { "Ratio", nullptr, big }, { "Attack Time", "Attack" }, { "Release Time", "Release" } } },
                    { "Gain", { { "Input Gain", "Input" }, { "Hold", nullptr, toggle }, { "Bypass", nullptr, toggle } } } },
              } },
        };

        return all;
    }

    const Layout* layoutFor (te::Plugin& p)
    {
        auto* ext = dynamic_cast<te::ExternalPlugin*> (&p);

        if (ext == nullptr)
            return nullptr;

        const auto name = ext->desc.name;

        for (auto& l : layouts())
            if (name.containsIgnoreCase (l.match))
                return &l;

        return nullptr;
    }

    // The plugin's own parameter of that name (not Tracktion's insert
    // dry / wet, which share names with some plugins' own).
    te::AutomatableParameter* findParam (te::Plugin& p, const juce::String& name)
    {
        for (auto* param : p.getAutomatableParameters())
            if (param->paramID != "dry level" && param->paramID != "wet level"
                 && param->getParameterName().trim().equalsIgnoreCase (name))
                return param;

        return nullptr;
    }

    //==============================================================================
    // A hardware push button with an LED, its name printed under it.
    class LedSwitch : public juce::Component,
                      public juce::SettableTooltipClient
    {
    public:
        LedSwitch (te::AutomatableParameter& p, const juce::String& labelText, juce::Colour ledColour, const Look& l)
            : param (&p), label (labelText.toUpperCase()), led (ledColour), look (l)
        {
            setTooltip (p.getParameterName());
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            auto text = r.removeFromBottom (18.0f);
            auto cap = r.withSizeKeepingCentre (34.0f, 26.0f).translated (0.0f, -2.0f);
            const bool on = isOn();

            // The button: shadow, a dark cap lit from above, pressed in when on.
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRoundedRectangle (cap.translated (0.5f, on ? 1.0f : 2.5f), 3.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (on ? 0xff2c2e32 : 0xff45484e), 0.0f, cap.getY(),
                                                     juce::Colour (0xff17181b), 0.0f, cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3.0f);
            g.setColour (juce::Colours::black.withAlpha (0.85f));
            g.drawRoundedRectangle (cap, 3.0f, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (on ? 0.06f : 0.18f));
            g.fillRect (cap.reduced (3.0f, 0.0f).withHeight (1.0f).translated (0.0f, 1.5f));

            // The LED, with a glow when lit.
            auto ledArea = juce::Rectangle<float> (8.0f, 8.0f).withCentre (cap.getCentre());

            if (on)
            {
                g.setGradientFill (juce::ColourGradient (led.withAlpha (0.55f), ledArea.getCentreX(), ledArea.getCentreY(),
                                                         led.withAlpha (0.0f), ledArea.getCentreX() + 12.0f, ledArea.getCentreY(), true));
                g.fillEllipse (ledArea.expanded (8.0f));
            }

            g.setColour (on ? led.brighter (0.3f) : led.darker (2.2f).withAlpha (0.9f));
            g.fillEllipse (ledArea);
            g.setColour (juce::Colours::white.withAlpha (on ? 0.7f : 0.15f));
            g.fillEllipse (ledArea.reduced (2.5f).translated (-0.8f, -0.8f));

            g.setColour (look.ink.withAlpha (0.92f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.06f));
            g.drawFittedText (label, text.toNearestInt(), juce::Justification::centred, 1, 0.7f);
        }

        void mouseDown (const juce::MouseEvent&) override
        {
            const auto range = param->getValueRange();
            param->parameterChangeGestureBegin();
            param->setParameter (isOn() ? range.getStart() : range.getEnd(), juce::sendNotification);
            param->parameterChangeGestureEnd();
            repaint();
        }

        void refresh()
        {
            if (isOn() != shownOn)
            {
                shownOn = isOn();
                repaint();
            }
        }

    private:
        te::AutomatableParameter::Ptr param;
        juce::String label;
        juce::Colour led;
        Look look;
        bool shownOn = false;

        bool isOn() const
        {
            const auto range = param->getValueRange();
            return param->getCurrentValue() > range.getStart() + range.getLength() * 0.5f;
        }
    };

    //==============================================================================
    // A mode selector: an LCD-style drop-down, its name printed under it.
    class Selector : public juce::Component
    {
    public:
        Selector (te::AutomatableParameter& p, const juce::String& labelText, juce::Colour accent, const Look& look) : param (&p)
        {
            const auto range = p.getValueRange();
            states = p.isDiscrete() && p.getNumberOfStates() >= 2 ? p.getNumberOfStates() : 0;

            // Plugins that don't say how many states: find them from the text.
            if (states == 0)
            {
                juce::String last;

                for (int i = 0; i <= 64; ++i)
                {
                    const auto v = range.getStart() + range.getLength() * (float) i / 64.0f;
                    const auto t = p.valueToString (v);

                    if (t != last)
                    {
                        values.add (v);
                        names.add (t.trim());
                        last = t;
                    }
                }
            }
            else
            {
                for (int i = 0; i < states; ++i)
                {
                    const auto v = range.getStart() + range.getLength() * (float) i / (float) (states - 1);
                    values.add (v);
                    names.add (p.valueToString (v));
                }
            }

            for (int i = 0; i < names.size(); ++i)
                box.addItem (names[i], i + 1);

            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff0b0c0d));
            box.setColour (juce::ComboBox::textColourId, accent.brighter (0.15f));
            box.setColour (juce::ComboBox::outlineColourId, juce::Colours::white.withAlpha (0.1f));
            box.setColour (juce::ComboBox::arrowColourId, accent);
            box.onChange = [this]
            {
                const int i = box.getSelectedItemIndex();

                if (juce::isPositiveAndBelow (i, values.size()))
                {
                    param->parameterChangeGestureBegin();
                    param->setParameter (values[i], juce::sendNotification);
                    param->parameterChangeGestureEnd();
                }
            };
            addAndMakeVisible (box);

            caption.setText (labelText.toUpperCase(), juce::dontSendNotification);
            HardwareStyle::styleCaption (caption, look);
            addAndMakeVisible (caption);
            refresh();
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (4, 2);
            caption.setBounds (r.removeFromBottom (18));
            box.setBounds (r.withSizeKeepingCentre (r.getWidth(), 24));
        }

        void refresh()
        {
            if (box.isPopupActive())
                return;

            // By its text, or (when the plugin prints it differently) the nearest state.
            int i = names.indexOf (param->getCurrentValueAsString());

            if (i < 0 && ! values.isEmpty())
            {
                const auto v = param->getCurrentValue();
                i = 0;

                for (int k = 1; k < values.size(); ++k)
                    if (std::abs (values[k] - v) < std::abs (values[i] - v))
                        i = k;
            }

            if (i >= 0 && box.getSelectedItemIndex() != i)
                box.setSelectedItemIndex (i, juce::dontSendNotification);
        }

    private:
        te::AutomatableParameter::Ptr param;
        int states = 0;
        juce::Array<float> values;
        juce::StringArray names;
        juce::ComboBox box;
        juce::Label caption;
    };

    //==============================================================================
    class HandMadePanel : public te::Plugin::EditorComponent,
                          private juce::Timer
    {
    public:
        HandMadePanel (te::Plugin& p, const Layout& l) : plugin (p), layout (l)
        {
            accent = HardwareStyle::accentFor (l.category);

            for (auto& row : l.rows)
            {
                auto& rowItems = rows.emplace_back();

                for (auto& section : row)
                {
                    auto& s = rowItems.emplace_back();
                    s.title = juce::String (section.title).toUpperCase();

                    for (auto& c : section.controls)
                    {
                        auto* param = findParam (p, c.param);

                        if (param == nullptr)
                            continue;

                        const juce::String label = c.label != nullptr ? juce::String (c.label) : param->getParameterName();
                        Cell cell;
                        cell.kind = c.kind;

                        if (c.kind == Kind::toggle)
                            cell.component = switches.add (new LedSwitch (*param, label, accent, l.look));
                        else if (c.kind == Kind::choice)
                            cell.component = selectors.add (new Selector (*param, label, accent, l.look));
                        else
                            cell.component = knobs.add (new ParamKnob (*param, label, accent, l.look));

                        addAndMakeVisible (*cell.component);
                        s.cells.push_back (cell);
                    }
                }
            }

            // Sized for the widest row, each row as tall as its tallest control.
            int width = 0, height = HardwareStyle::panelHeaderHeight + 12;

            for (auto& row : rows)
            {
                int w = 0;

                for (auto& s : row)
                    w += sectionWidth (s) + gap;

                width = juce::jmax (width, w - gap);
                height += rowHeight (row) + gap;
            }

            setSize (juce::jmax (360, width + 2 * margin + (l.look.woodCheeks ? 20 : 0)), height + margin - gap);
            startTimerHz (15);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), layout.look);
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight),
                                          layout.title, layout.subtitle, accent, layout.look);

            // Each section: an engraved frame with its name printed in a gap in the top line.
            for (auto& row : rows)
                for (auto& s : row)
                    drawSection (g, s.bounds.toFloat(), s.title);
        }

        void resized() override
        {
            const int left = margin + (layout.look.woodCheeks ? 10 : 0);
            const int available = getWidth() - 2 * left;
            int y = HardwareStyle::panelHeaderHeight + 12;

            for (auto& row : rows)
            {
                const int h = rowHeight (row);
                int natural = -gap;

                for (auto& s : row)
                    natural += sectionWidth (s) + gap;

                // Spread any spare width over the row's sections.
                const int spare = row.empty() ? 0 : (available - natural) / (int) row.size();
                int x = left;

                for (auto& s : row)
                {
                    const int w = sectionWidth (s) + spare;
                    s.bounds = { x, y, w, h };

                    int cellsWidth = 0;

                    for (auto& c : s.cells)
                        cellsWidth += cellWidth (c.kind);

                    int cx = x + (w - cellsWidth) / 2;

                    for (auto& c : s.cells)
                    {
                        const int cw = cellWidth (c.kind), ch = cellHeight (c.kind);
                        c.component->setBounds (cx, y + titleHeight + (h - titleHeight - ch) / 2, cw, ch);
                        cx += cw;
                    }

                    x += w + gap;
                }

                y += h + gap;
            }
        }

    private:
        struct Cell
        {
            Kind kind = Kind::knob;
            juce::Component* component = nullptr;   // (owned by the arrays below)
        };

        struct SectionItems
        {
            juce::String title;
            std::vector<Cell> cells;
            juce::Rectangle<int> bounds;
        };

        static constexpr int margin = 18, gap = 10, titleHeight = 16, sectionPadding = 10;

        te::Plugin& plugin;
        const Layout& layout;
        juce::Colour accent;
        std::vector<std::vector<SectionItems>> rows;
        juce::OwnedArray<ParamKnob> knobs;
        juce::OwnedArray<LedSwitch> switches;
        juce::OwnedArray<Selector> selectors;

        static int cellWidth (Kind k)    { return k == Kind::big ? 112 : k == Kind::choice ? 128 : k == Kind::toggle ? 84 : 86; }
        static int cellHeight (Kind k)   { return k == Kind::big ? 140 : k == Kind::choice ? 64 : k == Kind::toggle ? 64 : 112; }

        static int sectionWidth (const SectionItems& s)
        {
            int w = 2 * sectionPadding;

            for (auto& c : s.cells)
                w += cellWidth (c.kind);

            const auto titleWidth = (int) (s.title.length() * 8.5f) + 40;
            return juce::jmax (w, titleWidth);
        }

        static int rowHeight (const std::vector<SectionItems>& row)
        {
            int h = 0;

            for (auto& s : row)
                for (auto& c : s.cells)
                    h = juce::jmax (h, cellHeight (c.kind));

            return titleHeight + h + 8;
        }

        void drawSection (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title) const
        {
            const auto ink = layout.look.ink;
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.18f));
            const float textW = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), title) + 12.0f;
            const float top = r.getY() + 7.0f;
            auto frame = r.withTop (top).reduced (0.5f);

            // The engraved line: a dark cut and a lit edge under it, broken for the title.
            juce::Path p;
            p.startNewSubPath (frame.getX() + 14.0f, frame.getY());
            p.lineTo (frame.getX() + 4.0f, frame.getY());
            p.quadraticTo (frame.getX(), frame.getY(), frame.getX(), frame.getY() + 4.0f);
            p.lineTo (frame.getX(), frame.getBottom() - 4.0f);
            p.quadraticTo (frame.getX(), frame.getBottom(), frame.getX() + 4.0f, frame.getBottom());
            p.lineTo (frame.getRight() - 4.0f, frame.getBottom());
            p.quadraticTo (frame.getRight(), frame.getBottom(), frame.getRight(), frame.getBottom() - 4.0f);
            p.lineTo (frame.getRight(), frame.getY() + 4.0f);
            p.quadraticTo (frame.getRight(), frame.getY(), frame.getRight() - 4.0f, frame.getY());
            p.lineTo (frame.getX() + 14.0f + textW, frame.getY());

            g.setColour (juce::Colours::white.withAlpha (layout.look.isLight() ? 0.55f : 0.09f));
            g.strokePath (p, juce::PathStrokeType (1.0f), juce::AffineTransform::translation (0.8f, 0.8f));
            g.setColour (layout.look.isLight() ? ink.withAlpha (0.45f) : juce::Colours::black.withAlpha (0.65f));
            g.strokePath (p, juce::PathStrokeType (1.0f));

            g.setColour (ink.withAlpha (0.85f));
            g.drawText (title, juce::Rectangle<float> (frame.getX() + 14.0f, r.getY(), textW, 14.0f), juce::Justification::centred, false);
        }

        void timerCallback() override
        {
            for (auto* k : knobs)     k->refresh();
            for (auto* s : switches)  s->refresh();
            for (auto* s : selectors) s->refresh();
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HandMadePanel)
    };
}

bool has (te::Plugin& p)   { return layoutFor (p) != nullptr; }

std::unique_ptr<te::Plugin::EditorComponent> create (te::Plugin& p)
{
    if (auto* l = layoutFor (p))
        return std::make_unique<HandMadePanel> (p, *l);

    return nullptr;
}
}
