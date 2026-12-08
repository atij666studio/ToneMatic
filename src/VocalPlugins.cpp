#include "VocalPlugins.h"
#include "ui/HardwareStyle.h"
#include "PitchCorrectPlugin.h"
#include "ParamKnob.h"
#include "../third_party/tracktion_engine/modules/tracktion_engine/3rd_party/signalsmith-stretch/signalsmith-stretch.h"

const char* DoublerPlugin::xmlTypeName = "tonematicDoubler";
const char* HarmonyPlugin::xmlTypeName = "tonematicHarmony";

namespace
{
    const juce::Colour vocalAccent (0xffd96fa3);

    juce::String percent (float v)   { return juce::String (juce::roundToInt (v)) + "%"; }

    te::AutomatableParameter::Ptr makeParam (te::Plugin& plugin, juce::OwnedArray<juce::CachedValue<float>>& values,
                                             const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range,
                                             float defaultValue, std::function<juce::String (float)> toText)
    {
        auto* value = values.add (new juce::CachedValue<float>());
        value->referTo (plugin.state, id, plugin.getUndoManager(), defaultValue);
        auto p = plugin.addParam (id, name, range, std::move (toText), [] (const juce::String& s) { return s.getFloatValue(); });
        p->attachToCurrentValue (*value);
        return p;
    }

    void restoreParams (te::Plugin& plugin, const juce::ValueTree& v)
    {
        for (auto* p : plugin.getAutomatableParameters())
            if (v.hasProperty (p->paramID))
                p->setParameter ((float) v[p->paramID], juce::dontSendNotification);
    }

    void detachParams (te::Plugin& plugin)
    {
        for (auto* p : plugin.getAutomatableParameters())
            p->detachFromCurrentValue();
    }

    // A row of knobs with a title and a line of help, for both vocal plugins.
    class KnobPanel : public te::Plugin::EditorComponent,
                      private juce::Timer
    {
    public:
        KnobPanel (juce::String titleText, juce::String helpText) : title (std::move (titleText)), help (std::move (helpText))
        {
            startTimerHz (20);
        }

        void addKnob (te::AutomatableParameter& p, const juce::String& label)
        {
            addAndMakeVisible (knobs.add (new ParamKnob (p, label, vocalAccent)));
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawPanel (g, getLocalBounds(), title.fromFirstOccurrenceOf ("ToneMatic ", false, false),
                                      "ToneMatic  /  Vocal", vocalAccent, help, 2);
        }

        void layOutKnobs (juce::Rectangle<int> area)
        {
            const int w = area.getWidth() / juce::jmax (1, knobs.size());
            for (auto* k : knobs)
                k->setBounds (area.removeFromLeft (w).reduced (4, 0));
        }

        void resized() override   { layOutKnobs (getLocalBounds().reduced (14).withTrimmedTop (66).removeFromTop (96)); }

    protected:
        juce::OwnedArray<ParamKnob> knobs;

        void timerCallback() override
        {
            for (auto* k : knobs)
                k->refresh();
        }

    private:
        juce::String title, help;
    };
}

//==============================================================================
DoublerPlugin::DoublerPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    mix    = makeParam (*this, values, "mix", "Mix", { 0.0f, 100.0f }, 50.0f, percent);
    detune = makeParam (*this, values, "detune", "Detune", { 0.0f, 30.0f }, 9.0f, [] (float v) { return juce::String (v, 1) + " ct"; });
    delay  = makeParam (*this, values, "delay", "Delay", { 3.0f, 40.0f }, 10.0f, [] (float v) { return juce::String (juce::roundToInt (v)) + " ms"; });
    width  = makeParam (*this, values, "width", "Width", { 0.0f, 100.0f }, 100.0f, percent);
}

DoublerPlugin::~DoublerPlugin()
{
    notifyListenersOfDeletion();
    detachParams (*this);
}

void DoublerPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)   { restoreParams (*this, v); }

void DoublerPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    line.assign ((size_t) (sampleRate * 0.1), 0.0f);   // 100 ms is more than the longest delay + drift
    reset();
}

