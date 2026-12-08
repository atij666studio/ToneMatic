#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// "ToneMatic Convolution": an impulse-response reverb (Logic's Space
// Designer, Reaper's ReaVerb). Load any WAV/AIFF impulse response -- a hall,
// a room, a cabinet -- or use the built-in one, a smooth synthetic space
// whose length is the Decay control. Then pre-delay, low and high cut on
// the reverb, dry/wet mix and output. JUCE's zero-latency partitioned
// convolution does the work; the IR's file path is kept in the session.
class ConvolutionPlugin : public te::Plugin,
                          private juce::AsyncUpdater
{
public:
    explicit ConvolutionPlugin (te::PluginCreationInfo);
    ~ConvolutionPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Convolution"; }

    enum Param { mix, predelay, lowCut, highCut, decay, output, numParams };
    te::AutomatableParameter& getParam (Param p)   { return *params[(size_t) p]; }

    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Convolve"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    double getTailLength() const override                    { return 8.0; }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // The impulse response: a file, or empty for the built-in space.
    void setImpulseFile (const juce::File&);
    juce::File getImpulseFile() const;
    juce::String getImpulseDescription() const   { return impulseDescription; }

private:
    std::vector<std::unique_ptr<juce::CachedValue<float>>> values;
    std::vector<te::AutomatableParameter::Ptr> params;

    juce::dsp::Convolution convolution;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> delay { 48000 };
    juce::dsp::IIR::Filter<float> low[2], high[2];
    juce::AudioBuffer<float> wet;
    double sampleRate = 48000.0;
    int maxBlock = 512;
    float lastLow = -1.0f, lastHigh = -1.0f, loadedDecay = -1.0f;
    bool prepared = false;
    std::atomic<bool> irPending { false }; // a new IR is on its way (offline renders wait for it)
    juce::String impulseDescription = "Built-in space";

    void loadImpulse();
    void handleAsyncUpdate() override   { loadImpulse(); }
    void updateFilters();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConvolutionPlugin)
};
