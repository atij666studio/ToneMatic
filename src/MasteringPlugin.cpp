#include "MasteringPlugin.h"

const char* MasteringPlugin::xmlTypeName = "tonematicMastering";

namespace
{
    using Chain = tonematic::dsp::MasterChain;

    struct ParamInfo
    {
        const char* id;
        const char* name;
        float min, max, defaultValue;
        const char* unit; // "dB", "Hz", "%", "x" (0..1 shown as %), "sw" (switch), "char" (a character's name)
    };

    // (Order here is the Param enum's; ids are what sessions keep.)
    const ParamInfo paramInfo[] =
    {
        { "lowCut",      "Low Cut",           10.0f,  60.0f,  20.0f, "Hz" },
        { "low",         "Low (100 Hz)",      -6.0f,   6.0f,   0.0f, "dB" },
        { "lowMid",      "Low-Mid (300 Hz)",  -6.0f,   6.0f,   0.0f, "dB" },
        { "presence",    "Presence (3 kHz)",  -6.0f,   6.0f,   0.0f, "dB" },
        { "air",         "Air (12 kHz)",      -6.0f,   6.0f,   0.0f, "dB" },
        { "matchAmount", "Match EQ",           0.0f,   1.0f,   1.0f, "x" },
        { "glue",        "Glue",               0.0f,   1.0f,   0.0f, "x" },
        { "glueLow",     "Glue Low",           0.0f,   2.0f,   1.0f, "x" },
        { "glueMid",     "Glue Mid",           0.0f,   2.0f,   1.0f, "x" },
        { "glueHigh",    "Glue High",          0.0f,   2.0f,   1.0f, "x" },
        { "punch",       "Punch",              0.0f,   1.0f,   0.0f, "x" },
        { "width",       "Stereo Width",      50.0f, 150.0f, 100.0f, "%" },
        { "character",   "Character",          0.0f,   3.0f,   1.0f, "char" },
        { "warmth",      "Warmth",             0.0f,   1.0f,   0.0f, "x" },
        { "excite",      "Excite",             0.0f,   1.0f,   0.0f, "x" },
        { "loudness",    "Loudness",         -12.0f,  24.0f,   0.0f, "dB" },
        { "ceiling",     "Ceiling",           -3.0f,   0.0f,  -1.0f, "dB" },
        { "compare",     "Compare (original)", 0.0f,   1.0f,   0.0f, "sw" },
        { "compareGain", "Compare Level",    -24.0f,  24.0f,   0.0f, "dB" },
    };

    static_assert (std::size (paramInfo) == MasteringPlugin::numParams);

    const juce::Identifier matchCurveId ("matchCurve");

    juce::String formatValue (const ParamInfo& p, float v)
    {
        juce::String unit (p.unit);

        if (unit == "dB")   return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
        if (unit == "Hz")   return juce::String (juce::roundToInt (v)) + " Hz";
        if (unit == "%")    return juce::String (juce::roundToInt (v)) + " %";
        if (unit == "x")    return juce::String (juce::roundToInt (v * 100.0f)) + " %";
        if (unit == "char") return Chain::characterNames[juce::jlimit (0, 3, juce::roundToInt (v))];
        return v >= 0.5f ? "On" : "Off";
    }

    float parseValue (const ParamInfo& p, const juce::String& s)
    {
        if (juce::String (p.unit) == "char")
            for (int i = 0; i < 4; ++i)
                if (s.trim().equalsIgnoreCase (Chain::characterNames[i]))
                    return (float) i;

        const auto v = s.retainCharacters ("-+.0123456789").getFloatValue();
        return juce::String (p.unit) == "x" ? v / 100.0f : v;
    }
}

