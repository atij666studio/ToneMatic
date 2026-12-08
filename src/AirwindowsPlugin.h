#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

struct AirwinConsolidatedBase;

// Every Airwindows effect (third_party/airwindows) as one built-in plugin
// type. Which effect a given instance runs is stored in its state ("awName"),
// so sessions reopen with the same effect; each of its parameters (0..1, as
// in Airwindows) is an automatable parameter p0, p1, ... with the effect's
// own names and value display. The editor is ToneMatic's own themed panel.
class AirwindowsPlugin : public te::Plugin
{
public:
    explicit AirwindowsPlugin (te::PluginCreationInfo);
    ~AirwindowsPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "Airwindows"; }

    // A plugin state that creates the named effect, for
    // PluginCache::createNewPlugin (const juce::ValueTree&).
    static juce::ValueTree createState (const juce::String& effectName);

    // The registry, for menus: category -> effect names (alphabetical).
    static const std::map<std::string, std::vector<std::string>>& getEffectsByCategory();
    static juce::StringArray getCollection (const juce::String& collection); // e.g. "Recommended"
    static juce::String getDescription (const juce::String& effectName); // the one-liner
    static juce::String getDocumentation (const juce::String& effectName); // the full text, if found

    juce::String getEffectName() const         { return effectName; }
    juce::String getCategory() const;
    int getNumEffectParameters() const         { return (int) params.size(); }
    te::AutomatableParameter* getEffectParameter (int i) const { return params[(size_t) i].get(); }
    float getDefaultValue (int i) const        { return defaults[(size_t) i]; }

    // The effect's own display of parameter i's current value, e.g. "-3.50 dB".
    juce::String getDisplayText (int index);
    bool setFromText (int index, const juce::String&); // typed values, where the effect supports it

    // te::Plugin
    juce::String getName() const override                    { return effectName; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return effectName; }
    juce::String getSelectableDescription() override         { return "Airwindows " + effectName; }
    juce::String getVendor() override                        { return "Airwindows"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    // Mono stays mono (a mono clip's FX chain, say): turning it into stereo
    // here made the track treat it as stereo and play it 6 dB hotter.
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs == 1 ? 1 : 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // The output's peak over the last block (dBFS), for the panel's VU.
    std::atomic<float> meterOutputDb { -100.0f };

private:
    juce::String effectName;
    std::unique_ptr<AirwinConsolidatedBase> effect;
    std::vector<std::unique_ptr<juce::CachedValue<float>>> values;
    std::vector<te::AutomatableParameter::Ptr> params;
    std::vector<float> defaults;
    juce::AudioBuffer<float> scratchIn, scratchOut;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AirwindowsPlugin)
};
