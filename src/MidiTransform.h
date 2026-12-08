#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// MIDI editor > Ops > Transform (Cubase's Logical Editor, Logic's Transform
// window, Live 12's transformations): find notes by rule -- pitch, velocity,
// length, where they fall in the beat -- and do one thing to all of them:
// select, delete, set / add / scale / randomise velocity, transpose, set or
// scale length, set their chance. With presets for the usual jobs (ghost
// notes softer, drop the tiny notes, offbeats quieter...). One undo step.
namespace MidiTransform
{
    struct Rule
    {
        int pitchMin = 0, pitchMax = 127;
        int velocityMin = 1, velocityMax = 127;
        double lengthMin = 0.0, lengthMax = 1.0e9;   // beats
        enum Position { anywhere, onTheBeat, offTheBeat, onDownbeats } position = anywhere;
        bool selectedOnly = false;

        enum Action { select, remove, setVelocity, addVelocity, scaleVelocity, randomVelocity, transpose, setLength, scaleLength, setChance } action = select;
        double amount = 0.0;   // velocity, semitones, beats, percent, +/- range for random
    };

    juce::StringArray actionNames();
    juce::StringArray presetNames();
    Rule preset (int index);

    bool matches (const te::MidiNote&, const Rule&, int beatsPerBar);

    // Applies the rule; returns the notes it found (still in the clip unless removed).
    juce::Array<te::MidiNote*> apply (te::MidiClip&, const Rule&, const juce::Array<te::MidiNote*>& selection, juce::UndoManager*);

    // The dialog; `done` gets the notes found (for the editor to select).
    void showDialog (te::MidiClip&, juce::Array<te::MidiNote*> selection, std::function<void (juce::Array<te::MidiNote*>)> done);

    // --batch transform: rules on a made-up drum part.
    juce::String test (te::MidiClip&);
}
