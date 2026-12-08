#include "RepairPlugin.h"

const char* RepairPlugin::xmlTypeName = "tonematicRepair";

namespace
{
    struct ParamInfo
    {
        const char* id;
        const char* name;
        float min, max, defaultValue;
    };

    // (Order here is the Param enum's; ids are what sessions keep.)
    const ParamInfo paramInfo[] =
    {
        { "clickSensitivity", "De-click",      0.0f, 100.0f,  50.0f },
        { "declip",           "De-clip",       0.0f,   1.0f,   1.0f },
        { "clipLevel",        "Clip Level",  -12.0f,   0.0f,   0.0f },
        { "output",           "Output",      -12.0f,   6.0f,   0.0f },
        { "listen",           "Listen to Removed", 0.0f, 1.0f, 0.0f },
    };

    static_assert (std::size (paramInfo) == RepairPlugin::numParams);

    juce::String formatValue (int index, float v)
    {
        switch (index)
        {
            case RepairPlugin::clickSensitivity: return v <= 0.0f ? juce::String ("Off") : juce::String (juce::roundToInt (v));
            case RepairPlugin::clipLevel:        return v >= -0.01f ? juce::String ("Auto") : juce::String (v, 1) + " dB";
            case RepairPlugin::output:           return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
            default:                             return v >= 0.5f ? "On" : "Off";
        }
    }

    float parseValue (int index, const juce::String& s)
    {
        const auto t = s.trim();

        if (t.equalsIgnoreCase ("on"))    return 1.0f;
        if (t.equalsIgnoreCase ("off"))   return 0.0f;
        if (t.equalsIgnoreCase ("auto"))  return index == RepairPlugin::clipLevel ? 0.0f : 1.0f;
        return t.retainCharacters ("-+.0123456789").getFloatValue();
    }
}

RepairPlugin::RepairPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();

    for (int i = 0; i < numParams; ++i)
    {
        auto& p = paramInfo[i];
        auto value = std::make_unique<juce::CachedValue<float>>();
        value->referTo (state, juce::Identifier (p.id), um, p.defaultValue);

        auto param = addParam (p.id, p.name, { p.min, p.max },
                               [i] (float v) { return formatValue (i, v); },
                               [i] (const juce::String& s) { return parseValue (i, s); });
        param->attachToCurrentValue (*value);

        values.push_back (std::move (value));
        params.push_back (param);
    }
}

RepairPlugin::~RepairPlugin()
{
    notifyListenersOfDeletion();

    for (auto& p : params)
        p->detachFromCurrentValue();
}

void RepairPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (size_t i = 0; i < values.size(); ++i)
        if (v.hasProperty (paramInfo[i].id))
            *values[i] = (float) v[paramInfo[i].id];
}

void RepairPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    repair.prepare (sampleRate, 2);
}

void RepairPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& buffer = *fc.destBuffer;
    const int channels = juce::jmin (2, buffer.getNumChannels());

    if (channels == 0)
        return;

    auto v = [this] (Param p) { return params[(size_t) p]->getCurrentValue(); };

    tonematic::dsp::AudioRepair::Settings s;
    s.clickSensitivity = v (clickSensitivity);
    s.declip = v (declip) >= 0.5f;
    s.clipLevelDb = v (clipLevel);
    s.outputDb = v (output);
    s.listenToRemoved = v (listen) >= 0.5f;

    float* pointers[2] = { buffer.getWritePointer (0, fc.bufferStartSample),
                           channels > 1 ? buffer.getWritePointer (1, fc.bufferStartSample) : nullptr };
    repair.process (pointers, channels, fc.bufferNumSamples, s);
    te::sanitiseValues (buffer, fc.bufferStartSample, fc.bufferNumSamples, 3.0f);
}
