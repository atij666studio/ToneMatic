#pragma once

#include <JuceHeader.h>
#include "MonoTap.h"

namespace te = tracktion;

// "ToneMatic Tuner": a chromatic tuner to insert on any track (PT's Tuner,
// Logic's Tuner). Audio passes through untouched (or is muted while tuning,
// a switch); its window shows the note, octave, cents off and frequency,
// with a needle, from a YIN pitch detector over the latest audio. The
// reference pitch (A4) is adjustable, 430-450 Hz.
class TunerPlugin : public te::Plugin
{
public:
    explicit TunerPlugin (te::PluginCreationInfo);
    ~TunerPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Tuner"; }

    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Tuner"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    float getReference() const   { return referenceValue.get(); }
    te::AutomatableParameter::Ptr reference, mute;

    // The latest mono audio, oldest first (for the editor's detector).
    static constexpr int ringSize = MonoTap::size;
    void copyLatest (float* dest, int numSamples) const   { tap.copyLatest (dest, numSamples); }
    double getSampleRate() const noexcept   { return sampleRate; }

private:
    juce::CachedValue<float> referenceValue, muteValue;
    MonoTap tap;
    double sampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TunerPlugin)
};
