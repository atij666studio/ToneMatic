#include "AirwindowsPlugin.h"
#include "ui/HardwareStyle.h"
#include "ui/Rack.h"
#include "AirwinRegistry.h"
#include "pt/PTColours.h"

namespace
{
    const juce::Identifier effectNameId { "awName" };

    juce::Identifier paramId (int i)   { return juce::Identifier ("p" + juce::String (i)); }

    const AirwinRegistry::awReg* findEffect (const juce::String& name)
    {
        auto it = AirwinRegistry::nameToIndex.find (name.toStdString());

        if (it == AirwinRegistry::nameToIndex.end())
            return nullptr;

        return &AirwinRegistry::registry[(size_t) it->second];
    }

    // Where the effects' full write-ups live: next to the app (Windows) or
    // in the bundle's Resources (macOS), copied there by the build.
    juce::File getDocsFolder()
    {
        auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();

        for (auto f : { exe.getChildFile ("AirwindowsDocs"), exe.getSiblingFile ("Resources").getChildFile ("AirwindowsDocs") })
            if (f.isDirectory())
                return f;

        return {};
    }
}

//==============================================================================
const char* AirwindowsPlugin::xmlTypeName = "airwindows";

juce::ValueTree AirwindowsPlugin::createState (const juce::String& name)
{
    juce::ValueTree v (te::IDs::PLUGIN);
    v.setProperty (te::IDs::type, xmlTypeName, nullptr);
    v.setProperty (effectNameId, name, nullptr);
    return v;
}

const std::map<std::string, std::vector<std::string>>& AirwindowsPlugin::getEffectsByCategory()
{
    return AirwinRegistry::fxByCategory;
}

juce::StringArray AirwindowsPlugin::getCollection (const juce::String& collection)
{
    juce::StringArray names;
    auto it = AirwinRegistry::namesByCollection.find (collection.toStdString());

    if (it != AirwinRegistry::namesByCollection.end())
        for (auto& n : it->second)
            names.add (n);

    names.sort (true);
    return names;
}

juce::String AirwindowsPlugin::getDescription (const juce::String& name)
{
    if (auto* r = findEffect (name))
        return r->whatText;

    return {};
}

juce::String AirwindowsPlugin::getDocumentation (const juce::String& name)
{
    auto f = getDocsFolder().getChildFile (name + ".txt");
    return f.existsAsFile() ? f.loadFileAsString() : juce::String();
}

AirwindowsPlugin::AirwindowsPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    // Airwindows effects read the sample rate in their constructors; give
    // them a sane one until initialise() passes the real rate.
    if (AirwinConsolidatedBase::defaultSampleRate < 1000.0f)
        AirwinConsolidatedBase::defaultSampleRate = 48000.0f;

    effectName = state[effectNameId].toString();
    auto* reg = findEffect (effectName);

    if (reg == nullptr)
    {
        // An effect this build doesn't have (renamed or removed upstream):
        // fall back to a transparent one rather than failing to load.
        effectName = "PurestGain";
        reg = findEffect (effectName);
        state.setProperty (effectNameId, effectName, nullptr);
    }

    effect = reg->generator();
    auto* um = getUndoManager();

    for (int i = 0; i < reg->nParams; ++i)
    {
        char name[256] = {};
        effect->getParameterName (i, name);
        auto defaultValue = effect->getParameter (i);
        defaults.push_back (defaultValue);

        auto value = std::make_unique<juce::CachedValue<float>>();
        value->referTo (state, paramId (i), um, defaultValue);

        auto param = addParam ("p" + juce::String (i), juce::String (name).trim(), { 0.0f, 1.0f });
        param->attachToCurrentValue (*value);
        effect->setParameter (i, value->get());

        values.push_back (std::move (value));
        params.push_back (param);
    }
}

AirwindowsPlugin::~AirwindowsPlugin()
{
    notifyListenersOfDeletion();

    for (auto& p : params)
        p->detachFromCurrentValue();
}

juce::String AirwindowsPlugin::getCategory() const
{
    if (auto* r = findEffect (effectName))
        return r->category;

    return {};
}

void AirwindowsPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    effect->setSampleRate ((float) info.sampleRate);

    auto block = juce::jmax (512, info.blockSizeSamples);
    scratchIn.setSize (2, block);
    scratchOut.setSize (2, block);
}

void AirwindowsPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    juce::ScopedNoDenormals noDenormals;

    // Automation and knob moves land in the parameters; Airwindows reads its
    // own copies once per block.
    for (size_t i = 0; i < params.size(); ++i)
        effect->setParameter ((int) i, params[i]->getCurrentValue());

    auto& buffer = *fc.destBuffer;
    const int channels = buffer.getNumChannels();

    if (channels == 0)
        return;

    // Airwindows is always 2-in/2-out and wants separate input and output
    // buffers; a mono track feeds both inputs and gets the left output.
    for (int done = 0; done < fc.bufferNumSamples;)
    {
        const int n = juce::jmin (fc.bufferNumSamples - done, scratchIn.getNumSamples());
        const int start = fc.bufferStartSample + done;

        for (int ch = 0; ch < 2; ++ch)
            scratchIn.copyFrom (ch, 0, buffer, juce::jmin (ch, channels - 1), start, n);

        float* in[2]  = { scratchIn.getWritePointer (0), scratchIn.getWritePointer (1) };
        float* out[2] = { scratchOut.getWritePointer (0), scratchOut.getWritePointer (1) };
        effect->processReplacing (in, out, n);

        for (int ch = 0; ch < juce::jmin (channels, 2); ++ch)
            buffer.copyFrom (ch, start, scratchOut, ch, 0, n);

        done += n;
    }

    te::sanitiseValues (buffer, fc.bufferStartSample, fc.bufferNumSamples, 3.0f);
    meterOutputDb = juce::Decibels::gainToDecibels (buffer.getMagnitude (fc.bufferStartSample, fc.bufferNumSamples), -100.0f);
}

juce::String AirwindowsPlugin::getDisplayText (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) params.size()))
        return {};

    // The effect formats its *current* value, so bring it up to date first
    // (harmless alongside the audio thread: it's the same float).
    effect->setParameter (index, params[(size_t) index]->getCurrentValue());

    char display[256] = {}, label[256] = {};
    effect->getParameterDisplay (index, display);
    effect->getParameterLabel (index, label);

    auto text = juce::String (display).trim();
    auto unit = juce::String (label).trim();
    return unit.isEmpty() ? text : text + " " + unit;
}

bool AirwindowsPlugin::setFromText (int index, const juce::String& text)
{
    if (! juce::isPositiveAndBelow (index, (int) params.size()) || ! effect->canConvertParameterTextToValue (index))
        return false;

    float value = 0.0f;

    if (! effect->parameterTextToValue (index, text.trim().toRawUTF8(), value))
        return false;

    params[(size_t) index]->setParameter (juce::jlimit (0.0f, 1.0f, value), juce::sendNotification);
    return true;
}

void AirwindowsPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    // The effect itself is fixed per instance; restore its parameter values.
    for (size_t i = 0; i < values.size(); ++i)
        if (v.hasProperty (paramId ((int) i)))
            *values[i] = (float) v[paramId ((int) i)];
}

//==============================================================================
// ToneMatic's panel for every Airwindows effect, as a piece of vintage rack
// gear laid out like ToneMatic's own units: a brass nameplate, an IN / OUT
// toggle with a pilot jewel and "?" (the full write-up) across the top; an
// output VU and a lit screen (the description, or the knob being turned) on
// the left; the knobs printed 0 to 10 in a row (two or three for big ones),
// each reading in a small lit window. Drag a knob (Shift for fine),
// double-click it to reset, double-click a reading to type one.
namespace
{
    // Each Airwindows category's accent colour (the faceplate's print, value
    // arcs and readouts), so a glance tells a reverb from a compressor.
    juce::Colour accentFor (const juce::String& category)
    {
        static const std::pair<const char*, juce::uint32> accents[] =
        {
            { "Filter", 0xff3cc8c8 }, { "XYZ Filters", 0xff3cc8c8 }, { "Biquads", 0xff3cc8c8 },
            { "Consoles", 0xffdcaa48 }, { "Reverb", 0xffa286f5 }, { "Ambience", 0xffa286f5 },
            { "Dynamics", 0xffec5a52 }, { "Clipping", 0xffec5a52 },
            { "Saturation", 0xffeb8f3e }, { "Tone Color", 0xffeb8f3e }, { "Distortion", 0xffff6d40 },
            { "Amp Sims", 0xffff6d40 }, { "Tape", 0xffd29458 }, { "Lo-Fi", 0xff78d47a },
            { "Effects", 0xff58a6f5 }, { "Stereo", 0xff58a6f5 }, { "Brightness", 0xfff2d553 },
            { "Subtlety", 0xffcfc092 }, { "Bass", 0xffb867de },
        };

        for (auto& [name, colour] : accents)
            if (category == name)
                return juce::Colour (colour);

        return juce::Colour (0xffa3adb6); // Utility, Dithers, Noise, Unclassified
    }

