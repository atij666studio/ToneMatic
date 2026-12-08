#pragma once

#include <JuceHeader.h>
#include "MonoTap.h"

namespace te = tracktion;

// "ToneMatic Analyzer": a spectrum analyser to insert on any track or bus
// (Logic's Channel EQ analyser, Reaper's ReaEQ display, PT's spectrum meter).
// Audio passes through untouched; its window shows the spectrum 20 Hz -
// 20 kHz on a log scale (4096-point FFT, smoothed), with a peak-hold line
// that falls slowly. Click the window to reset the hold.
class AnalyzerPlugin : public te::Plugin
{
public:
    explicit AnalyzerPlugin (te::PluginCreationInfo);
    ~AnalyzerPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Analyzer"; }

    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Analyzer"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo& info) override   { sampleRate = info.sampleRate; }
    void deinitialise() override {}
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;

    // The latest mono audio, oldest first (for the editor's FFT).
    static constexpr int ringSize = MonoTap::size;
    void copyLatest (float* dest, int numSamples) const   { tap.copyLatest (dest, numSamples); }
    double getSampleRate() const noexcept   { return sampleRate; }

    // Test hook (--batch analyzer): audio in without playback.
    void pushForTest (const float* mono, int numSamples, double rate)
    {
        sampleRate = rate;
        tap.push (mono, numSamples);
    }

private:
    MonoTap tap;
    double sampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalyzerPlugin)
};
