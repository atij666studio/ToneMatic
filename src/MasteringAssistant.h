#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The Mastering Assistant (Logic's, for people new to mastering): pick
// where the song is going, press Analyse, then listen. It
//   1. renders the mix offline (without the master chain or fader) and
//      measures its loudness, peaks, loudness range, stereo correlation
//      and tonal balance,
//   2. sets up a "ToneMatic Mastering" plugin at the end of the master
//      chain (EQ, glue, width, warmth, limiter) straight away, and
//      explains in plain words what it found and what it does,
//   3. live from then on: each sound (Warm, Bright...), the Intensity and
//      the target change the plugin at once, heard as the song plays,
//   4. Match Loudness renders the master and adjusts until it lands on
//      the loudness target within the true-peak ceiling.
// Compare plays the original at the master's loudness; Fine-tune opens
// the plugin's controls.
namespace MasteringAssistant
{
    void show (te::Edit&, std::function<void()> onTargetChanged);
    void close();

    // --batch mastering-live: analysed, then sounds clicked, each heard at once.
    juce::String runTest (te::Edit&);
}
