#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Vocal Synth (Cubase 15's Omnivocal, Synthesizer V, Vocaloid -- at sketch
// quality): type the lyrics for a MIDI melody and hear it sung. MIDI clip
// menu > Sing Lyrics. Each note gets the next word, or syllable when a word
// is hyphenated ("beau-ti-ful"); "+" or "_" holds the last vowel over
// another note. Windows' own voices speak each syllable; it's then sung
// onto its note -- pitched and stretched by PSOLA (pitch-synchronous
// overlap-add, which keeps the voice's character), the consonants kept at
// speaking speed, the vowel held, with a little vibrato on longer notes,
// louder with velocity. The result goes on a new audio track under the
// MIDI one; the lyrics stay with the clip for the next go. Good for
// guide vocals and ideas, not a finished lead.
namespace VocalSynth
{
    struct Syllable
    {
        juce::String text;
        bool hold = false;   // "+" / "_": the previous vowel carried on
    };

    std::vector<Syllable> splitLyrics (const juce::String& lyrics);

    struct Options
    {
        juce::String lyrics;
        int voice = -1;              // SapiVoice::voices() index; -1 the default
        float vibratoSemitones = 0.25f;
    };

    juce::StringArray voiceNames();

    // Sings the clip's notes (the top note where they overlap) into a 44.1 kHz WAV
    // from the clip's start. "" or the error; `log` a line per note.
    juce::String render (te::MidiClip&, const Options&, const juce::File& wav, juce::StringArray* log = nullptr);

    // render() onto a new audio track under the clip's track; the new clip.
    te::Clip* singOntoTrack (te::MidiClip&, const Options&, juce::String& error);

    juce::String getLyrics (const te::Clip&);
    void showDialog (te::MidiClip&);

    // --batch vocal-synth: a melody sung, each note's pitch measured.
    juce::String test (te::Edit&);
}
