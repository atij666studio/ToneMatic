#pragma once

#include <JuceHeader.h>
#include "dsp/AudioRepair.h"

namespace te = tracktion;

// "ToneMatic Repair": de-click and de-clip as an insert (RX's De-click and
// De-clip) -- vinyl crackle, mouth clicks, digital ticks and dropouts, and
// peaks that were recorded too hot. The processing is dsp/AudioRepair.h;
// Clip > Repair Clicks and Clipping... does the same to a clip's file.
class RepairPlugin : public te::Plugin
{
public:
    explicit RepairPlugin (te::PluginCreationInfo);
    ~RepairPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Repair (de-click, de-clip)"; }

    enum Param { clickSensitivity, declip, clipLevel, output, listen, numParams };
    te::AutomatableParameter& getParam (Param p)   { return *params[(size_t) p]; }

    int getClicksRepaired() const   { return repair.clicksRepaired.load(); }
    int getClipsRepaired() const    { return repair.clipsRepaired.load(); }

    // te::Plugin
    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Repair"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override                                    { repair.reset(); }
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    double getLatencySeconds() override                      { return sampleRate > 0.0 ? repair.getLatencySamples() / sampleRate : 0.0; }
    void applyToBuffer (const te::PluginRenderContext&) override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

private:
    std::vector<std::unique_ptr<juce::CachedValue<float>>> values;
    std::vector<te::AutomatableParameter::Ptr> params;

    double sampleRate = 48000.0;
    tonematic::dsp::AudioRepair repair;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RepairPlugin)
};
