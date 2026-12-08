#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Batch File Converter (Reaper's, Cubase's and Studio One's): many audio
// files at once into another format, sample rate, bit depth or channel
// count, optionally normalized -- WAV, AIFF, FLAC, Ogg, MP3, AAC. File >
// Batch Convert Files: add files or a folder (or drop them on the list),
// choose, Convert. The new files go into a "Converted" folder beside each
// one (or a folder you pick); nothing is overwritten.
namespace BatchConvert
{
    struct Settings
    {
        juce::String format = "WAV";   // WAV, AIFF, FLAC, Ogg, MP3, AAC
        double sampleRate = 0.0;       // 0: as it is
        int bitDepth = 24;             // 16, 24, 32 (float, WAV only)
        int channels = 0;              // 0: as it is; 1 mono; 2 stereo
        float normalizeDb = 1.0f;      // the loudest peak to this (dBFS); > 0: leave the level alone
        juce::File folder;             // empty: a "Converted" folder beside each file
    };

    juce::String extensionFor (const juce::String& format);

    // One file; the written file in `written`. "" or the error.
    juce::String convert (const juce::File& source, const Settings&, juce::File* written = nullptr);

    void showWindow();

    // --batch batch-convert: a mono 48k and a stereo 44.1k file -> FLAC 44.1k/16 stereo at -1 dB, and MP3.
    juce::String test (const juce::File& folder);
}