    using HardwareStyle::drawFaceplate;

    // The Airwindows boxes are older gear than ToneMatic's own: enamel, hammertone, crinkle and
    // painted steel, often between walnut cheeks, bakelite chicken-heads and console knobs printed
    // 0 to 10, a brass nameplate, a pilot jewel and a bat-handle IN / OUT toggle. Picked from the
    // category and the name, so each effect always wears the same box.
    HardwareStyle::Look vintageLookFor (const juce::String& name, const juce::String& category)
    {
        using F = HardwareStyle::Look::Finish;
        using K = HardwareStyle::Look::Knob;
        struct Option { F finish; K knob; bool wood; };
        const auto c = category.toLowerCase();
        std::vector<Option> options;

        if (c.contains ("console") || c.contains ("tape") || c.contains ("tone color") || c.contains ("subtlety"))
            options = { { F::cream, K::chickenHead, true }, { F::hammertone, K::console, true }, { F::oxblood, K::chickenHead, true }, { F::cream, K::console, true } };
        else if (c.contains ("saturation") || c.contains ("distortion") || c.contains ("amp") || c.contains ("clipping"))
            options = { { F::oxblood, K::chickenHead, false }, { F::cream, K::chickenHead, true }, { F::charcoal, K::chickenHead, true }, { F::hammertone, K::chickenHead, false } };
        else if (c.contains ("dynamics"))
            options = { { F::hammertone, K::console, false }, { F::charcoal, K::chickenHead, true }, { F::blueGrey, K::console, false }, { F::cream, K::console, true } };
        else if (c.contains ("reverb") || c.contains ("ambience"))
            options = { { F::cream, K::chickenHead, true }, { F::powderBlue, K::chickenHead, false }, { F::charcoal, K::ribbed, true }, { F::olive, K::chickenHead, false } };
        else if (c.contains ("filter") || c.contains ("biquad") || c.contains ("brightness") || c.contains ("bass"))
            options = { { F::blueGrey, K::console, false }, { F::olive, K::console, false }, { F::cream, K::console, true }, { F::hammertone, K::ribbed, false } };
        else if (c.contains ("lo-fi") || c.contains ("noise") || c.contains ("dither"))
            options = { { F::olive, K::chickenHead, false }, { F::pedalOrange, K::ribbed, false }, { F::hammertone, K::chickenHead, false } };
        else if (c.contains ("effects") || c.contains ("stereo"))
            options = { { F::powderBlue, K::ribbed, false }, { F::pedalOrange, K::chickenHead, false }, { F::blueGrey, K::chickenHead, true }, { F::oxblood, K::ribbed, false } };
        else
            options = { { F::charcoal, K::console, true }, { F::hammertone, K::ribbed, false }, { F::cream, K::ribbed, false }, { F::blueGrey, K::chickenHead, false } };

        const auto pick = options[(size_t) ((juce::uint32) name.toLowerCase().hashCode() % (juce::uint32) options.size())];
        auto look = HardwareStyle::makeLook (pick.finish, pick.knob, pick.wood);
        look.creamKnobs = pick.knob == K::chickenHead && ! look.isLight() && (name.hashCode() & 1) != 0;
        return look;
    }

