#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The console channel built into every track, Harrison Mixbus style ("a knob
// per function" on the mixer strip): input trim, high- and low-pass
// filters, a 4-band EQ (high shelf, two sweepable mids, low shelf) and a
// compressor (leveler / compressor / limiter) with gain-reduction metering.
// It sits first in the track's chain (after an instrument), isn't listed as
// an insert, and costs nothing while every control is at its neutral
// setting. Every control is an ordinary parameter: automatable, MIDI
// learnable, saved with the session.
class ConsolePlugin : public te::Plugin
{
public:
    explicit ConsolePlugin (te::PluginCreationInfo);
    ~ConsolePlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "Console Channel"; }

    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Console"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    bool canBeAddedToClip() override                         { return false; }
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void applyToBuffer (const te::PluginRenderContext&) override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // The track's console channel, made (first in its chain, after an
    // instrument) if it has none yet when create is true.
    static ConsolePlugin* get (te::Track&, bool create);

    struct Control
    {
        const char* id; const char* name; float min, max, defaultValue; const char* unit;
    };

    // In strip order. Frequencies are Hz, gains dB.
    enum Index { trim, hpf, lpf, hfGain, hfFreq, hmGain, hmFreq, lmGain, lmFreq, lfGain, lfFreq, eqIn,
                 compThreshold, compMakeup, compMode, compIn, numControls };
    static const Control controls[numControls];

    te::AutomatableParameter* getParameter (Index i) const   { return params[(size_t) i]; }
    float getValue (Index i) const                           { return values[(size_t) i]->get(); }

    float getGainReductionDb() const noexcept   { return gainReductionDb.load(); }   // for the strip's meter

private:
    std::array<te::AutomatableParameter*, numControls> params {};
    std::array<std::unique_ptr<juce::CachedValue<float>>, numControls> values;

    double sampleRate = 48000.0;
    std::array<float, numControls> lastSettings {};
    bool needsCoefficients = true;

    using Filter = juce::dsp::IIR::Filter<float>;
    static constexpr int numBands = 6;   // hpf, lpf, hf, hm, lm, lf
    std::array<std::array<Filter, numBands>, 2> filters;
    std::array<bool, numBands> bandActive {};

    float envelope = 0.0f;
    std::atomic<float> gainReductionDb { 0.0f };

    void updateCoefficients();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConsolePlugin)
};
