#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Speech to text (Cubase 15's and Studio One 7's transcription, Pro Tools'
// speech search, Logic's lyric tools): what's said or sung in an audio clip,
// word by word, by OpenAI's Whisper (whisper.cpp, on the CPU, offline). Clip
// menu > Transcribe: the words with their times, in a window -- click one to
// go there, Copy the text, add a marker per phrase, or split the clip into a
// clip per word (the gaps between left out; each clip named for its word).
// The transcript stays with the clip. The model (Whisper base, 148 MB, 99
// languages) is downloaded once into %APPDATA%/Tonematic/Models.
namespace SpeechToText
{
    struct Word
    {
        double start = 0.0, end = 0.0;   // seconds, in the session (the clip's own, for transcribe())
        juce::String text;
    };

    juce::File getModelFile();
    bool isModelInstalled();
    juce::String downloadModel (std::function<bool (double)> progress);   // blocking; "" or the error

    // 16 kHz mono in; the words out (times from the start of the audio). `progress` 0..1, false to stop.
    // `language`: "auto", "en", "de"...; the language found comes back in `detected`.
    juce::String transcribe (const std::vector<float>& audio16k, std::vector<Word>& words,
                             std::function<bool (float)> progress, const juce::String& language = "auto",
                             juce::String* detected = nullptr);

    // A clip's audio, transcribed: the words timed in the session (its offset and speed followed).
    juce::String transcribeClip (te::AudioClipBase&, std::vector<Word>& words, std::function<bool (float)> progress = {});

    // The transcript kept on the clip.
    std::vector<Word> getTranscript (const te::Clip&);
    void setTranscript (te::Clip&, const std::vector<Word>&);

    // Phrases: words joined where they're less than `gap` s apart (or until a sentence ends).
    std::vector<Word> phrasesOf (const std::vector<Word>&, double gap = 0.6);

    // One marker per phrase, named for it. One undo step; how many.
    int addMarkers (te::Edit&, const std::vector<Word>&);

    // The clip cut into a clip per word, the gaps between taken out. One undo step; how many clips.
    int splitAtWords (te::AudioClipBase&, const std::vector<Word>&);

    // Clip menu > Transcribe...: downloads the model if needed (asking first), runs in the background, shows the words.
    void transcribeAndShow (te::AudioClipBase&);
    void showTranscript (te::AudioClipBase&);

    // --batch speech: TONEMATIC_SPEECH_FILE (spoken words) transcribed, markers added, split.
    juce::String test (te::Edit&, const juce::File& speechFile);
}
