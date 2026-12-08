#pragma once

#include <JuceHeader.h>
#include <memory>

namespace te = tracktion;

// "ToneMatic Instruments": a General MIDI sound set as one instrument
// (GarageBand's / Logic's stock pianos, strings, basses, guitars, brass,
// drum kits...). Plays any SoundFont (.sf2) with TinySoundFont; by default
// GeneralUser GS, bundled in Sounds/ next to the app. Pick a sound by family
// in its window and audition it on the on-screen keyboard. One copy of each
// SoundFont is loaded however many tracks use it.
class InstrumentPlayer : public te::Plugin
{
public:
    explicit InstrumentPlayer (te::PluginCreationInfo);
    ~InstrumentPlayer() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Instruments (piano, strings, drums...)"; }

    juce::String getName() const override                    { return "ToneMatic Instruments"; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Instr"; }
    juce::String getSelectableDescription() override         { return getName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    bool isSynth() override                                  { return true; }
    bool takesMidiInput() override                           { return true; }
    bool takesAudioInput() override                          { return false; }
    bool producesAudioWhenNoAudioInput() override            { return true; }
    int getNumOutputChannelsGivenInputs (int) override       { return 2; }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    double getTailLength() const override                    { return 5.0; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // One note of a SoundFont's first preset, played at `velocity` for
    // `seconds` (held for the first half) into `out` (stereo). Any thread.
    // Returns an error or {}.
    static juce::String renderNote (const juce::File& sf2, int note, float velocity, double seconds,
                                    double sampleRate, juce::AudioBuffer<float>& out);

    // The SoundFont shipped with ToneMatic (Sounds/GeneralUser-GS.sf2).
    static juce::File getDefaultSoundFont();

    // Loads a SoundFont (message thread); empty = the default. Returns an error or {}.
    juce::String loadSoundFont (const juce::File&);
    juce::File getSoundFontFile() const;

    struct PresetInfo { juce::String name; int bank, program, index; };
    juce::Array<PresetInfo> getPresets() const;   // sorted by bank, program

    void choosePreset (int bank, int program);    // message thread
    int getBank() const      { return (int) state.getProperty ("bank", 0); }
    int getProgram() const   { return (int) state.getProperty ("program", 0); }
    juce::String getPresetName() const;

    // The General MIDI family a sound belongs to ("Piano", "Strings"...; bank 128 = "Drum Kits").
    static juce::String familyOf (int bank, int program);

    // The family as this instance plays it: a single-instrument SoundFont from
    // the Sound Library (a bass, an organ...) is that family whatever its numbers.
    juce::String familyFor (int bank, int program) const;
    juce::String getFamily() const   { return familyFor (getBank(), getProgram()); }

    // A Sound Library sound (or any SoundFont: family "" = General MIDI families),
    // on its first preset unless the font has this one. Returns an error or {}.
    juce::String loadSound (const juce::File&, const juce::String& family, int bank = -1, int program = -1);

    juce::MidiKeyboardState keyboardState;   // the window's keyboard plays through this
    te::AutomatableParameter::Ptr volume, transpose, tone, room;   // tone 0 (dark) .. 1 (open); room 0 (dry) .. 1

private:
    struct Font;
    std::shared_ptr<Font> font;               // the shared, loaded SoundFont
    struct tsf* synth = nullptr;              // this instance's voices (a copy sharing the font)
    juce::SpinLock synthLock;
    double sampleRate = 48000.0;
    juce::MidiBuffer events;
    juce::AudioBuffer<float> scratch;
    juce::CachedValue<float> volumeValue, transposeValue, toneValue, roomValue;
    float toneState[2] {};    // the tone control's low-pass, per channel
    juce::Reverb reverb;
    int soundingAs[128] {};   // the key each held note was started on (transpose can change while it's held)

    void applyPresetToSynth();
    void replaceSynth (std::shared_ptr<Font>);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InstrumentPlayer)
};
