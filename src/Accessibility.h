#pragma once

#include <JuceHeader.h>

// Screen readers (Windows Narrator, NVDA, JAWS; macOS VoiceOver), as Pro
// Tools and Reaper support them: every control says what it is and what it's
// set to, and can be reached and worked from the keyboard. JUCE's own
// controls do this once they have a title; ToneMatic's own drawn controls
// (the rack knobs and switches, the track headers' buttons) are given the
// same through their accessibility handlers.
namespace Accessibility
{
    // Every control under `root` a screen reader can't name: a line each, and how many of how many.
    juce::String audit (juce::Component& root, int& unnamed, int& controls);
}
