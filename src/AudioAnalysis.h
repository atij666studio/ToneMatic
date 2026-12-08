#pragma once

#include <JuceHeader.h>
#include "SongKey.h"

namespace te = tracktion;

// Listening to audio for its harmony (Logic's chord detection from audio,
// Studio One's and Cubase's key and chord detection, Ableton's and Bitwig's
// sample key tags): a chromagram -- how much of each of the 12 notes sounds,
// a tenth of a second at a time, with the bass apart -- gives an audio clip's
// or a sample's key (Krumhansl-Schmuckler, as for MIDI) and the chords it
// plays (each bar or beat named like a MIDI part's, onto the Chord track).
// Clip menu > Analyze; the media browser names a sample's key.
namespace AudioAnalysis
{
    struct Frame
    {
        double time = 0.0;                  // seconds: in the source file, or the session for a clip's
        std::array<float, 12> chroma {};    // 80 Hz - 5 kHz, the loudest note 1
        std::array<float, 12> bass {};      // 40 - 260 Hz, unnormalised
        float energy = 0.0f;
    };

    // The chromagram of a stretch of a file (seconds of the source). `progress` 0..1, false to stop.
    std::vector<Frame> chromaFrames (juce::AudioFormatReader&, double startSeconds, double lengthSeconds,
                                     std::function<bool (float)> progress = {});

    struct KeyResult
    {
        SongKey::Key key;
        double confidence = 0.0;   // the profile's correlation, 0..1
        juce::String describe() const;
    };

    KeyResult keyOf (const std::vector<Frame>&);
    KeyResult keyOfFile (te::Engine&, const juce::File&, double maxSeconds = 180.0);

    // A clip's frames, timed in the session (its offset and speed followed; loops not).
    std::vector<Frame> clipFrames (te::AudioClipBase&);
    KeyResult keyOfClip (te::AudioClipBase&);

    // Names the chords over the clip, one per `stepBeats` (a bar when 0;
    // repeats merged), onto the Chord track there. One undo step; how many it wrote.
    int detectChords (te::AudioClipBase&, double stepBeats = 0.0);

    // Clip menu: "Analyze" (Detect Key..., Detect Chords to the Chord Track).
    void addMenuItems (juce::PopupMenu&, te::AudioClipBase&, std::function<void (const juce::String&)> status);

    // --batch analysis: made-up chord progressions with bass, in C major and A minor.
    juce::String test (te::Edit&, const juce::File& folder);
}
