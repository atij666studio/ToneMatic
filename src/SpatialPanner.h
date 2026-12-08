#pragma once

#include <JuceHeader.h>
#include <array>

namespace te = tracktion;

// "ToneMatic 3D Panner": places a track anywhere around the listener for
// headphone (binaural) mixes -- Logic's 3D object panner, for stereo out.
// Each input channel is a source at its own position (a stereo track's two
// spread by Width); per ear, the source is heard with:
//   - the time difference between the ears (Woodworth's head model: up to
//     ~0.66 ms at the side),
//   - the head's shadow on the far ear (a low-pass falling with the angle,
//     and up to 4.4 dB quieter),
//   - a duller top end from behind (the outer ears face forward) and a
//     brighter one from above,
//   - distance: level (1/r from 1 m) and air absorption.
// Not Dolby Atmos (no beds, objects or ADM files) -- an immersive panner
// that renders to the stereo mix.
class SpatialPanner : public te::Plugin
{
public:
    explicit SpatialPanner (te::PluginCreationInfo);
    ~SpatialPanner() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic 3D Panner (binaural)"; }

    juce::String getName() const override                    { return "ToneMatic 3D Panner"; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "3D Pan"; }
    juce::String getSelectableDescription() override         { return getName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    te::AutomatableParameter::Ptr azimuth, elevation, distance, width;

    // One source rendered to the two ears (for the self-test too).
    struct Ear
    {
        std::array<float, 512> ring {};
        int pos = 0;
        float shadow = 0.0f, back = 0.0f, air = 0.0f, top = 0.0f;   // filter states
        float delay = 0.0f, gain = 1.0f, shadowCoeff = 0.0f;        // smoothed
    };

    struct Source { Ear ears[2]; };

    // Renders `in` (one channel) at a position into left / right (added).
    static void renderSource (Source&, const float* in, float* left, float* right, int n, double rate,
                              float azimuthDegrees, float elevationDegrees, float distanceMetres);

    juce::String test();   // --batch spatial

private:
    juce::CachedValue<float> azimuthValue, elevationValue, distanceValue, widthValue;
    Source sources[2];
    double sampleRate = 48000.0;
    juce::AudioBuffer<float> scratch;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpatialPanner)
};
