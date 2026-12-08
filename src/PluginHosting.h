#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Everything needed to put plugins on tracks and see their editors:
//
//  - AtijUIBehaviour: the hook Tracktion Engine calls when a plugin's window
//    should open (Plugin::showWindowExplicitly). Without one, the engine's
//    default UIBehaviour silently creates no window at all.
//  - A floating window per plugin, showing the plugin's own editor for
//    VST3/AU, or a generic parameter-slider editor for Tracktion's built-in
//    effects (EQ, compressor, reverb...), which ship without a GUI.
//  - The plugin scanner dialog and the "pick a plugin" insert menu.
//
// Modeled on Tracktion's own examples/common/PluginWindow.h, adapted to this
// app's look and scoped down to what the Mix window's insert slots need.
class AtijUIBehaviour : public te::UIBehaviour
{
public:
    std::unique_ptr<juce::Component> createPluginWindow (te::PluginWindowState&) override;
    void recreatePluginWindowContentAsync (te::Plugin&) override;

    // The open session, set by the main window. Tracktion's own commands --
    // a control surface's play, record, loop, punch, undo... -- act on the
    // "focused" edit; the default answers none, so they did nothing.
    std::function<te::Edit*()> focusedEdit;
    te::Edit* getCurrentlyFocusedEdit() override   { return focusedEdit != nullptr ? focusedEdit() : nullptr; }
    te::Edit* getLastFocusedEdit() override        { return getCurrentlyFocusedEdit(); }

    // Tracktion's renders (track freeze, Renderer::renderToFile with
    // Parameters...) run their job through this. The default does nothing
    // at all -- which is why freezing silently failed ("Nothing to freeze").
    // Run it to the end, here and now, like Bounce to Disk does -- but give
    // up if it makes no progress for 20 s (a render waiting on something
    // that never comes would otherwise freeze the app for good).
    void runTaskWithProgressBar (te::ThreadPoolJobWithProgress& task) override
    {
        float lastProgress = -1.0f;
        auto lastChange = juce::Time::getMillisecondCounter();

        while (task.runJob() == juce::ThreadPoolJob::jobNeedsRunningAgain)
        {
            const auto progress = task.getCurrentTaskProgress();
            const auto now = juce::Time::getMillisecondCounter();

            if (progress != lastProgress)
            {
                lastProgress = progress;
                lastChange = now;
            }
            else if (now - lastChange > 20000)
            {
                task.signalJobShouldExit();

                for (int i = 0; i < 1000 && task.runJob() == juce::ThreadPoolJob::jobNeedsRunningAgain; ++i)
                {}

                break;
            }
        }
    }

    // Tracktion announces "Converted to submix track" whenever a folder
    // gets its first fader -- which is just how every Track Stack is made.
    void showWarningMessage (const juce::String& message) override
    {
        if (message != TRANS ("Converted to submix track"))
            te::UIBehaviour::showWarningMessage (message);
    }
};

namespace PluginHosting
{
    // The plugin's window as ToneMatic shows it: its own editor, or the
    // hardware-style knob panel when it has none (Tracktion's built-ins).
    std::unique_ptr<te::Plugin::EditorComponent> createEditorFor (te::Plugin&);

    // The name to show for a plugin: its own, except Tracktion's built-ins show under
    // ToneMatic's names ("Compressor/Limiter" -> "ToneMatic Compressor/Limiter").
    juce::String getDisplayName (te::Plugin&);
    juce::String getShortName (te::Plugin&);   // for slots: without the "ToneMatic " on built-in plugins

    // A name given to one plugin instance (the chain list's Rename, Reaper's F2), kept in its state.
    inline const juce::Identifier customNameProperty { "tonematicName" };

    // Open a plugin's window as it's inserted (Reaper's "Auto-float new FX windows"); on by default.
    bool getAutoFloatNewWindows (te::Engine&);
    void setAutoFloatNewWindows (te::Engine&, bool);

    // FX chains: .tonechain files (the plugins' states) in the settings folder's "FX Chains";
    // the default one goes on every new track.
    juce::File getChainsFolder (te::Engine&);
    juce::File getDefaultChainFile (te::Engine&);
    juce::Array<juce::ValueTree> readChain (const juce::File&);
    te::Plugin::Ptr pluginFromState (te::Edit&, const juce::ValueTree&);   // a new plugin like the saved one (its own IDs)
    void applyDefaultChain (te::Track&);

    // Swaps a third-party plugin into Safe Mode (its own process) or back,
    // in the same slot, keeping its settings.
    void toggleSafeMode (te::Plugin&);

    // Plugins to always open in Safe Mode (offered after one crashes), by
    // identifier, kept in the app's settings.
    bool isAlwaysSafe (te::Engine&, const juce::PluginDescription&);
    void setAlwaysSafe (te::Engine&, const juce::PluginDescription&, bool);

    // A third-party plugin from its description: in Safe Mode if it's on that
    // list (and the host is there), otherwise as usual.
    te::Plugin::Ptr createExternal (te::Edit&, const juce::PluginDescription&);

    // PT10 shows five insert slots (A-E) per channel strip.
    constexpr int numInsertSlots = 5;

    // The track's user-inserted plugins, in signal order -- i.e. its
    // plugin list minus the engine's own volume/pan and level-meter
    // plugins, which every track always has and which are the fader/meter
    // rather than inserts.
    juce::Array<te::Plugin*> getInserts (te::Track&);

