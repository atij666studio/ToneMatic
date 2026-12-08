#pragma once

#include <JuceHeader.h>

// CLAP plugins (the free, open plugin standard: Surge XT, u-he, Vital,
// many free plugins) hosted as a JUCE plugin format, beside VST3 and LV2:
// they scan (out of process, like the others), load, save their state,
// automate, play MIDI, report latency, show their own editor and run in Safe
// Mode. Built on the CLAP SDK's headers (third_party/clap, MIT).
//
// Files are searched in CLAP's standard folders (%COMMONPROGRAMFILES%\CLAP,
// %LOCALAPPDATA%\Programs\Common\CLAP); a .clap file can hold several
// plugins, told apart by their CLAP id (kept as the description's
// uniqueId hash, and in fileOrIdentifier after a '|').
class ClapPluginFormat : public juce::AudioPluginFormat
{
public:
    static constexpr const char* formatName = "CLAP";

    juce::String getName() const override   { return formatName; }

    void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>&, const juce::String& fileOrIdentifier) override;
    bool fileMightContainThisPluginType (const juce::String& fileOrIdentifier) override;
    juce::String getNameOfPluginFromIdentifier (const juce::String& fileOrIdentifier) override;
    bool pluginNeedsRescanning (const juce::PluginDescription&) override   { return false; }
    bool doesPluginStillExist (const juce::PluginDescription&) override;
    bool canScanForPlugins() const override                                 { return true; }
    bool isTrivialToScan() const override                                   { return false; }
    juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool recursive, bool allowPluginsWhichRequireAsynchronousInstantiation) override;
    juce::FileSearchPath getDefaultLocationsToSearch() override;

    // --batch clap: scan, load, play audio and MIDI through, parameters, state.
    static juce::String test (const juce::File& clapFile);

private:
    void createPluginInstance (const juce::PluginDescription&, double initialSampleRate, int initialBufferSize, PluginCreationCallback) override;
    bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override   { return false; }
};
