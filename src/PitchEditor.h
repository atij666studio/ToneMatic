#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// ToneMatic's graphical pitch editor (Melodyne's / Logic's Flex Pitch idea):
// an audio clip's singing shown as note blobs on a piano roll, each with the
// pitch line it was sung with. Drag a note up or down (it snaps to semitones;
// Alt drags freely), double-click to put it in tune, or correct them all;
// Flatten straightens vibrato and drift toward each note's centre; snapping
// can follow a key and scale; Ctrl+click splits a note, M merges notes; Space
// plays the clip with the edits (rendered ahead in the background). Apply
// renders the clip's audio with those changes (Signalsmith Stretch, formants
// kept) into a new file in the session's Audio folder and points the clip at
// it -- one undo step; the original file stays where it was.
namespace PitchEditor
{
    void open (te::WaveAudioClip&);
    void closeAll();

    // For checking without a window (ToneMatic --pitch-test): analyses the
    // clip, draws the note view to a PNG, corrects every note to the nearest
    // semitone and renders. Returns a report (notes found, or the error).
    juce::String correctAllForTest (te::WaveAudioClip&, const juce::File& png);

    // --batch pitch-timing: lengthens the second note by 0.2 s and checks that
    // what follows plays 0.2 s later, unchanged, and the note keeps its pitch.
    juce::String timingTest (const juce::File& audio, double lengthSeconds);
}