void DoublerPlugin::reset()
{
    std::fill (line.begin(), line.end(), 0.0f);
    writePos = 0;
    phase[0] = 0.0;
    phase[1] = 0.37;
}

void DoublerPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || line.empty())
        return;

    auto& buffer = *fc.destBuffer;
    const int chans = buffer.getNumChannels();

    if (chans == 0)
        return;

    const float wet = mix->getCurrentValue() / 100.0f;
    const float spread = width->getCurrentValue() / 100.0f;
    const double baseMs = delay->getCurrentValue();

    // Each copy drifts at its own slow rate; the depth gives the chosen detune
    // (pitch deviation = delay slope = depth * 2 pi f).
    const double rates[2] = { 0.23, 0.31 };
    const double offsetsMs[2] = { 0.0, juce::jmin (6.0, baseMs * 0.3) };   // the right copy a touch later still
    const int len = (int) line.size();

    for (int i = 0; i < fc.bufferNumSamples; ++i)
    {
        const int at = fc.bufferStartSample + i;
        float in = buffer.getSample (0, at);
        if (chans > 1) in = 0.5f * (in + buffer.getSample (1, at));

        line[(size_t) writePos] = in;

        float copies[2];

        for (int v = 0; v < 2; ++v)
        {
            const double depthSec = (detune->getCurrentValue() / 1731.2) / (juce::MathConstants<double>::twoPi * rates[v]);
            // (The drift swings either side of the delay, not only later, so the copies stay tight to the voice.)
            const double d = juce::jmax (0.001, (baseMs + offsetsMs[v]) * 0.001 + depthSec * std::sin (phase[v] * juce::MathConstants<double>::twoPi));
            double readPos = writePos - d * sampleRate;
            while (readPos < 0) readPos += len;

            const int i0 = (int) readPos;
            const float frac = (float) (readPos - i0);
            copies[v] = line[(size_t) i0] + frac * (line[(size_t) ((i0 + 1) % len)] - line[(size_t) i0]);
            phase[v] += rates[v] / sampleRate;
            if (phase[v] >= 1.0) phase[v] -= 1.0;
        }

        writePos = (writePos + 1) % len;

        // Copy A leans left, copy B right, as far as Width says.
        const float aL = 0.5f + 0.5f * spread, aR = 1.0f - aL;
        const float l = (copies[0] * aL + copies[1] * aR) * wet;
        const float r = (copies[0] * aR + copies[1] * aL) * wet;

        if (chans > 1)
        {
            buffer.addSample (0, at, l);
            buffer.addSample (1, at, r);
        }
        else
        {
            buffer.addSample (0, at, 0.5f * (l + r));
        }
    }
}

std::unique_ptr<te::Plugin::EditorComponent> DoublerPlugin::createEditor()
{
    auto panel = std::make_unique<KnobPanel> ("ToneMatic Doubler",
                                              "Makes one vocal take sound like two: copies a little late and a few cents off, spread left and right. "
                                              "Detune 5-12 ct and Delay 6-15 ms sound natural (longer reads as a slapback).");
    panel->addKnob (*mix, "MIX");
    panel->addKnob (*detune, "DETUNE");
    panel->addKnob (*delay, "DELAY");
    panel->addKnob (*width, "WIDTH");
    panel->setSize (460, 190);
    return panel;
}

//==============================================================================
struct HarmonyPlugin::Shifter
{
    Shifter (double rate)   { stretch.configure (1, (int) (rate * 0.05), (int) (rate * 0.0125)); }
    int latency() const     { return stretch.inputLatency() + stretch.outputLatency(); }
    signalsmith::stretch::SignalsmithStretch<float> stretch;
};

juce::String HarmonyPlugin::intervalName (int steps, bool chromatic)
{
    if (steps == 0)
        return "Off";

    if (chromatic)
        return (steps > 0 ? "+" : "") + juce::String (steps) + " st";

    static const char* names[] = { "", "2nd", "3rd", "4th", "5th", "6th", "7th", "octave" };
    return juce::String (names[std::abs (steps)]) + (steps > 0 ? " above" : " below");
}