    // Pops up a menu of built-in effects plus every scanned VST3/AU plugin
    // (grouped by manufacturer). The chosen plugin is inserted pre-fader,
    // after any existing inserts, and its window opened -- matching PT,
    // which opens a plugin's window as soon as you insert it.
    void showInsertMenu (te::Track&, juce::Component& target, juce::Rectangle<int> screenArea = {});

    // Just the effects (built-in, Airwindows, scanned plugins), as a menu at
    // the mouse; onChosen gets the new plugin, not yet put anywhere.
    void chooseEffect (te::Edit&, const juce::String& title, std::function<void (te::Plugin::Ptr)> onChosen);

    // Reaper's item FX: a plugin on one clip (its own chain, after the
    // clip's audio and before the track's inserts). Opens its window.
    void addClipEffect (te::Clip&, te::Plugin::Ptr);

    // PT's AudioSuite: renders the clip -- its audio through its clip FX --
    // into a new file in the session's Audio folder, points the clip at it
    // and removes the clip FX. The clip's gain and fades stay as they were
    // (they aren't rendered in). One undo step. Returns an error, or "".
    juce::String renderClipEffects (te::AudioClipBase&);

    // Every plugin ToneMatic can offer -- built-in, Airwindows, bundled and
    // scanned -- as flat entries the Plugin Browser (PluginBrowser.h) can
    // sort into categories (PT), makers (Logic) or collections and search.
    struct CatalogueEntry
    {
        juce::String key;        // what createFromCatalogue takes: "builtin:...", "aw:...", "ext:..."
        juce::String name, maker, category, collection, format, description;
        bool isInstrument = false;
    };

    juce::Array<CatalogueEntry> getCatalogue (te::Engine&, bool withInstruments);

    // A new plugin (not put anywhere yet) for a catalogue key, or nullptr
    // if it's gone or won't load (with an alert saying why).
    te::Plugin::Ptr createFromCatalogue (te::Edit&, const juce::String& key);

    // Opens the Plugin Browser; the chosen plugin goes on the track
    // pre-fader, after its other inserts, and its window opens.
    void browseForInsert (te::Track&);

    // The same pre-fader placement, for a plugin made elsewhere.
    void insertPreFader (te::Track&, te::Plugin::Ptr);

    // Right-click menu for a filled slot: open, bypass, remove.
    // (screenArea, if given, is where the menu appears instead of under target.)
    void showInsertOptionsMenu (te::Plugin&, juce::Component& target, juce::Rectangle<int> screenArea = {});

    // Moves one of a track's inserts to position newIndex among its inserts
    // (as getInserts counts them). One undo step.
    void moveInsert (te::Track&, te::Plugin&, int newIndex);

    // Audition: hear a track with just one of its inserts on, the others bypassed.
    // Auditioning another insert moves the audition to it; toggling the same one
    // again (or endAudition) puts every insert back as it was. Not saved with the
    // session (the bypasses are, as they stand when it's saved).
    void toggleAudition (te::Track&, te::Plugin&);
    void endAudition (te::Track&);
    te::Plugin* getAuditioned (te::Track&);

    void toggleWindow (te::Plugin&);

    // Opens a plugin's window -- or what stands for it: a channel strip
    // module's strip, the Drummer for a Drummer track's Drum Kit.
    void openWindow (te::Plugin&);

    // Windows: a hosted VST3 panel is put inside a small JUCE window of its
    // own (JUCE's VST3 ViewComponent), which JUCE 8 draws with Direct2D --
    // and OpenGL panels (iPlug2's: Analog Obsession) stayed blank in it.
    // Switches every such embedded JUCE window to the GDI renderer; cheap
    // to call often (plugin windows do, from their timers).
    void useGdiForEmbeddedPluginWindows();

    void remove (te::Plugin&);

    // The standard JUCE scanner UI over the engine's KnownPluginList. The
    // list is saved to the engine's settings file automatically whenever
    // it changes (PluginManager listens for that), so a scan only needs
    // doing once, not every launch.
    void showPluginScanner (te::Engine&);

    // Plugin scans run each plugin in TonematicPluginHost (its --scan mode),
    // so a plugin that crashes or quits the process while being scanned --
    // an iLok dialog closed, say -- only ends that scan; it's skipped and
    // ToneMatic carries on. Call once at start.
    void useOutOfProcessScanning (te::Engine&);
    juce::String testScan (te::Engine&, const juce::StringArray& files);   // --batch scan
    juce::String testPluginHeader (te::Edit&, const juce::File& png = {});   // --batch plugin-header: the window's A/B, preset arrows, sidechain, latency

    // ToneMatic's bundled open-source plugins (third_party/BundledPlugins.cmake):
    // VST3s in Plugins/ next to the app, registered at startup (once each,
    // then remembered with the scanned ones) and listed in the insert menus
    // under their collections -- Dragonfly Reverb, ZAM...
    juce::File getBundledPluginsFolder();
    juce::File getUserPluginsFolder();          // %APPDATA%/Tonematic/Plugins: the user's own collections
    juce::String getCollectionCategory (const juce::PluginDescription&); // e.g. "EQ" for Analog Obsession/EQ/N4.vst3
    void registerBundledPlugins (te::Engine&);
    // "Dragonfly Reverb", "ZAM"... for a bundled plugin; empty for any other.
    juce::String getBundledCollection (const juce::PluginDescription&);
}
