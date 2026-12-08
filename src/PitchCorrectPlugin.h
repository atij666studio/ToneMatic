#pragma once

#include <JuceHeader.h>
#include <array>
#include <memory>
#include "PitchDetect.h"

namespace te = tracktion;

// "ToneMatic Tune": automatic pitch correction (Auto-Tune, Logic's Pitch
// Correction, Waves Tune Real-Time). A YIN detector follows the input's pitch;
// each note is pulled to the nearest note of the chosen key and scale, at the
// retune speed (0 ms = the hard, robotic effect; 50-150 ms = natural), and
// shifted with Signalsmith Stretch, formants kept so voices don't chipmunk.
// The window draws the detected pitch against the corrected one.
// With MIDI notes on the same track (a melody part), those notes are the
// targets instead of the scale: sing to the MIDI, land on it exactly.
class PitchCorrectPlugin : public te::Plugin
{
public:
    explicit PitchCorrectPlugin (te::PluginCreationInfo);
    ~PitchCorrectPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Tune (Pitch Correction)"; }

    juce::String getName() const override                    { return "ToneMatic Tune"; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Tune"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override;
    void reset() override;
    double getLatencySeconds() override;
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return juce::jmin (numInputs, 2); }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    bool takesMidiInput() override                           { return true; }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    static const juce::StringArray& keyNames();
    static const juce::StringArray& scaleNames();
    bool isInScale (int midiNote) const;
    bool isFollowingMidi() const noexcept   { return midiNote.load() >= 0; }
    static bool isInScale (int midiNote, int key, int scale);   // shared with ToneMatic Harmony

    te::AutomatableParameter::Ptr key, scale, speed, amount, formants;

    // Pitch history for the editor, one entry per analysis hop (~5 ms):
    // detected and corrected pitch as MIDI note numbers, 0 = unvoiced.
    static constexpr int historySize = 600;
    struct HistoryPoint { float detected = 0.0f, corrected = 0.0f; };
    HistoryPoint getHistory (int age) const;   // 0 = newest
    int getHistoryWritePos() const noexcept     { return historyPos.load(); }

private:
    juce::CachedValue<float> keyValue, scaleValue, speedValue, amountValue, formantsValue;

    struct Shifter;
    std::unique_ptr<Shifter> shifter;
    double sampleRate = 48000.0;

    // Mono analysis input (newest at analysisPos - 1).
    static constexpr int analysisSize = 2048;
    std::array<float, analysisSize> analysis {};
    int analysisPos = 0, hopCounter = 0;
    std::vector<float> scratch;
    PitchDetector detector;

    float shiftSemis = 0.0f;        // what's being applied now
    float targetShift = 0.0f;       // where it's gliding to
    int heldNote = -1;              // the scale note currently aimed at
    int unvoicedHops = 0;
    std::atomic<int> midiNote { -1 };   // the MIDI target held now, -1 = none (use the scale)

    std::array<std::atomic<float>, historySize> historyDetected {}, historyCorrected {};
    std::atomic<int> historyPos { 0 };

    void analyse();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PitchCorrectPlugin)
};
