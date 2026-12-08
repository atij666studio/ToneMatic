#pragma once

#include <JuceHeader.h>
#include <array>
#include <memory>

namespace te = tracktion;

// "ToneMatic Sampler": Logic's Quick Sampler / Reaper's ReaSamplOmatic, and
// an SFZ player. Drop a WAV/AIFF/FLAC/MP3 on it and play it across the
// keyboard: root note (detected from the sample's pitch when it has one),
// tune, start point, loop or one-shot, reverse, ADSR, a resonant low-pass and
// velocity. Or drop an .sfz: a multi-sampled instrument, each sample ("zone")
// on its own keys and velocities, with its loops, round robins and random
// layers. Samples are read into memory once; up to 32 voices.
class SamplerPlayer : public te::Plugin
{
public:
    explicit SamplerPlayer (te::PluginCreationInfo);
    ~SamplerPlayer() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Sampler"; }

    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Sampler"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    bool isSynth() override                                  { return true; }
    bool takesMidiInput() override                           { return true; }
    bool takesAudioInput() override                          { return false; }
    bool producesAudioWhenNoAudioInput() override            { return true; }
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    double getTailLength() const override                    { return 10.0; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // Loads a sound file or an .sfz (message thread). For a single sound, sets
    // the root note from its pitch when one is clear. Returns an error, or {}.
    juce::String loadFile (const juce::File&, bool detectRoot = true);
    juce::File getFile() const;

    // One sample and where it plays.
    struct Zone
    {
        std::shared_ptr<const juce::AudioBuffer<float>> audio;
        double rate = 44100.0;
        std::vector<float> peaks;      // max |sample| per 512 frames
        juce::String name;
        int loKey = 0, hiKey = 127;
        int centre = -1;               // the key it plays at its own pitch; -1 = the Root knob
        int loVel = 0, hiVel = 127;
        float gainDb = 0.0f, tuneCents = 0.0f, pan = 0.0f;   // pan -1..1
        int loopStart = -1, loopEnd = -1;   // frames, from the .sfz (-1 = none)
        bool loops = false, oneShot = false;
        int seqLength = 1, seqPosition = 1;  // round robin
        float loRand = 0.0f, hiRand = 1.0f;  // random layers

        int length() const   { return audio != nullptr ? audio->getNumSamples() : 0; }
    };

    // What's loaded: one zone for a sound file, many for an .sfz.
    struct Sample
    {
        std::vector<Zone> zones;
        juce::File file;
        bool multi = false;
        juce::String detectedRoot;     // a single sound's pitch, "C3" etc., or empty
    };

    std::shared_ptr<const Sample> getSample() const;

    // Where each sounding voice is, as a fraction of its zone (-1 = idle),
    // and the zone played last (the one the window shows).
    static constexpr int maxVoices = 32;
    float getVoicePosition (int voice) const   { return voicePositions[(size_t) voice].load(); }
    int getVoiceZone (int voice) const         { return voiceZones[(size_t) voice].load(); }
    int getShownZone() const                   { return shownZone.load(); }

    te::AutomatableParameter::Ptr root, tune, fine, gain, velocity,
                                  attack, decay, sustain, release,
                                  start, loopOn, loopStart, loopEnd, oneShot, reverse,
                                  cutoff, resonance;

private:
    struct Voice;
    std::vector<std::unique_ptr<Voice>> voices;
    std::array<std::atomic<float>, maxVoices> voicePositions;
    std::array<std::atomic<int>, maxVoices> voiceZones;
    std::atomic<int> shownZone { 0 };
    const Sample* playing = nullptr;       // what the voices were started from
    int roundRobin[128] {};
    juce::Random random;

    std::shared_ptr<const Sample> sample;
    juce::SpinLock sampleLock;
    double outputRate = 48000.0;

    juce::OwnedArray<juce::CachedValue<float>> values;

    te::AutomatableParameter::Ptr makeParam (const juce::String& id, const juce::String& name, juce::NormalisableRange<float>,
                                             float defaultValue, std::function<juce::String (float)> toText);
    void startNote (const Sample&, int note, float velocity);
    void stopNote (int note);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SamplerPlayer)
};
