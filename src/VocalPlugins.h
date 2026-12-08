#pragma once

#include <JuceHeader.h>
#include <array>
#include <memory>
#include "PitchDetect.h"

namespace te = tracktion;

// ToneMatic's vocal effects besides Tune (PitchCorrectPlugin):
//
// "ToneMatic Doubler": automatic double tracking (ADT) -- two copies of the
// voice, each slightly late and drifting a few cents, spread left and right,
// so one take sounds like two. Plain delay lines; no latency.
//
// "ToneMatic Harmony": up to two harmony voices that follow the singer in key
// (a third above, a fifth below...): the sung note is found as in Tune, each
// voice is that many steps up or down the chosen scale and is shifted there
// with Signalsmith Stretch. The dry voice is delayed to match (~62 ms latency,
// compensated).

//==============================================================================
class DoublerPlugin : public te::Plugin
{
public:
    explicit DoublerPlugin (te::PluginCreationInfo);
    ~DoublerPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Doubler (vocal ADT)"; }

    juce::String getName() const override                    { return "ToneMatic Doubler"; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Double"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    te::AutomatableParameter::Ptr mix, detune, delay, width;

private:
    juce::OwnedArray<juce::CachedValue<float>> values;
    std::vector<float> line;        // mono input history
    int writePos = 0;
    double sampleRate = 48000.0, phase[2] {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DoublerPlugin)
};

//==============================================================================
class HarmonyPlugin : public te::Plugin
{
public:
    explicit HarmonyPlugin (te::PluginCreationInfo);
    ~HarmonyPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Harmony (in-key vocal harmonies)"; }

    juce::String getName() const override                    { return "ToneMatic Harmony"; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Harmony"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    double getLatencySeconds() override;
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // Scale steps for a voice: -7..+7, 0 = off. "+2" = a third above in the scale.
    static juce::String intervalName (int steps, bool chromatic);
    float getVoiceNote (int voice) const   { return voiceNotes[(size_t) voice].load(); }   // MIDI, 0 = silent
    float getSungNote() const              { return sungNote.load(); }

    te::AutomatableParameter::Ptr key, scale, voice1, voice2, level1, level2, dryLevel, formants;

private:
    juce::OwnedArray<juce::CachedValue<float>> values;

    struct Shifter;
    std::array<std::unique_ptr<Shifter>, 2> shifters;
    double sampleRate = 48000.0;
    int latencySamples = 0;

    static constexpr int analysisSize = 2048;
    std::array<float, analysisSize> analysis {};
    int analysisPos = 0, hopCounter = 0, unvoicedHops = 0;
    std::vector<float> scratch, dryLine, mono, voiceOut[2];
    int dryPos = 0;
    PitchDetector detector;
    float targetShift[2] {}, shift[2] {};
    std::array<std::atomic<float>, 2> voiceNotes {};
    std::atomic<float> sungNote { 0.0f };

    void analyse();
    int scaleNoteAt (int nearIndexNote, int steps) const;
    bool inScale (int midi) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HarmonyPlugin)
};
