#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// PT's polarity (Ø) button and Time Adjuster, Logic's Gain plugin "Phase
// Invert", Reaper's track Ø and playback offset: flip a track's polarity and
// slide it in time by up to +-100 ms -- lining up two mics on one source (kick
// in / out, snare top / bottom, a DI and its amp). Earlier than zero works too:
// the plugin reports the advance as latency, and delay compensation plays the
// track that much early. A hidden plugin just before the fader (so it works on
// instrument tracks too), made when first needed; its controls are on the
// mixer strip's I/O section and the track's menu.
namespace TrackAlign
{
    constexpr float maxMs = 100.0f;

    class Plugin : public te::Plugin
    {
    public:
        explicit Plugin (te::PluginCreationInfo);
        ~Plugin() override;

        static inline const char* xmlTypeName = "tonematicTrackAlign";
        static const char* getPluginName()   { return "Polarity / Delay"; }
        juce::String getName() const override                    { return getPluginName(); }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Align"; }
        juce::String getSelectableDescription() override         { return getPluginName(); }
        juce::String getVendor() override                        { return "ToneMatic"; }
        int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
        double getLatencySeconds() override                      { return juce::jmax (0.0f, -delayMs.get()) / 1000.0; }
        double getTailLength() const override                    { return juce::jmax (0.0f, delayMs.get()) / 1000.0; }
        bool canBeAddedToClip() override                         { return false; }
        BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }

        void initialise (const te::PluginInitialisationInfo&) override;
        void deinitialise() override {}
        void reset() override;
        void applyToBuffer (const te::PluginRenderContext&) override;

        juce::CachedValue<bool> invert;
        juce::CachedValue<float> delayMs;   // + later, - earlier

    private:
        static constexpr int maxChannels = 16;
        juce::AudioBuffer<float> line;      // a delay line per channel
        int writePos = 0;
        double sampleRate = 48000.0;
        std::atomic<bool> invertNow { false };
        std::atomic<int> delaySamples { 0 };

        void update();
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Plugin)
    };

    Plugin* find (te::Track&);
    bool isInverted (te::Track&);
    float getDelayMs (te::Track&);

    // Each one undoable (its own step unless `ownUndoStep` is false: part of the
    // caller's); the graph is rebuilt so delay compensation follows.
    void setInverted (te::Track&, bool, bool ownUndoStep = true);
    void setDelayMs (te::Track&, float ms, bool ownUndoStep = true);

    // "Track Delay..." -- type a time in ms (or samples with "smp").
    void showDelayDialog (te::Track&, std::function<void()> onChanged = {});

    // For buttons: "+1.25 ms", "0 ms".
    juce::String describeDelay (float ms);
}
