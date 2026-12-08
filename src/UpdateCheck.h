#pragma once

#include <JuceHeader.h>

// Help > Check for Updates... (and, once a day at startup, by itself unless
// turned off): asks GitHub for the latest release of ToneMatic's public
// repository (defaultUrl) -- its tag is the version ("v0.2.0"), its notes
// are what's new, the build for this system (the Windows .exe, or the macOS
// or Linux archive) the download -- and
// if that's newer than this one, offers the download (or to skip that
// version). Nothing is sent but the request. A release is published by
// tools/publish-release.ps1. The "updateUrl" setting points it elsewhere.
//
// (Draft and pre-release releases aren't "latest", so they're never offered.)
namespace UpdateCheck
{
    struct Release
    {
        juce::String version, download, notes;
    };

    constexpr const char* defaultUrl = "https://api.github.com/repos/atij666studio/Tonematic/releases/latest";

    std::optional<Release> parse (const juce::String& releaseJson);   // GitHub's release object
    bool isNewer (const juce::String& candidate, const juce::String& current);   // "0.10.0" > "0.9.3"

    juce::String getUrl (juce::PropertiesFile&);
    bool isAutomatic (juce::PropertiesFile&);
    void setAutomatic (juce::PropertiesFile&, bool);

    // userAsked: also says when it's up to date, or can't be reached.
    void check (juce::PropertiesFile&, bool userAsked);
    void atStartup (juce::PropertiesFile&);   // (at most once a day; quiet unless there's something new)
    void shutdown();                          // (a check still under way then reports nothing)

    // --batch update-check: versions compared, a release parsed and fetched (from a file:// address).
    juce::String test (const juce::File& folder, bool& ok);
}
