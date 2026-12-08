#include "ConsolePlugin.h"

const char* ConsolePlugin::xmlTypeName = "tonematicConsole";

const ConsolePlugin::Control ConsolePlugin::controls[ConsolePlugin::numControls] =
{
    { "trim",       "Trim",          -20.0f,    20.0f,     0.0f, "dB" },
    { "hpf",        "High-Pass",      20.0f,   500.0f,    20.0f, "Hz" },   // 20 = off
    { "lpf",        "Low-Pass",     2000.0f, 20000.0f, 20000.0f, "Hz" },   // 20k = off
    { "hfGain",     "HF Gain",       -15.0f,    15.0f,     0.0f, "dB" },
    { "hfFreq",     "HF Freq",      1500.0f, 16000.0f,  8000.0f, "Hz" },
    { "hmGain",     "HMF Gain",      -15.0f,    15.0f,     0.0f, "dB" },
    { "hmFreq",     "HMF Freq",      500.0f,  8000.0f,  2500.0f, "Hz" },
    { "lmGain",     "LMF Gain",      -15.0f,    15.0f,     0.0f, "dB" },
    { "lmFreq",     "LMF Freq",       80.0f,  1500.0f,   400.0f, "Hz" },
    { "lfGain",     "LF Gain",       -15.0f,    15.0f,     0.0f, "dB" },
    { "lfFreq",     "LF Freq",        30.0f,   400.0f,   100.0f, "Hz" },
    { "eqIn",       "EQ In",           0.0f,     1.0f,     1.0f, "" },
    { "compThresh", "Comp Threshold", -40.0f,    0.0f,     0.0f, "dB" },
    { "compMakeup", "Comp Makeup",     0.0f,    20.0f,     0.0f, "dB" },
    { "compMode",   "Comp Mode",       0.0f,     2.0f,     1.0f, "" },    // leveler, compressor, limiter
    { "compIn",     "Comp In",         0.0f,     1.0f,     0.0f, "" },
};

ConsolePlugin::ConsolePlugin (te::PluginCreationInfo info) : te::Plugin (info)
{
    auto* um = getUndoManager();

    for (int i = 0; i < numControls; ++i)
    {
        auto& c = controls[i];
        juce::NormalisableRange<float> range (c.min, c.max);

        if (juce::String (c.unit) == "Hz")   // frequencies sweep logarithmically, as on a console
            range.setSkewForCentre (std::sqrt (c.min * c.max));

        if (i == eqIn || i == compIn || i == compMode)
            range.interval = 1.0f;

        values[(size_t) i] = std::make_unique<juce::CachedValue<float>>();
        values[(size_t) i]->referTo (state, juce::Identifier (c.id), um, c.defaultValue);
        params[(size_t) i] = addParam (c.id, c.name, range,
                                       [unit = juce::String (c.unit), i] (float v)
                                       {
                                           if (i == compMode)    return juce::String (v < 0.5f ? "Leveler" : v < 1.5f ? "Compressor" : "Limiter");
                                           if (i == eqIn || i == compIn)   return juce::String (v >= 0.5f ? "In" : "Out");
                                           if (unit == "Hz")     return v >= 1000.0f ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz";
                                           return juce::String (v, 1) + " " + unit;
                                       },
                                       [] (const juce::String& s) { return s.getFloatValue(); });
        params[(size_t) i]->attachToCurrentValue (*values[(size_t) i]);
    }
}

ConsolePlugin::~ConsolePlugin()
{
    notifyListenersOfDeletion();

    for (auto* p : getAutomatableParameters())
        p->detachFromCurrentValue();
}

void ConsolePlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (int i = 0; i < numControls; ++i)
        if (v.hasProperty (controls[i].id))
            values[(size_t) i]->setValue ((float) v[controls[i].id], nullptr);
}

void ConsolePlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    envelope = 0.0f;
    needsCoefficients = true;

    for (auto& ch : filters)
        for (auto& f : ch)
            f.reset();
}

void ConsolePlugin::updateCoefficients()
{
    // (Array coefficients: this runs on the audio thread, and assigning them
    // reuses each filter's storage instead of allocating.)
    using C = juce::dsp::IIR::ArrayCoefficients<float>;
    const auto nyquistSafe = [this] (float f) { return juce::jmin (f, (float) sampleRate * 0.45f); };
    const bool eq = getValue (eqIn) >= 0.5f;

    std::array<std::array<float, 6>, numBands> c;
    c[0] = C::makeHighPass (sampleRate, nyquistSafe (getValue (hpf)), 0.707f);
    c[1] = C::makeLowPass (sampleRate, nyquistSafe (getValue (lpf)), 0.707f);
    c[2] = C::makeHighShelf (sampleRate, nyquistSafe (getValue (hfFreq)), 0.707f, juce::Decibels::decibelsToGain (getValue (hfGain)));
    c[3] = C::makePeakFilter (sampleRate, nyquistSafe (getValue (hmFreq)), 0.9f, juce::Decibels::decibelsToGain (getValue (hmGain)));
    c[4] = C::makePeakFilter (sampleRate, nyquistSafe (getValue (lmFreq)), 0.9f, juce::Decibels::decibelsToGain (getValue (lmGain)));
    c[5] = C::makeLowShelf (sampleRate, nyquistSafe (getValue (lfFreq)), 0.707f, juce::Decibels::decibelsToGain (getValue (lfGain)));

    bandActive[0] = getValue (hpf) > 20.5f;
    bandActive[1] = getValue (lpf) < 19900.0f;
    bandActive[2] = eq && std::abs (getValue (hfGain)) > 0.05f;
    bandActive[3] = eq && std::abs (getValue (hmGain)) > 0.05f;
    bandActive[4] = eq && std::abs (getValue (lmGain)) > 0.05f;
    bandActive[5] = eq && std::abs (getValue (lfGain)) > 0.05f;

    for (auto& ch : filters)
        for (int b = 0; b < numBands; ++b)
            *ch[(size_t) b].coefficients = c[(size_t) b];
}

void ConsolePlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    // Settings changed (or first block): new filter coefficients.
    std::array<float, numControls> now {};

    for (int i = 0; i < numControls; ++i)
        now[(size_t) i] = getValue ((Index) i);

    if (needsCoefficients || now != lastSettings)
    {
        const bool first = needsCoefficients;
        lastSettings = now;
        needsCoefficients = false;
        updateCoefficients();

        // The filters start first-order: their state grows to the new
        // (second) order only on a reset -- otherwise processing overruns it.
        if (first)
            for (auto& ch : filters)
                for (auto& f : ch)
                    f.reset();
    }

    auto& buffer = *fc.destBuffer;
    const int start = fc.bufferStartSample, n = fc.bufferNumSamples;
    const int channels = juce::jmin (2, buffer.getNumChannels());

    if (std::abs (now[trim]) > 0.01f)
        buffer.applyGain (start, n, juce::Decibels::decibelsToGain (now[trim]));

    for (int ch = 0; ch < channels; ++ch)
    {
        auto* d = buffer.getWritePointer (ch, start);

        for (int b = 0; b < numBands; ++b)
            if (bandActive[(size_t) b])
                for (int i = 0; i < n; ++i)
                    d[i] = filters[(size_t) ch][(size_t) b].processSample (d[i]);
    }

    // The compressor: a peak detector on both channels, a soft knee, and the
    // mode's ratio and timing (Mixbus-style leveler / compressor / limiter).
    if (now[compIn] < 0.5f || now[compThreshold] >= -0.05f)
    {
        gainReductionDb = 0.0f;

        if (now[compIn] >= 0.5f && now[compMakeup] > 0.01f)
            buffer.applyGain (start, n, juce::Decibels::decibelsToGain (now[compMakeup]));

        return;
    }

    const int mode = juce::roundToInt (now[compMode]);
    const float ratio = mode == 0 ? 2.0f : mode == 1 ? 4.0f : 20.0f;
    const float attackMs = mode == 0 ? 30.0f : mode == 1 ? 8.0f : 0.05f;   // the limiter catches the hit itself
    const float releaseMs = mode == 0 ? 600.0f : mode == 1 ? 150.0f : 60.0f;
    const float attack = std::exp (-1.0f / (0.001f * attackMs * (float) sampleRate));
    const float release = std::exp (-1.0f / (0.001f * releaseMs * (float) sampleRate));
    const float threshold = now[compThreshold], knee = 6.0f;
    const float makeup = juce::Decibels::decibelsToGain (now[compMakeup]);
    float maxReduction = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        float peak = 0.0f;

        for (int ch = 0; ch < channels; ++ch)
            peak = juce::jmax (peak, std::abs (buffer.getSample (ch, start + i)));

        envelope = peak > envelope ? attack * envelope + (1.0f - attack) * peak
                                   : release * envelope + (1.0f - release) * peak;

        const float levelDb = juce::Decibels::gainToDecibels (envelope, -100.0f);
        const float over = levelDb - threshold;
        float reduction = 0.0f;

        if (over > knee * 0.5f)
            reduction = over * (1.0f - 1.0f / ratio);
        else if (over > -knee * 0.5f)
            reduction = (1.0f - 1.0f / ratio) * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);

        maxReduction = juce::jmax (maxReduction, reduction);
        const float gain = juce::Decibels::decibelsToGain (-reduction) * makeup;

        for (int ch = 0; ch < channels; ++ch)
            buffer.setSample (ch, start + i, buffer.getSample (ch, start + i) * gain);
    }

    gainReductionDb = maxReduction;
}

ConsolePlugin* ConsolePlugin::get (te::Track& track, bool create)
{
    for (auto* p : track.pluginList)
        if (auto* c = dynamic_cast<ConsolePlugin*> (p))
            return c;

    if (! create)
        return nullptr;

    auto plugin = track.edit.getPluginCache().createNewPlugin (xmlTypeName, {});

    if (plugin == nullptr)
        return nullptr;

    // First in the chain -- after an instrument, which makes the sound it works on.
    int index = 0;

    for (int i = 0; i < track.pluginList.size(); ++i)
        if (track.pluginList[i]->isSynth())
            index = i + 1;

    track.pluginList.insertPlugin (plugin, index, nullptr);
    return dynamic_cast<ConsolePlugin*> (plugin.get());
}