HarmonyPlugin::HarmonyPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto stepText = [this] (float v)
    {
        const bool chromatic = scale != nullptr && juce::roundToInt (scale->getCurrentValue()) == 0;
        return intervalName (juce::roundToInt (v), chromatic);
    };

    key      = makeParam (*this, values, "key", "Key", { 0.0f, 11.0f, 1.0f }, 0.0f,
                          [] (float v) { return PitchCorrectPlugin::keyNames()[juce::jlimit (0, 11, juce::roundToInt (v))]; });
    scale    = makeParam (*this, values, "scale", "Scale", { 0.0f, (float) (PitchCorrectPlugin::scaleNames().size() - 1), 1.0f }, 1.0f,
                          [] (float v) { return PitchCorrectPlugin::scaleNames()[juce::jlimit (0, PitchCorrectPlugin::scaleNames().size() - 1, juce::roundToInt (v))]; });
    voice1   = makeParam (*this, values, "voice1", "Voice 1", { -7.0f, 7.0f, 1.0f }, 2.0f, stepText);
    voice2   = makeParam (*this, values, "voice2", "Voice 2", { -7.0f, 7.0f, 1.0f }, -3.0f, stepText);
    level1   = makeParam (*this, values, "level1", "Voice 1 Level", { 0.0f, 100.0f }, 70.0f, percent);
    level2   = makeParam (*this, values, "level2", "Voice 2 Level", { 0.0f, 100.0f }, 60.0f, percent);
    dryLevel = makeParam (*this, values, "dry", "Lead Level", { 0.0f, 100.0f }, 100.0f, percent);
    formants = makeParam (*this, values, "formants", "Keep Formants", { 0.0f, 1.0f, 1.0f }, 1.0f,
                          [] (float v) { return v >= 0.5f ? juce::String ("On") : juce::String ("Off"); });

    for (auto& n : voiceNotes)
        n = 0.0f;
}

HarmonyPlugin::~HarmonyPlugin()
{
    notifyListenersOfDeletion();
    detachParams (*this);
}

void HarmonyPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)   { restoreParams (*this, v); }

double HarmonyPlugin::getLatencySeconds()
{
    return shifters[0] != nullptr ? shifters[0]->latency() / sampleRate : 0.0625;
}

void HarmonyPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;

    for (auto& s : shifters)
        s = std::make_unique<Shifter> (sampleRate);

    latencySamples = shifters[0]->latency();
    const int maxBlock = juce::jmax (info.blockSizeSamples, 8192);
    dryLine.assign ((size_t) latencySamples + 1, 0.0f);
    mono.assign ((size_t) maxBlock, 0.0f);

    for (auto& v : voiceOut)
        v.assign ((size_t) maxBlock, 0.0f);

    scratch.assign ((size_t) analysisSize, 0.0f);
    detector.prepare (analysisSize);
    reset();
}

void HarmonyPlugin::reset()
{
    for (auto& s : shifters)
        if (s != nullptr)
            s->stretch.reset();

    std::fill (dryLine.begin(), dryLine.end(), 0.0f);
    analysis.fill (0.0f);
    dryPos = analysisPos = hopCounter = unvoicedHops = 0;
    targetShift[0] = targetShift[1] = shift[0] = shift[1] = 0.0f;
}

bool HarmonyPlugin::inScale (int midi) const
{
    return PitchCorrectPlugin::isInScale (midi, juce::roundToInt (key->getCurrentValue()), juce::roundToInt (scale->getCurrentValue()));
}

int HarmonyPlugin::scaleNoteAt (int note, int steps) const
{
    const int dir = steps > 0 ? 1 : -1;

    for (int n = note, left = std::abs (steps); n > 0 && n < 127;)
    {
        n += dir;

        if (inScale (n) && --left == 0)
            return n;
    }

    return note;
}

