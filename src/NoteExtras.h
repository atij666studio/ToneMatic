#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Two things a note can carry besides pitch, time and velocity:
//
//  - Chance (Cubase 14's note probability, Live's, Bitwig's): 0-100 %. A note
//    under 100 % plays only that often -- decided afresh on every pass, so a
//    looped hi-hat part varies each time round. Marked for playback with an
//    unused controller (CC 119) just before the note; a hidden MIDI FX at the
//    head of the track rolls the dice and takes the marks out again.
//
//  - Articulation (Cubase's expression maps, Logic's articulation sets, Studio
//    One's sound variations): legato, staccato, pizzicato... from the track's
//    articulation set -- each sends a keyswitch note, a controller value or a
//    program change just before the note, so orchestral libraries switch
//    sound per note.
//
// Both are edited in the MIDI editor's bottom lane (Note Chance, Articulation).
namespace NoteExtras
{
    constexpr int chanceController = 119;   // (undefined in the MIDI spec)

    float getChance (const te::MidiNote&);                       // 0..1, 1 when unset
    void setChance (te::MidiNote&, float, juce::UndoManager*);

    struct Articulation
    {
        juce::String name;
        enum Kind { keyswitch, controller, program } kind = keyswitch;
        int number = 24;   // the keyswitch note, the CC number or the program
        int value = 127;   // the CC value
    };

    juce::Array<Articulation> getArticulations (const te::Track&);
    void setArticulations (te::Track&, const juce::Array<Articulation>&);
    int getArticulation (const te::MidiNote&);                   // index into the set, -1 none
    void setArticulation (te::MidiNote&, int, juce::UndoManager*);

    // Ready-made sets: name -> articulations.
    juce::StringArray presetNames();
    juce::Array<Articulation> preset (const juce::String&);

    // The playback sequence with the chance marks and articulation switches added
    // (AtijEngineBehaviour::createPlaybackMidiSequence).
    juce::MidiMessageSequence decorate (const te::MidiList&, te::MidiClip&, te::MidiList::TimeBase, bool mpe, juce::MidiMessageSequence);

    // The track's hidden chance player, made when the first note gets a chance under 100 %.
    void ensureChancePlayer (te::Track&);

    class ChancePlugin : public te::Plugin
    {
    public:
        explicit ChancePlugin (te::PluginCreationInfo info) : Plugin (info) {}
        ~ChancePlugin() override   { notifyListenersOfDeletion(); }

        static inline const char* xmlTypeName = "tonematicNoteChance";
        static const char* getPluginName()   { return "Note Chance"; }
        juce::String getName() const override                    { return getPluginName(); }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Chance"; }
        juce::String getSelectableDescription() override         { return getPluginName(); }
        juce::String getVendor() override                        { return "ToneMatic"; }
        bool takesMidiInput() override                           { return true; }
        bool takesAudioInput() override                          { return true; }
        bool producesAudioWhenNoAudioInput() override            { return false; }
        int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
        BusLayout getBusses() const override                     { return BusLayout::singlePassThrough(); }
        void initialise (const te::PluginInitialisationInfo&) override   { out.reserve (512); reset(); }
        void deinitialise() override {}
        void reset() override;
        void applyToBuffer (const te::PluginRenderContext&) override;

        void process (te::MidiMessageArray&);   // (tests)
        juce::Random random;

    private:
        std::array<float, 16> nextChance {};          // per channel: the chance the next note-on was marked with (-1 none)
        std::array<bool, 16 * 128> dropped {};        // notes left out: their note-offs go too
        te::MidiMessageArray out;
    };

    bool isHiddenPlugin (te::Plugin*);

    // Track > Articulation Set...: the track's articulations, from a preset or by hand.
    void showArticulationEditor (te::Track&);
}
