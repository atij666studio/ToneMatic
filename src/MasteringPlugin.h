#pragma once

#include <JuceHeader.h>
#include "dsp/MasterChain.h"

namespace te = tracktion;

// "ToneMatic Mastering": the Mastering Assistant's processor -- one plugin
// holding a whole mastering chain (see dsp/MasterChain.h, which does the
// processing and knows nothing of the engine). Every control is an ordinary
// automatable parameter, so the assistant sets them, the MX-1 panel shows
// them for fine-tuning, and sessions keep them; the match EQ's curve (from
// the assistant's analysis) is kept in the plugin's state as "matchCurve".
class MasteringPlugin : public te::Plugin
{
public:
    explicit MasteringPlugin (te::PluginCreationInfo);
    ~MasteringPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Mastering"; }

    enum Param { lowCut, low, lowMid, presence, air, matchAmount, glue, glueLow, glueMid, glueHigh, punch, width,
                 character, warmth, excite, loudness, ceiling, compare, compareGain, numParams };
    te::AutomatableParameter& getParam (Param p)   { return *params[(size_t) p]; }
    void setValue (Param, float value);             // an undoable change, like a knob move
    float getValue (Param p) const                  { return values[(size_t) p]->get(); }

    // The match EQ: dB per octave band, 31.5 Hz .. 16 kHz (undoable).
    void setMatchCurve (const std::array<float, tonematic::dsp::MasterChain::matchBands>&);
    std::array<float, tonematic::dsp::MasterChain::matchBands> getMatchCurve() const;

    // te::Plugin
    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Master"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    double getLatencySeconds() override                      { return sampleRate > 0.0 ? chain.getLatencySamples() / sampleRate : 0.0; }
    void applyToBuffer (const te::PluginRenderContext&) override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;

    // The last block's peaks in and out and the limiter's deepest gain reduction (dB; for the panel's meters).
    std::atomic<float> meterInputDb { -100.0f }, meterOutputDb { -100.0f }, meterLimiterDb { 0.0f };

private:
    std::vector<std::unique_ptr<juce::CachedValue<float>>> values;
    std::vector<te::AutomatableParameter::Ptr> params;

    double sampleRate = 48000.0;
    tonematic::dsp::MasterChain chain;
    std::array<std::atomic<float>, tonematic::dsp::MasterChain::matchBands> matchCurve {};

    void readMatchCurve();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasteringPlugin)
};
