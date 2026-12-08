#pragma once

#include <JuceHeader.h>

// Folders and tools whose place depends on the operating system.
namespace PlatformPaths
{
    // A command-line tool the system ships: Windows' own in System32 (curl.exe
    // and tar.exe are in every Windows 10 / 11), elsewhere on the usual paths.
    inline juce::File systemTool (const juce::String& name)
    {
       #if JUCE_WINDOWS
        return juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile (name + ".exe");
       #else
        for (auto* dir : { "/usr/bin", "/bin", "/usr/local/bin", "/opt/homebrew/bin" })
            if (auto f = juce::File (dir).getChildFile (name); f.existsAsFile())
                return f;

        return juce::File ("/usr/bin").getChildFile (name);
       #endif
    }

    // Where installed applications live (Program Files, or its x86 twin on Windows).
    inline juce::File programFiles (bool x86 = false)
    {
       #if JUCE_WINDOWS
        return juce::File::getSpecialLocation (x86 ? juce::File::globalApplicationsDirectoryX86
                                                   : juce::File::globalApplicationsDirectory);
       #else
        juce::ignoreUnused (x86);
        return juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory);
       #endif
    }

    // Per-user application data that isn't roamed (Windows' LocalAppData).
    inline juce::File localAppData()
    {
       #if JUCE_WINDOWS
        return juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
       #else
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #endif
    }
}
