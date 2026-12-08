#pragma once

#include <string>
#include <vector>

// Windows' own speech voices (SAPI 5: David, Zira, Mark... and any voice the
// user installed), on their own so <sapi.h> and its Windows headers stay
// out of JUCE's way. Used by the Vocal Synth for the words it then sings.
namespace SapiVoice
{
    std::vector<std::wstring> voices();   // in SAPI's order

    // Speaks `text` with voice `voice` (an index into voices(), -1: the default) at `rate`
    // (-10 slow .. 10 fast) into a 22.05 kHz 16-bit mono WAV. False if SAPI couldn't.
    bool speakToWav (const std::wstring& text, const std::wstring& wavPath, int voice, int rate);
}
