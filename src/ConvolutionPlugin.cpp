#include "ConvolutionPlugin.h"
#include "ParamKnob.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

const char* ConvolutionPlugin::xmlTypeName = "tonematicConvolution";

namespace
{
    const juce::Identifier impulseFileProp ("impulseFile");

    struct ParamInfo { const char* id; const char* name; float min, max, def; const char* unit; };

    const ParamInfo paramInfo[] =
    {
        { "mix",      "Mix",       0.0f, 100.0f,    30.0f, "%" },
        { "predelay", "Pre-delay", 0.0f, 200.0f,    10.0f, "ms" },
        { "lowCut",   "Low Cut",  20.0f, 1000.0f,  120.0f, "Hz" },
        { "highCut",  "High Cut", 1000.0f, 20000.0f, 12000.0f, "Hz" },
        { "decay",    "Decay (built-in space)", 0.3f, 8.0f, 2.2f, "s" },
        { "output",   "Output",  -24.0f, 12.0f,      0.0f, "dB" },
    };

    juce::String formatValue (const ParamInfo& p, float v)
    {
        juce::String unit (p.unit);

        if (unit == "Hz") return v >= 1000.0f ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz";
        if (unit == "dB") return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
        if (unit == "s")  return juce::String (v, 1) + " s";
        return juce::String (juce::roundToInt (v)) + " " + unit;
    }

    // The built-in space: decaying, slightly darkening stereo noise with a
    // few early reflections -- smooth enough for vocals and drums alike.
    juce::AudioBuffer<float> makeSpace (double rate, float decaySeconds)
    {
        const int length = (int) (rate * juce::jlimit (0.3, 8.0, (double) decaySeconds * 1.2));
        juce::AudioBuffer<float> ir (2, length);
        juce::Random random (0x70e3a71c);
        const double k = std::log (1000.0) / (decaySeconds * rate); // -60 dB at `decay`

        for (int ch = 0; ch < 2; ++ch)
        {
            auto* w = ir.getWritePointer (ch);
            float lp = 0.0f;

            for (int i = 0; i < length; ++i)
            {
                // The tail darkens as it decays.
                const float smoothing = juce::jlimit (0.05f, 0.9f, (float) i / (float) length * 0.85f + 0.05f);
                lp += (random.nextFloat() * 2.0f - 1.0f - lp) * (1.0f - smoothing);
                w[i] = lp * (float) std::exp (-k * i);
            }

            // Early reflections.
            for (auto [ms, gain] : { std::pair { 7.0, 0.5 }, { 13.0, 0.35 }, { 21.0, 0.3 }, { 34.0, 0.22 }, { 47.0, 0.16 } })
            {
                const int at = (int) (rate * (ms + ch * 1.7) / 1000.0);

                if (at < length)
                    w[at] += (float) gain * (ch == 0 ? 1.0f : -1.0f);
            }
        }

        return ir;
    }
}

ConvolutionPlugin::ConvolutionPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();

    for (auto& p : paramInfo)
    {
        auto value = std::make_unique<juce::CachedValue<float>>();
        value->referTo (state, juce::Identifier (p.id), um, p.def);

        const ParamInfo* ip = &p;
        auto param = addParam (p.id, p.name, { p.min, p.max },
                               [ip] (float v) { return formatValue (*ip, v); },
                               [] (const juce::String& s) { return s.retainCharacters ("-.0123456789").getFloatValue(); });
        param->attachToCurrentValue (*value);
        values.push_back (std::move (value));
        params.push_back (param);
    }
}

ConvolutionPlugin::~ConvolutionPlugin()
{
    cancelPendingUpdate();
    notifyListenersOfDeletion();

    for (auto& p : params)
        p->detachFromCurrentValue();
}

void ConvolutionPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (size_t i = 0; i < values.size(); ++i)
        if (v.hasProperty (paramInfo[i].id))
            *values[i] = (float) v[paramInfo[i].id];

    if (v.hasProperty (impulseFileProp))
        state.setProperty (impulseFileProp, v[impulseFileProp], nullptr);

    loadImpulse();
}

void ConvolutionPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    maxBlock = juce::jmax (512, info.blockSizeSamples);

    const juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) maxBlock, 2 };

    // Load the IR *before* prepare(): prepare() then finishes loading it, so
    // it's in place from the first block (a load after prepare() happens on
    // a background thread -- an offline bounce would be done before it).
    lastLow = lastHigh = loadedDecay = -1.0f;
    prepared = true;
    loadImpulse();
    convolution.prepare (spec);
    irPending = false;

    delay.setMaximumDelayInSamples ((int) (sampleRate * 0.25));
    delay.prepare (spec);

    for (auto* f : { &low[0], &low[1], &high[0], &high[1] })
        f->prepare ({ sampleRate, (juce::uint32) maxBlock, 1 });

    wet.setSize (2, maxBlock);
    updateFilters();
}