void HarmonyPlugin::analyse()
{
    for (int i = 0; i < analysisSize; ++i)
        scratch[(size_t) i] = analysis[(size_t) ((analysisPos + i) % analysisSize)];

    const float hz = detector.detect (scratch.data(), analysisSize, sampleRate, 60.0f, 1500.0f, 0.15f);

    if (hz <= 0.0f)
    {
        if (++unvoicedHops > 16)
        {
            sungNote = 0.0f;
            voiceNotes[0] = voiceNotes[1] = 0.0f;
        }

        return;   // keep the last harmony through short gaps
    }

    unvoicedHops = 0;
    const float sung = 69.0f + 12.0f * std::log2 (hz / 440.0f);
    sungNote = sung;

    // The scale note being sung, then the harmony notes that many scale steps away.
    int nearest = -1;

    for (int n = (int) std::round (sung) - 6; n <= (int) std::round (sung) + 6; ++n)
        if (inScale (n) && (nearest < 0 || std::abs ((float) n - sung) < std::abs ((float) nearest - sung)))
            nearest = n;

    if (nearest < 0)
        return;

    for (int v = 0; v < 2; ++v)
    {
        const int steps = juce::roundToInt ((v == 0 ? voice1 : voice2)->getCurrentValue());
        const int target = steps == 0 ? nearest : scaleNoteAt (nearest, steps);

        // The harmony lands in tune even when the lead is a little off.
        targetShift[v] = (float) target - sung;
        voiceNotes[(size_t) v] = steps == 0 ? 0.0f : (float) target;
    }
}

void HarmonyPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || shifters[0] == nullptr)
        return;

    auto& buffer = *fc.destBuffer;
    const int chans = juce::jmin (2, buffer.getNumChannels());

    if (chans == 0)
        return;

    const int hop = juce::jmax (64, (int) (sampleRate / 200.0));
    const float glide = 1.0f - std::exp (-1.0f / (0.03f * (float) sampleRate));   // ~30 ms between notes
    const bool keepFormants = formants->getCurrentValue() >= 0.5f;
    const float levels[2] = { level1->getCurrentValue() / 100.0f, level2->getCurrentValue() / 100.0f };
    const bool on[2] = { juce::roundToInt (voice1->getCurrentValue()) != 0, juce::roundToInt (voice2->getCurrentValue()) != 0 };
    const float dry = dryLevel->getCurrentValue() / 100.0f;

    for (auto& s : shifters)
        s->stretch.setFormantFactor (1.0f, keepFormants);

    for (int done = 0; done < fc.bufferNumSamples;)
    {
        const int len = juce::jmin (fc.bufferNumSamples - done, hop - hopCounter, (int) mono.size());
        const int start = fc.bufferStartSample + done;

        for (int i = 0; i < len; ++i)
        {
            float x = buffer.getSample (0, start + i);
            if (chans > 1) x = 0.5f * (x + buffer.getSample (1, start + i));
            mono[(size_t) i] = x;
            analysis[(size_t) analysisPos] = x;
            analysisPos = (analysisPos + 1) % analysisSize;
        }

        if ((hopCounter += len) >= hop)
        {
            hopCounter = 0;
            analyse();
        }

        for (int v = 0; v < 2; ++v)
        {
            shift[v] += (targetShift[v] - shift[v]) * (1.0f - std::pow (1.0f - glide, (float) len));
            shifters[(size_t) v]->stretch.setTransposeSemitones (shift[v]);
            const float* in[1] = { mono.data() };
            float* out[1] = { voiceOut[v].data() };
            shifters[(size_t) v]->stretch.process (in, len, out, len);
        }

        // Lead (delayed to line up with the voices) in the middle, voice 1 left of it, voice 2 right.
        for (int i = 0; i < len; ++i)
        {
            const float lead = dryLine[(size_t) dryPos];
            dryLine[(size_t) dryPos] = mono[(size_t) i];
            dryPos = (dryPos + 1) % (int) dryLine.size();

            const float a = on[0] ? voiceOut[0][(size_t) i] * levels[0] : 0.0f;
            const float b = on[1] ? voiceOut[1][(size_t) i] * levels[1] : 0.0f;

            if (chans > 1)
            {
                buffer.setSample (0, start + i, lead * dry + a * 0.8f + b * 0.45f);
                buffer.setSample (1, start + i, lead * dry + a * 0.45f + b * 0.8f);
            }
            else
            {
                buffer.setSample (0, start + i, lead * dry + 0.6f * (a + b));
            }
        }

        done += len;
    }
}

