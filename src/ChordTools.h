#pragma once

#include <JuceHeader.h>
#include "SongKey.h"

namespace te = tracktion;

// Chords from single notes (Logic's Chord Trigger, Live's Chord, Cubase's and
// Studio One's chord pads):
//
//  - "ToneMatic Chord Trigger" (MIDI FX): each note played (or in a clip)
//    becomes a chord -- the chord of that note in the song's key, or a fixed
//    type (major, minor, 7th, sus...), with inversion, spread, octave and an
//    optional strum.
//  - Chord Pads (Window > Chord Pads): the key's chords as pads -- triads on
//    one row, sevenths on the next. Click (or press 1-7, Shift for the
//    sevenths) to hear one on the selected track's instrument; with Write on,
//    each pad also goes into the Chord track at the playhead and the
//    playhead moves on a bar, so a progression gets written as you try it.
namespace ChordTools
{
    // The chord on a note: in the key (the scale's chord on that note, nearest in-key note
    // if it isn't in the key) or a fixed type from fixedTypes() (index).
    juce::Array<int> chordFor (int note, int type, const SongKey::Key&, int inversion, int spread);

    const juce::StringArray& typeNames();   // "In key (triads)", "In key (7ths)", "Major", ...

    // A name for pitches whose lowest is the root ("Am7").
    juce::String nameOf (const juce::Array<int>& pitches, int& rootOut, juce::String& qualityOut);

    class TriggerPlugin : public te::Plugin, private juce::Timer
    {
    public:
        explicit TriggerPlugin (te::PluginCreationInfo);
        ~TriggerPlugin() override;

        static const char* xmlTypeName;
        static const char* getPluginName()   { return "ToneMatic Chord Trigger (MIDI FX)"; }

        juce::String getName() const override                    { return "Chord Trigger"; }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Chords"; }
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
        void restorePluginStateFromValueTree (const juce::ValueTree&) override;

        // The work on one block (times in seconds from its start).
        void process (te::MidiMessageArray&, double blockSeconds);

        te::AutomatableParameter::Ptr type, inversion, spread, octave, strum;
        std::atomic<int> keyRoot { -1 }, keyScale { 0 };   // the song key, refreshed on the message thread

    private:
        juce::OwnedArray<juce::CachedValue<float>> values;
        double sampleRate = 48000.0;
        static constexpr int maxChordNotes = 6;
        std::array<std::array<int, maxChordNotes>, 16 * 128> playing;   // (channel, key) -> the notes it started
        std::vector<juce::MidiMessage> pending, waiting;                 // strummed notes still to come
        te::MidiMessageArray out;

        void timerCallback() override;
    };

    class PadsWindow : public juce::DocumentWindow
    {
    public:
        PadsWindow (te::Edit&, std::function<te::AudioTrack*()> targetTrack);
        void closeButtonPressed() override   { setVisible (false); }
    };

    // --batch chords: the trigger on a note in and out of the key, fixed types, strum; pads' chords and names.
    juce::String test();
}
