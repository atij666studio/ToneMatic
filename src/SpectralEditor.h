#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Spectral editing (iZotope RX style): an audio clip as a spectrogram --
// time across, frequency up (log scale), level as colour. Drag a box around
// a sound (a click, a cough, a squeak, a hum's harmonic) and turn it down,
// remove it or boost it; the change has soft edges in time and frequency so
// it doesn't leave holes. Edits stack (with their own undo) until Apply,
// which writes a new audio file and points the clip at it -- one undo step
// in the session, and the original file is never changed.
// Clip menu > Spectral Edit...
namespace SpectralEditor
{
    void show (te::AudioClipBase&);
    void closeAll();
    juce::Image renderEditor (te::AudioClipBase&);   // (for tests)

    // The processing itself: gains (dB) applied inside time/frequency boxes.
    struct Box
    {
        double startSeconds, endSeconds;
        float lowHz, highHz;
        float gainDb;
    };

    void process (juce::AudioBuffer<float>&, double sampleRate, const std::vector<Box>&);

    // --batch spectral: a two-tone signal, a box over the high tone; checks
    // it went down there only.
    juce::String test (const juce::File& outFolder);
}