namespace
{
    class HarmonyEditor : public KnobPanel
    {
    public:
        explicit HarmonyEditor (HarmonyPlugin& p)
            : KnobPanel ("ToneMatic Harmony",
                         "Sing one line, hear harmonies that stay in key. Pick the song's key and scale, then each voice's "
                         "distance in scale steps (a 3rd above, a 4th below...). Mono vocal in, stereo out."),
              plugin (p)
        {
            keyBox.addItemList (PitchCorrectPlugin::keyNames(), 1);
            scaleBox.addItemList (PitchCorrectPlugin::scaleNames(), 1);
            keyBox.onChange = [this] { plugin.key->setParameter ((float) keyBox.getSelectedItemIndex(), juce::sendNotification); };
            scaleBox.onChange = [this] { plugin.scale->setParameter ((float) scaleBox.getSelectedItemIndex(), juce::sendNotification); };

            for (auto* c : { &keyBox, &scaleBox })
                addAndMakeVisible (c);

            for (auto* l : { &keyLabel, &scaleLabel })
            {
                l->setColour (juce::Label::textColourId, PT::textSecondary);
                addAndMakeVisible (l);
            }

            addKnob (*plugin.voice1, "VOICE 1");
            addKnob (*plugin.level1, "LEVEL 1");
            addKnob (*plugin.voice2, "VOICE 2");
            addKnob (*plugin.level2, "LEVEL 2");
            addKnob (*plugin.dryLevel, "LEAD");

            formantButton.setClickingTogglesState (true);
            formantButton.setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
            formantButton.onClick = [this] { plugin.formants->setParameter (formantButton.getToggleState() ? 1.0f : 0.0f, juce::sendNotification); };
            addAndMakeVisible (formantButton);

            setSize (560, 270);
            syncControls();
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (14).withTrimmedTop (66);
            auto row = r.removeFromTop (26);
            keyLabel.setBounds (row.removeFromLeft (34));
            keyBox.setBounds (row.removeFromLeft (70));
            row.removeFromLeft (16);
            scaleLabel.setBounds (row.removeFromLeft (44));
            scaleBox.setBounds (row.removeFromLeft (160));
            formantButton.setBounds (row.removeFromRight (120));
            r.removeFromTop (10);
            layOutKnobs (r.removeFromTop (96));
            notesArea = r.withTrimmedTop (6);
        }

        void paint (juce::Graphics& g) override
        {
            KnobPanel::paint (g);
            auto note = [] (float midi) { return midi > 0.0f ? PitchCorrectPlugin::keyNames()[juce::roundToInt (midi) % 12] + juce::String (juce::roundToInt (midi) / 12 - 1)
                                                             : juce::String ("--"); };
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText ("Lead " + note (plugin.getSungNote()) + "     Voice 1 " + note (plugin.getVoiceNote (0)) + "     Voice 2 " + note (plugin.getVoiceNote (1)),
                        notesArea, juce::Justification::centredLeft);
        }

    private:
        HarmonyPlugin& plugin;
        juce::ComboBox keyBox, scaleBox;
        juce::Label keyLabel { {}, "Key" }, scaleLabel { {}, "Scale" };
        juce::TextButton formantButton { "Keep Formants" };
        juce::Rectangle<int> notesArea;

        void syncControls()
        {
            keyBox.setSelectedItemIndex (juce::roundToInt (plugin.key->getCurrentValue()), juce::dontSendNotification);
            scaleBox.setSelectedItemIndex (juce::roundToInt (plugin.scale->getCurrentValue()), juce::dontSendNotification);
            formantButton.setToggleState (plugin.formants->getCurrentValue() >= 0.5f, juce::dontSendNotification);
        }

        void timerCallback() override
        {
            KnobPanel::timerCallback();
            syncControls();
            repaint (notesArea);
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> HarmonyPlugin::createEditor()
{
    return std::make_unique<HarmonyEditor> (*this);
}
