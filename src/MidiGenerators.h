#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// MIDI generators (Live 12's Rhythm / Seed / Shape / Stacks / Arpeggiate,
// Bitwig's note generators, FL's riff machine): ideas written into a MIDI
// clip, in the song's key and following the Chord track --
//  - Melody: a motif (1 or 2 bars) that comes back varied, mostly stepwise
//    or leaping as you like, chord tones on the strong beats, the last note
//    home;
//  - Rhythm: a Euclidean pattern on one note (k hits spread over n steps);
//  - Drum Groove: kick, snare and hats from Euclidean patterns, ghost notes
//    as dense as you like;
//  - Chords: a progression in the key, a chord a bar, onto the Chord track
//    and played as voiced chords;
//  - Arpeggio: the chords under the clip broken up, up / down / up-down /
//    random, in 8ths or 16ths.
// MIDI clip menu > Generate. Each Generate is one undo step; New Idea tries
// another seed with the same choices.
namespace MidiGenerators
{
    enum class Kind { melody, rhythm, drums, chords, arpeggio };
    juce::StringArray kindNames();

    struct Settings
    {
        Kind kind = Kind::melody;
        int seed = 1;
        float density = 0.5f;      // how many notes
        float smoothness = 0.7f;   // melody: steps rather than leaps
        int lowNote = 60, highNote = 79;
        int stepsPerBeat = 4;      // 4: 16ths, 2: 8ths
        int pulses = 5, steps = 16, rotation = 0, note = 36;   // rhythm
        int motifBars = 2;
        int arpPattern = 0;        // 0 up, 1 down, 2 up-down, 3 random
    };

    // Positions (0..steps-1) of k hits spread evenly over n steps, rotated.
    std::vector<int> euclid (int pulses, int steps, int rotation);

    // Replaces the clip's notes. One undo step; how many notes.
    int generate (te::MidiClip&, const Settings&);

    void showDialog (te::MidiClip&);

    // --batch generators: each kind on an 8-bar clip, checked against the key and chords.
    juce::String test (te::Edit&);
}