MasteringPlugin::MasteringPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();

    for (auto& p : paramInfo)
    {
        auto value = std::make_unique<juce::CachedValue<float>>();
        value->referTo (state, juce::Identifier (p.id), um, p.defaultValue);

        const ParamInfo* infoPtr = &p;
        auto param = addParam (p.id, p.name, { p.min, p.max },
                               [infoPtr] (float v) { return formatValue (*infoPtr, v); },
                               [infoPtr] (const juce::String& s) { return parseValue (*infoPtr, s); });
        param->attachToCurrentValue (*value);

        values.push_back (std::move (value));
        params.push_back (param);
    }

    readMatchCurve();
}

MasteringPlugin::~MasteringPlugin()
{
    notifyListenersOfDeletion();

    for (auto& p : params)
        p->detachFromCurrentValue();
}

void MasteringPlugin::setValue (Param p, float value)
{
    auto& info = paramInfo[(size_t) p];
    params[(size_t) p]->setParameter (juce::jlimit (info.min, info.max, value), juce::sendNotification);
}

void MasteringPlugin::setMatchCurve (const std::array<float, Chain::matchBands>& curve)
{
    juce::StringArray s;

    for (auto v : curve)
        s.add (juce::String (v, 2));

    state.setProperty (matchCurveId, s.joinIntoString (","), getUndoManager());
}

std::array<float, Chain::matchBands> MasteringPlugin::getMatchCurve() const
{
    std::array<float, Chain::matchBands> curve {};

    for (size_t i = 0; i < curve.size(); ++i)
        curve[i] = matchCurve[i].load();

    return curve;
}

void MasteringPlugin::readMatchCurve()
{
    auto parts = juce::StringArray::fromTokens (state[matchCurveId].toString(), ",", {});

    for (int i = 0; i < Chain::matchBands; ++i)
        matchCurve[(size_t) i] = i < parts.size() ? juce::jlimit (-6.0f, 6.0f, parts[i].getFloatValue()) : 0.0f;
}

void MasteringPlugin::valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id)
{
    if (v == state && id == matchCurveId)
        readMatchCurve();

    Plugin::valueTreePropertyChanged (v, id);
}

void MasteringPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (size_t i = 0; i < values.size(); ++i)
        if (v.hasProperty (paramInfo[i].id))
            *values[i] = (float) v[paramInfo[i].id];

    if (v.hasProperty (matchCurveId))
        state.setProperty (matchCurveId, v[matchCurveId], nullptr);
}

void MasteringPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    chain.prepare (sampleRate);
}

void MasteringPlugin::reset()
{
    chain.reset();
}

void MasteringPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& buffer = *fc.destBuffer;
    const int channels = buffer.getNumChannels();

    if (channels == 0)
        return;

    auto v = [this] (Param p) { return params[(size_t) p]->getCurrentValue(); };

    Chain::Settings s;
    s.lowCutHz = v (lowCut);
    s.tone[0] = v (low);  s.tone[1] = v (lowMid);  s.tone[2] = v (presence);  s.tone[3] = v (air);

    for (size_t i = 0; i < matchCurve.size(); ++i)
        s.match[i] = matchCurve[i].load();

    s.matchAmount = v (matchAmount);
    s.glue = v (glue);
    s.glueBand[0] = v (glueLow);  s.glueBand[1] = v (glueMid);  s.glueBand[2] = v (glueHigh);
    s.punch = v (punch);
    s.widthPercent = v (width);
    s.character = (Chain::Character) juce::jlimit (0, 3, juce::roundToInt (v (character)));
    s.warmth = v (warmth);
    s.excite = v (excite);
    s.loudnessDb = v (loudness);
    s.ceilingDb = v (ceiling);
    s.compare = v (compare) >= 0.5f;
    s.compareGainDb = v (compareGain);

    chain.process (buffer.getWritePointer (0, fc.bufferStartSample),
                   channels > 1 ? buffer.getWritePointer (1, fc.bufferStartSample) : nullptr,
                   fc.bufferNumSamples, s);

    te::sanitiseValues (buffer, fc.bufferStartSample, fc.bufferNumSamples, 3.0f);
    meterInputDb = chain.inputDb;
    meterOutputDb = chain.outputDb;
    meterLimiterDb = chain.limiterDb;
}
