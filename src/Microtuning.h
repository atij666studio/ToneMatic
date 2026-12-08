#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// "ToneMatic Microtuner" (MIDI FX; Live 12's tuning systems, Bitwig's and
// Cubase's micro-tuning): plays the track's instrument in another tuning --
// just intonation, Pythagorean, meantone, Werckmeister, quarter tones, 19
// equal, maqam Rast, or any Scala (.scl) file. Each note goes out on its own
// MIDI channel (2-16, as MPE does) with the pitch bend that puts it exactly
// in tune, so any MPE-capable or multichannel synth plays it (Surge XT,
// Vital, Pianoteq... with their MPE mode on and the bend range matched).
// The tuning is kept in the session, file and all.
namespace Microtuning
{
    struct Scale
    {
        juce::String name;
        std::vector<double> cents;   // each degree above the root, the last one the period (1200 = an octave)
    };

    // .scl text -> a scale; false if it doesn't parse.
    bool parseScala (const juce::String& text, Scale&);
    juce::StringArray presetNames();
    Scale preset (int index);

    // Where each MIDI key sounds (in 12-TET semitones, 60.0 = middle C as written),
    // the root key sounding at its own 12-TET pitch.
    std::array<double, 128> keyPitches (const Scale&, int rootKey);

    class Plugin : public te::Plugin
    {
    public:
        explicit Plugin (te::PluginCreationInfo);
        ~Plugin() override;

        static inline const char* xmlTypeName = "tonematicMicrotuner";
        static const char* getPluginName()   { return "ToneMatic Microtuner (MIDI FX)"; }

        juce::String getName() const override                    { return "Microtuner"; }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Tuning"; }
        juce::String getSelectableDescription() override         { return getPluginName(); }
        juce::String getVendor() override                        { return "ToneMatic"; }
        bool takesMidiInput() override                           { return true; }
        bool takesAudioInput() override                          { return true; }
        bool producesAudioWhenNoAudioInput() override            { return false; }
        int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
        BusLayout getBusses() const override                     { return BusLayout::singlePassThrough(); }
        void initialise (const te::PluginInitialisationInfo&) override;
        void deinitialise() override {}
        void reset() override;
        void applyToBuffer (const te::PluginRenderContext&) override;
        std::unique_ptr<EditorComponent> createEditor() override;

        void process (te::MidiMessageArray&);   // (tests)

        // The tuning, on the message thread (kept in the plugin's state).
        void setScale (const Scale&, const juce::String& sclText = {});
        Scale getScale() const;
        void setRootKey (int);
        int getRootKey() const;
        void setBendRange (int semitones);   // the synth's: 2, 12, 24 or 48 (MPE's)
        int getBendRange() const;

    private:
        juce::SpinLock lock;
        std::array<double, 128> table {};
        std::array<double, 128> live {};       // the audio thread's copy
        std::atomic<int> bendRange { 48 };
        std::array<int, 16 * 128> sounding {};  // (in channel, key) -> out channel, or 0
        int nextChannel = 2;
        te::MidiMessageArray out;

        void rebuild();
    };

    // --batch microtuning: a .scl parsed, presets' pitches, the plugin's channels and bends.
    juce::String test();
}
