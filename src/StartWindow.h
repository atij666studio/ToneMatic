#pragma once

#include <JuceHeader.h>

class MainComponent;

// What ToneMatic does when it opens (Reaper's "open project on startup",
// Logic's and Studio One's start window): show the Start window -- recent
// sessions, a new one (empty or from a template), open a session or another
// DAW's project -- or open the last session, or go straight into a new empty
// one. The choice is at the bottom of the Start window (and File > Start
// Window... shows it any time); it's kept in the settings as "startupAction".
namespace StartWindow
{
    enum class OnStartup { showStartWindow, openLastSession, newSession };

    OnStartup getOnStartup (juce::PropertiesFile&);
    void setOnStartup (juce::PropertiesFile&, OnStartup);

    // At launch (without a session to open): does what the setting says.
    void atStartup (MainComponent&);

    void show (MainComponent&);
    void close();
}
