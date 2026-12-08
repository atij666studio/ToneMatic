#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Clip menu > Reduce Noise... (RX's Spectral De-noise, Audition's Noise
// Reduction, Reaper's ReaFIR in subtract mode): learns what the noise sounds
// like -- hiss, hum, air conditioning, amp buzz -- from a stretch with only
// noise in it (the time selection over the clip), or from the clip's quietest
// moments, then takes that much out of every moment, by frequency. Gains
// are smoothed across frequency and time, and never go below the Reduction
// floor, so what's left sounds natural rather than watery. Like Spectral
// Edit, it writes a new file for the clip (one undo step); the original
// file is never changed.
namespace NoiseReduction
{
    struct Settings
    {
        float reductionDb = 12.0f;   // how far the noise comes down (the gain floor)
        float sensitivity = 1.5f;    // how much above the profile counts as noise (1 = exactly the profile)
    };

    using Profile = std::vector<float>;   // noise power per FFT bin

    Profile learn (const juce::AudioBuffer<float>&, int startSample, int numSamples);
    Profile learnFromQuietest (const juce::AudioBuffer<float>&, double fractionOfFrames = 0.1);
    void process (juce::AudioBuffer<float>&, const Profile&, const Settings&);

    // The dialog: noise from `selection` (session time) if it covers part of the clip, else the quietest parts.
    void showDialog (te::AudioClipBase&, te::TimeRange selection);

    // Writes the processed clip audio to a new file and points the clip at it. Error text, or empty.
    juce::String apply (te::AudioClipBase&, std::optional<te::TimeRange> noiseInSession, const Settings&);

    // --batch noise-reduction: a tone in hiss, from a profile learnt from the noise alone and automatically.
    juce::String test();
}
