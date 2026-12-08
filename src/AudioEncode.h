#pragma once

#include <JuceHeader.h>

// MP3 and AAC (.m4a) files, through Windows' own Media Foundation encoders
// (no LAME or licence to ship): a WAV in, the compressed file out. 44.1 and
// 48 kHz go in as they are; other rates are resampled to 48 kHz first. The
// 16-bit samples the encoders take are dithered.
namespace AudioEncode
{
    enum class Kind { mp3, aac };

    juce::String getExtension (Kind k);   // ".mp3", ".m4a"

    // Empty on success, else what went wrong.
    juce::String encode (const juce::File& wav, const juce::File& dest, Kind, int kbps = 320);
}