void ConvolutionPlugin::reset()
{
    convolution.reset();
    delay.reset();

    for (auto* f : { &low[0], &low[1], &high[0], &high[1] })
        f->reset();
}

juce::File ConvolutionPlugin::getImpulseFile() const
{
    auto path = state[impulseFileProp].toString();
    return path.isNotEmpty() ? juce::File (path) : juce::File();
}

void ConvolutionPlugin::setImpulseFile (const juce::File& file)
{
    state.setProperty (impulseFileProp, file == juce::File() ? juce::var() : juce::var (file.getFullPathName()), getUndoManager());
    loadedDecay = -1.0f;
    loadImpulse();
}

void ConvolutionPlugin::loadImpulse()
{
    if (! prepared)
        return;

    irPending = true;

    auto file = getImpulseFile();

    if (file.existsAsFile())
    {
        convolution.loadImpulseResponse (file, juce::dsp::Convolution::Stereo::yes, juce::dsp::Convolution::Trim::yes, 0,
                                         juce::dsp::Convolution::Normalise::yes);
        impulseDescription = file.getFileNameWithoutExtension();
        loadedDecay = -2.0f; // a file, not the built-in space
        return;
    }

    const float decaySeconds = params[decay]->getCurrentValue();
    impulseDescription = file != juce::File() ? "Missing: " + file.getFileName() + " (using the built-in space)" : juce::String ("Built-in space");
    convolution.loadImpulseResponse (makeSpace (sampleRate, decaySeconds), sampleRate, juce::dsp::Convolution::Stereo::yes,
                                     juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::yes);
    loadedDecay = decaySeconds;
}

void ConvolutionPlugin::updateFilters()
{
    const float l = params[lowCut]->getCurrentValue(), h = params[highCut]->getCurrentValue();

    if (l == lastLow && h == lastHigh)
        return;

    lastLow = l;
    lastHigh = h;

    for (int ch = 0; ch < 2; ++ch)
    {
        // (Array coefficients: no allocation on the audio thread.)
        *low[ch].coefficients = juce::dsp::IIR::ArrayCoefficients<float>::makeHighPass (sampleRate, l, 0.7071f);
        *high[ch].coefficients = juce::dsp::IIR::ArrayCoefficients<float>::makeLowPass (sampleRate, juce::jmin (h, (float) sampleRate * 0.45f), 0.7071f);
    }
}

void ConvolutionPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || ! prepared)
        return;

    juce::ScopedNoDenormals noDenormals;
    updateFilters();

    // The built-in space follows the Decay control (rebuilt off the audio
    // thread's critical path: Convolution loads asynchronously).
    if (loadedDecay >= 0.0f && std::abs (params[decay]->getCurrentValue() - loadedDecay) > 0.05f)
    {
        loadedDecay = params[decay]->getCurrentValue();
        triggerAsyncUpdate();
    }

    // The impulse response loads on a background thread. Live, the first
    // moments just play dry; an offline render (bounce, export) runs far
    // faster than real time and would finish before it arrives -- so there,
    // wait for it (feeding silence, which is when a loaded IR is swapped in).
    if (fc.isRendering && irPending.load())
    {
        for (int tries = 0; tries < 400; ++tries)
        {
            // Processing is when a loaded IR gets swapped in.
            wet.clear();
            wet.setSample (0, 0, 1.0f);
            wet.setSample (1, 0, 1.0f);
            juce::dsp::AudioBlock<float> probe (wet);
            convolution.process (juce::dsp::ProcessContextReplacing<float> (probe));

            // (Until then the engine holds a 1-sample pass-through IR.)
            if (convolution.getCurrentIRSize() > 1)
                break;

            juce::Thread::sleep (5);
        }

        irPending = false;
        convolution.reset();
    }

    auto& buffer = *fc.destBuffer;
    const int channels = buffer.getNumChannels();
    const float wetGain = params[mix]->getCurrentValue() / 100.0f;

    // JUCE normalises an IR to an energy of 0.125 (-18 dB): make that back
    // up, so the reverb sits at about the dry level at the same mix.
    constexpr float irMakeup = 8.0f;
    const float outGain = juce::Decibels::decibelsToGain (params[output]->getCurrentValue());
    delay.setDelay ((float) (params[predelay]->getCurrentValue() / 1000.0 * sampleRate));

    for (int done = 0; done < fc.bufferNumSamples;)
    {
        const int n = juce::jmin (fc.bufferNumSamples - done, wet.getNumSamples());
        const int start = fc.bufferStartSample + done;

        for (int ch = 0; ch < 2; ++ch)
            wet.copyFrom (ch, 0, buffer, juce::jmin (ch, channels - 1), start, n);

        juce::dsp::AudioBlock<float> block (wet.getArrayOfWritePointers(), 2, (size_t) n);
        juce::dsp::ProcessContextReplacing<float> context (block);
        delay.process (context);
        convolution.process (context);

        for (int ch = 0; ch < 2; ++ch)
        {
            auto single = block.getSingleChannelBlock ((size_t) ch);
            juce::dsp::ProcessContextReplacing<float> c (single);
            low[ch].process (c);
            high[ch].process (c);
        }

        for (int ch = 0; ch < juce::jmin (channels, 2); ++ch)
        {
            auto* out = buffer.getWritePointer (ch, start);
            auto* w = wet.getReadPointer (ch);

            for (int i = 0; i < n; ++i)
                out[i] = (out[i] * (1.0f - wetGain) + w[i] * irMakeup * wetGain) * outGain;
        }

        done += n;
    }

    te::sanitiseValues (buffer, fc.bufferStartSample, fc.bufferNumSamples, 3.0f);
}

