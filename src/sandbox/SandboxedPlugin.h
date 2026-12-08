#pragma once

#include <JuceHeader.h>
#include "SandboxShared.h"

namespace te = tracktion;

// A third-party plugin in "Safe Mode": it runs in TonematicPluginHost, its
// own process, so a crash or hang in it can't take ToneMatic (or the
// session) down -- the plugin goes silent, is marked crashed and the user is
// told, the same as the in-process crash guard. Audio and MIDI go through
// shared memory each block; its parameters are ToneMatic parameters
// (automatable, MIDI-learnable) kept in step both ways; its state is saved
// with the session; its own window is embedded in ToneMatic's plugin window.
// Made from a plugin's description (PluginHosting's insert menu: "Run in
// Safe Mode"), and back again.
class SandboxedPlugin : public te::Plugin,
                        private juce::Timer
{
public:
    explicit SandboxedPlugin (te::PluginCreationInfo);
    ~SandboxedPlugin() override;

    static const char* xmlTypeName;
    static inline const juce::Identifier descProp { "desc" }, stateProp { "pluginState" };

    // The ValueTree to create one for this plugin (and, optionally, its state).
    static juce::ValueTree createState (const juce::PluginDescription&, const juce::String& stateBase64 = {});

    // Where the host executable is (next to Tonematic.exe); false if it isn't there.
    static juce::File getHostExecutable();

    juce::String getName() const override;
    juce::String getPluginType() override                     { return xmlTypeName; }
    juce::String getShortName (int) override                  { return getName(); }
    juce::String getSelectableDescription() override          { return getName() + " (Safe Mode)"; }
    juce::String getVendor() override                         { return description.manufacturerName; }
    bool takesMidiInput() override                            { return acceptsMidi; }
    bool takesAudioInput() override                           { return ! instrument; }
    bool isSynth() override                                   { return instrument; }
    bool producesAudioWhenNoAudioInput() override             { return instrument; }
    int getNumOutputChannelsGivenInputs (int) override        { return 2; }
    BusLayout getBusses() const override                      { return BusLayout::singleStereoInOut(); }
    double getLatencySeconds() override                       { return latencySamples / juce::jmax (1.0, rate); }

    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void applyToBuffer (const te::PluginRenderContext&) override;
    void flushPluginStateToValueTree() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;
    std::unique_ptr<EditorComponent> createEditor() override;

    bool isRunning() const noexcept                           { return loaded && ! crashed; }
    std::atomic<int> blocksProcessed { 0 }, blocksTimedOut { 0 };   // for checking
    const juce::PluginDescription& getDescription() const     { return description; }
    juce::String getLoadError() const                         { return loadError; }

    // Commands to the host; the reply, or an invalid tree after the timeout.
    juce::ValueTree request (juce::ValueTree command, int timeoutMs);
    std::function<void (int, int)> onEditorResized;   // the plugin's window changed size

private:
    struct Link;
    std::unique_ptr<Link> link;
    Sandbox::Channel channel;
    juce::PluginDescription description;
    juce::String loadError;
    std::atomic<bool> loaded { false }, crashed { false };
    bool acceptsMidi = false, instrument = false, ownWindow = false;
    int latencySamples = 0, timeouts = 0;
    double rate = 48000.0;
    int blockSize = 512;
    juce::Array<te::AutomatableParameter*> params;
    juce::OwnedArray<juce::CachedValue<float>> values;   // each parameter's value, kept in the plugin's state
    std::vector<float> lastSent;
    std::vector<juce::uint32> seenOutSeq;

    void launch();
    void sendState (const juce::String& stateBase64);
    void markCrashed();
    void timerCallback() override;   // the plugin's own window's changes -> ToneMatic

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SandboxedPlugin)
};
