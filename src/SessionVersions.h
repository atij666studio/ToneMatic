#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Named versions of a session (Logic's project alternatives, Studio One's
// versions): File > Save Version keeps the session as it is now under a name
// ("Song - rough mix.tracktionedit") beside it, without leaving the one
// you're in; File > Versions lists them to open in a tab. Each is a whole
// session sharing the Audio Files folder (so Clean Up counts their audio as
// used).
namespace SessionVersions
{
    juce::File fileFor (const juce::File& sessionFile, const juce::String& label);
    bool save (te::Edit&, const juce::File& sessionFile, const juce::String& label, juce::File* written = nullptr);
    juce::Array<juce::File> list (const juce::File& sessionFile);   // newest first, the session itself left out
    void askAndSave (te::Edit&, const juce::File& sessionFile, std::function<void (const juce::String&)> status);
}