//==============================================================================
namespace
{
    class ConvolutionEditor : public te::Plugin::EditorComponent,
                              private juce::Timer
    {
    public:
        explicit ConvolutionEditor (ConvolutionPlugin& p) : plugin (p)
        {
            addAndMakeVisible (loadButton);
            addAndMakeVisible (builtInButton);
            addAndMakeVisible (irLabel);
            irLabel.setColour (juce::Label::textColourId, PT::textPrimary);
            irLabel.setFont (juce::FontOptions (14.0f, juce::Font::bold));

            loadButton.onClick = [this]
            {
                chooser = std::make_shared<juce::FileChooser> ("Load an impulse response", plugin.getImpulseFile(), "*.wav;*.aif;*.aiff;*.flac");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                      [sp = juce::Component::SafePointer<ConvolutionEditor> (this)] (const juce::FileChooser& fc)
                {
                    if (sp != nullptr && fc.getResult().existsAsFile())
                        sp->plugin.setImpulseFile (fc.getResult());
                });
            };
            builtInButton.onClick = [this] { plugin.setImpulseFile ({}); };

            const auto accent = HardwareStyle::accentFor ("Reverb");
            HardwareStyle::styleButton (loadButton, accent);
            HardwareStyle::styleButton (builtInButton, accent);
            irLabel.setColour (juce::Label::textColourId, juce::Colour (0xffb9bcc2));
            irLabel.setFont (juce::FontOptions (12.5f));

            for (int i = 0; i < ConvolutionPlugin::numParams; ++i)
            {
                auto& param = plugin.getParam ((ConvolutionPlugin::Param) i);
                addAndMakeVisible (knobs.add (new ParamKnob (param, param.getParameterName().upToFirstOccurrenceOf (" (", false, false), accent)));
            }

            knobs[ConvolutionPlugin::predelay]->setSkewFromMidPoint (40.0);
            knobs[ConvolutionPlugin::lowCut]->setSkewFromMidPoint (150.0);
            knobs[ConvolutionPlugin::highCut]->setSkewFromMidPoint (6000.0);

            setSize (600, 230);
            startTimerHz (10);
        }

        bool allowWindowResizing() override                            { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawPanel (g, getLocalBounds(), "Convolution", "ToneMatic  /  Reverb", HardwareStyle::accentFor ("Reverb"));
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20, 10).withTrimmedTop (HardwareStyle::panelHeaderHeight);
            auto top = r.removeFromTop (26);
            builtInButton.setBounds (top.removeFromRight (90));
            top.removeFromRight (6);
            loadButton.setBounds (top.removeFromRight (130));
            irLabel.setBounds (top);
            r.removeFromTop (8);

            const int w = r.getWidth() / knobs.size();

            for (auto* k : knobs)
                k->setBounds (r.removeFromLeft (w));
        }

    private:
        ConvolutionPlugin& plugin;
        juce::TextButton loadButton { "Load Impulse..." }, builtInButton { "Built-in" };
        juce::Label irLabel;
        juce::OwnedArray<ParamKnob> knobs;
        std::shared_ptr<juce::FileChooser> chooser;

        void timerCallback() override
        {
            irLabel.setText ("IR: " + plugin.getImpulseDescription(), juce::dontSendNotification);

            for (auto* k : knobs)   // follow automation / undo
                k->refresh();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> ConvolutionPlugin::createEditor()
{
    return std::make_unique<ConvolutionEditor> (*this);
}