    // Age on a faceplate: the paint yellowed and darker at the edges, a few fine scuffs.
    void drawPatina (juce::Graphics& g, juce::Rectangle<float> r, int seed)
    {
        g.setColour (juce::Colour (0xff8a6a2e).withAlpha (0.07f));
        g.fillRect (r);
        g.setGradientFill (juce::ColourGradient (juce::Colours::transparentBlack, r.getCentreX(), r.getCentreY(),
                                                 juce::Colours::black.withAlpha (0.22f), r.getX(), r.getY(), true));
        g.fillRect (r);

        juce::Random rng (seed);

        for (int i = 0; i < 9; ++i)
        {
            const juce::Point<float> a { r.getX() + rng.nextFloat() * r.getWidth(), r.getY() + rng.nextFloat() * r.getHeight() };
            const float len = 12.0f + rng.nextFloat() * 40.0f, ang = rng.nextFloat() * juce::MathConstants<float>::twoPi;
            g.setColour ((i % 2 == 0 ? juce::Colours::white : juce::Colours::black).withAlpha (0.05f + rng.nextFloat() * 0.04f));
            g.drawLine ({ a, a.getPointOnCircumference (len, ang) }, 0.7f);
        }
    }

    // A brass plate with the name engraved, held by two screws.
    void drawNameplate (juce::Graphics& g, juce::Rectangle<float> plate, const juce::String& name)
    {
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (plate.translated (0.0f, 1.5f), 3.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe3c47e), plate.getX(), plate.getY(), juce::Colour (0xff8f6c2c), plate.getX(), plate.getBottom(), false));
        g.fillRoundedRectangle (plate, 3.0f);
        g.setTiledImageFill (HardwareStyle::panelGrain(), 0, 0, 0.35f);
        g.fillRoundedRectangle (plate, 3.0f);
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.drawHorizontalLine ((int) plate.getY() + 1, plate.getX() + 3.0f, plate.getRight() - 3.0f);
        g.setColour (juce::Colour (0xff4a3714));
        g.drawRoundedRectangle (plate, 3.0f, 1.0f);

        HardwareStyle::drawScrew (g, { plate.getX() + 9.0f, plate.getCentreY() }, 3.6f, 0.4f);
        HardwareStyle::drawScrew (g, { plate.getRight() - 9.0f, plate.getCentreY() }, 3.6f, 1.9f);

        // Engraved: dark letters with a light edge under them.
        auto text = plate.reduced (20.0f, 0.0f);
        g.setFont (juce::Font (juce::FontOptions ("Georgia", 21.0f, juce::Font::bold)).withExtraKerningFactor (0.06f));
        g.setColour (juce::Colours::white.withAlpha (0.3f));
        g.drawFittedText (name, text.translated (0.0f, 1.0f).toNearestInt(), juce::Justification::centred, 1, 0.6f);
        g.setColour (juce::Colour (0xff2e220c));
        g.drawFittedText (name, text.toNearestInt(), juce::Justification::centred, 1, 0.6f);
    }

    // A bat-handle toggle: up = IN, down = OUT (bypassed).
    class ToggleSwitch : public juce::Component
    {
    public:
        explicit ToggleSwitch (te::Plugin& p) : plugin (p)   { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            const bool on = plugin.isEnabled();
            const auto c = juce::Point<float> (r.getCentreX(), r.getCentreY() + 2.0f);

            // The nut and its washer.
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (c.translated (0.0f, 1.0f)));
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd6d9dd), c.x, c.y - 8.0f, juce::Colour (0xff5c6066), c.x, c.y + 8.0f, false));
            g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (c));

            // The bat, leaning up or down.
            const auto tip = c.translated (0.0f, on ? -14.0f : 14.0f);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.drawLine ({ c.translated (1.5f, 1.5f), tip.translated (1.5f, 1.5f) }, 5.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colours::white, c.x - 2.0f, 0.0f, juce::Colour (0xff70747a), c.x + 3.0f, 0.0f, false));
            g.drawLine ({ c, tip }, 4.5f);
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (tip));
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! getLocalBounds().contains (e.getPosition()))
                return;

            plugin.edit.getUndoManager().beginNewTransaction (plugin.isEnabled() ? "Bypass" : "Enable");
            plugin.setEnabled (! plugin.isEnabled());
            repaint();
        }

    private:
        te::Plugin& plugin;
    };

    class AirwindowsEditor : public te::Plugin::EditorComponent,
                             private juce::Timer
    {
    public:
        explicit AirwindowsEditor (AirwindowsPlugin& p)
            : plugin (p), accent (accentFor (p.getCategory())),
              look (vintageLookFor (p.getEffectName(), p.getCategory())),
              power (p),
              meter ([&p] { return p.meterOutputDb.load(); }),
              screen ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawScreen (g, r, light); }, juce::Colour (0xffffb54a))
        {
            docsButton.setTooltip ("Show Airwindows' full description of this effect");
            docsButton.setClickingTogglesState (true);
            docsButton.onClick = [this] { showDocs (docsButton.getToggleState()); };
            docsButton.setEnabled (AirwindowsPlugin::getDocumentation (plugin.getEffectName()).isNotEmpty());
            docsButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a2622));
            docsButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff8f6c2c));
            docsButton.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffe3c47e));
            addAndMakeVisible (docsButton);

            docs.setMultiLine (true, true);
            docs.setReadOnly (true);
            docs.setScrollbarsShown (true);
            docs.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff15130f));
            docs.setColour (juce::TextEditor::textColourId, juce::Colour (0xffe8dcc0));
            docs.setColour (juce::TextEditor::outlineColourId, juce::Colours::black);
            docs.setFont (juce::Font (juce::FontOptions ("Georgia", 13.5f, juce::Font::plain)));
            addChildComponent (docs);

            meter.caption = "OUTPUT";
            meter.referenceDb = -12.0f;
            screen.signature = [this]
            {
                const bool showingKnob = lastTouched >= 0 && juce::Time::getMillisecondCounter() - touchedAt < 2500;
                return showingKnob ? juce::String (lastTouched) + "|" + plugin.getDisplayText (lastTouched) : juce::String ("description");
            };
            addAndMakeVisible (meter);
            addAndMakeVisible (screen);
            addAndMakeVisible (power);

            for (int i = 0; i < plugin.getNumEffectParameters(); ++i)
            {
                auto* k = knobs.add (new Knob (plugin, i, look, accent));
                k->onTouched = [this, i] { lastTouched = i; touchedAt = juce::Time::getMillisecondCounter(); };
                addAndMakeVisible (k);
            }

            // One row of up to eight knobs, else two or three rows (as wide racks do).
            const int n = juce::jmax (1, knobs.size());
            rows = n <= 8 ? 1 : n <= 16 ? 2 : 3;
            cols = (n + rows - 1) / rows;
            setSize (sides() * 2 + 32 + leftColumnWidth + 16 + juce::jmax (cols * knobWidth, 300),
                     headerHeight + rows * knobHeight + 18);
            startTimerHz (20);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            // Racked (ears) or a desktop box between walnut cheeks.
            auto face = getLocalBounds();

            if (look.woodCheeks)
                drawFaceplate (g, face, look);
            else
                drawFaceplate (g, face = Rack::drawRackEars (g, face, look), look);

            const auto inner = getLocalBounds().toFloat().reduced ((float) sides(), 0.0f);
            drawPatina (g, inner, plugin.getEffectName().hashCode());

            drawNameplate (g, plateArea().toFloat(), plugin.getEffectName());
            auto beside = juce::Rectangle<int> (plateArea().getRight() + 14, plateArea().getY(), 220, plateArea().getHeight());
            g.setColour (look.ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.3f));
            g.drawText ("AIRWINDOWS", beside.removeFromTop (beside.getHeight() / 2), juce::Justification::bottomLeft, false);
            g.setColour (HardwareStyle::printedAccent (accent, look));
            g.drawText (plugin.getCategory().toUpperCase(), beside, juce::Justification::topLeft, false);

            // The pilot jewel (lit while in) and the toggle's legend.
            auto pa = powerArea();
            Rack::drawLamp (g, { (float) pa.getX() - 16.0f, (float) pa.getCentreY() }, 6.0f, juce::Colour (0xffff5a2a), plugin.isEnabled() ? 1.0f : 0.0f);
            g.setColour (look.ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (8.5f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText ("IN", pa.withHeight (10).translated (0, -10), juce::Justification::centred, false);
            g.drawText ("OUT", pa.withHeight (10).withY (pa.getBottom()), juce::Justification::centred, false);

            // A rule under the header; a groove between the meter side and the knobs.
            g.setColour (look.ink.withAlpha (0.3f));
            g.fillRect (juce::Rectangle<float> ((float) inner.getX() + 16.0f, (float) headerHeight - 6.0f, inner.getWidth() - 32.0f, 1.2f));
            const float groove = (float) (knobArea().getX() - 9);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRect (groove, (float) headerHeight + 4.0f, 1.0f, (float) getHeight() - headerHeight - 18.0f);
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.fillRect (groove + 1.0f, (float) headerHeight + 4.0f, 1.0f, (float) getHeight() - headerHeight - 18.0f);

            for (auto p : { juce::Point<float> (inner.getX() + 10.0f, inner.getY() + 10.0f), juce::Point<float> (inner.getRight() - 10.0f, inner.getY() + 10.0f),
                            juce::Point<float> (inner.getX() + 10.0f, inner.getBottom() - 10.0f), juce::Point<float> (inner.getRight() - 10.0f, inner.getBottom() - 10.0f) })
                HardwareStyle::drawScrew (g, p, 4.0f, (float) (p.x + p.y) * 0.01f);
        }

        void resized() override
        {
            power.setBounds (powerArea());
            docsButton.setBounds (powerArea().getX() - 62, powerArea().getY() + 6, 24, 22);

            auto left = leftColumn();
            meter.setBounds (left.removeFromTop (juce::jmin (118, left.getHeight() / 2 + 20)));
            left.removeFromTop (8);
            screen.setBounds (left);

            auto k = knobArea();
            docs.setBounds (k);
            const int x0 = k.getX() + (k.getWidth() - cols * knobWidth) / 2;

            for (int i = 0; i < knobs.size(); ++i)
                knobs[i]->setBounds (x0 + (i % cols) * knobWidth, k.getY() + (i / cols) * knobHeight, knobWidth, knobHeight);
        }

    private:
        static constexpr int headerHeight = 62, knobWidth = 104, knobHeight = 150, leftColumnWidth = 210;

        int sides() const   { return look.woodCheeks ? HardwareStyle::woodCheekWidth : Rack::earWidth; }
        juce::Rectangle<int> plateArea() const
        {
            const int w = juce::jlimit (170, 300, juce::GlyphArrangement::getStringWidthInt (juce::Font (juce::FontOptions ("Georgia", 21.0f, juce::Font::bold)), plugin.getEffectName()) + 56);
            return { sides() + 22, 12, w, 36 };
        }
        juce::Rectangle<int> powerArea() const   { return { getWidth() - sides() - 44, 14, 24, 34 }; }
        juce::Rectangle<int> leftColumn() const  { return { sides() + 22, headerHeight + 6, leftColumnWidth, getHeight() - headerHeight - 22 }; }
        juce::Rectangle<int> knobArea() const
        {
            const int x = leftColumn().getRight() + 18;
            return { x, headerHeight + 2, getWidth() - sides() - 16 - x, getHeight() - headerHeight - 14 };
        }

        // The screen: the description, or the knob last touched, its name and reading big.
        void drawScreen (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            if (lastTouched >= 0 && juce::Time::getMillisecondCounter() - touchedAt < 2500)
            {
                g.setColour (light.withAlpha (0.7f));
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::bold)));
                g.drawText (plugin.getEffectParameter (lastTouched)->getParameterName().toUpperCase(), r.removeFromTop (16.0f), juce::Justification::centredLeft, false);
                g.setColour (light);
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 20.0f, juce::Font::bold)));
                g.drawFittedText (HardwareStyle::tidyNumber (plugin.getDisplayText (lastTouched)), r.toNearestInt(), juce::Justification::centred, 1, 0.6f);
                return;
            }

            g.setColour (light.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions ("Georgia", 12.5f, juce::Font::italic)));
            g.drawFittedText (AirwindowsPlugin::getDescription (plugin.getEffectName()), r.toNearestInt(), juce::Justification::centredLeft,
                              juce::jmax (1, (int) (r.getHeight() / 15.0f)), 0.9f);
        }

        // A knob printed 0 to 10, its name over it, the effect's own reading in a little lit window under it.
        struct Knob : public juce::Component
        {
            Knob (AirwindowsPlugin& p, int i, const HardwareStyle::Look& look, juce::Colour accentColour)
                : plugin (p), index (i), knob (makeBinding(), p.getEffectParameter (i)->getParameterName(), look,
                                               HardwareStyle::capColourFor (p.getEffectParameter (i)->getParameterName(), accentColour), 6)
            {
                knob.scaleText = [] (double v) { return juce::String (juce::roundToInt (v * 10.0)); };
                addAndMakeVisible (knob);

                value.setJustificationType (juce::Justification::centred);
                value.setColour (juce::Label::textColourId, juce::Colour (0xffffb54a));
                value.setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
                value.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::bold)));
                value.setMinimumHorizontalScale (0.6f);
                value.setEditable (false, true, false);
                value.setTooltip ("Double-click to type a value");
                value.onTextChange = [this]
                {
                    if (! plugin.setFromText (index, value.getText()))
                        if (auto v = value.getText().trim(); v.containsOnly ("0123456789.") && v.isNotEmpty())
                            plugin.getEffectParameter (index)->setParameter (juce::jlimit (0.0f, 1.0f, v.getFloatValue()), juce::sendNotification);

                    sync();
                };
                addAndMakeVisible (value);
                refreshValue();
            }

            std::function<void()> onTouched;

            void paint (juce::Graphics& g) override
            {
                HardwareStyle::drawDisplayWindow (g, value.getBounds().toFloat(), juce::Colour (0xff120d08));
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (4, 2);
                knob.setBounds (r.removeFromTop (juce::jmin (r.getHeight() - 22, r.getWidth() + 18)));
                value.setBounds (r.removeFromTop (20).reduced (6, 1));
            }

            void sync()
            {
                knob.refresh();
                refreshValue();
            }

            void refreshValue()
            {
                if (value.isBeingEdited())
                    return;

                auto text = HardwareStyle::tidyNumber (plugin.getDisplayText (index));   // "0.0000 dB" -> "0 dB"

                if (value.getText() != text)
                    value.setText (text, juce::dontSendNotification);
            }

            Rack::Binding makeBinding()
            {
                Rack::Binding b;
                b.get = [this] { return (double) plugin.getEffectParameter (index)->getCurrentValue(); };
                b.set = [this] (double v)
                {
                    plugin.getEffectParameter (index)->setParameter ((float) v, juce::sendNotification);
                    refreshValue();

                    if (onTouched)
                        onTouched();
                };
                b.begin = [this] { plugin.getEffectParameter (index)->parameterChangeGestureBegin(); };
                b.end = [this] { plugin.getEffectParameter (index)->parameterChangeGestureEnd(); };
                b.defaultValue = plugin.getDefaultValue (index);
                return b;
            }

            AirwindowsPlugin& plugin;
            const int index;
            Rack::Knob knob;
            juce::Label value;
        };

        AirwindowsPlugin& plugin;
        const juce::Colour accent;
        const HardwareStyle::Look look;   // its box: finish, knobs, cheeks or ears
        ToggleSwitch power;
        Rack::VuMeter meter;
        Rack::Display screen;
        juce::TextButton docsButton { "?" };
        juce::TextEditor docs;
        juce::OwnedArray<Knob> knobs;
        int rows = 1, cols = 1, lastTouched = -1;
        juce::uint32 touchedAt = 0;
        bool shownEnabled = true;

        void showDocs (bool show)
        {
            if (show && docs.isEmpty())
                docs.setText (AirwindowsPlugin::getDocumentation (plugin.getEffectName()), false);

            docs.setVisible (show);

            for (auto* k : knobs)
                k->setVisible (! show);
        }

        void timerCallback() override
        {
            for (auto* k : knobs)
                k->sync();

            if (lastTouched >= 0 && knobs[lastTouched] != nullptr && knobs[lastTouched]->knob.isMouseButtonDown())
                touchedAt = juce::Time::getMillisecondCounter();

            if (plugin.isEnabled() != shownEnabled)
            {
                shownEnabled = plugin.isEnabled();
                repaint();
                power.repaint();
            }
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> AirwindowsPlugin::createEditor()
{
    return std::make_unique<AirwindowsEditor> (*this);
}
