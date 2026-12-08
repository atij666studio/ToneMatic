#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The Plugin Browser: every plugin ToneMatic has (PluginHosting::getCatalogue)
// in one searchable window, sorted three ways --
//  - Category (PT's plug-in menu: EQ, Dynamics, Reverb...)
//  - Maker (Logic's: by manufacturer)
//  - Collection (Built-in, Airwindows, LSP, ZAM... and your scanned plugins)
// plus All, Favourites and Recent. Type to search names, makers and
// categories at once; Down/Enter/double-click insert, Esc closes.
// Favourites and recents are remembered in the app settings.
namespace PluginBrowser
{
    // Opens the browser (or retargets the open one). onChosen gets the new
    // plugin, not yet put anywhere. The window stays open afterwards only
    // with its "Keep open" box ticked.
    void show (te::Edit&, const juce::String& title, bool withInstruments,
               std::function<void (te::Plugin::Ptr)> onChosen);

    // Before the Edit it was opened for goes away.
    void close();

    // Plugins dragged out of the browser (sideways off its list) onto a track:
    // the keys being dragged (empty if it's something else), and putting them on
    // the track pre-fader after its other inserts (one undo step; returns how many).
    juce::StringArray getDraggedPlugins (const juce::DragAndDropTarget::SourceDetails&);
    int insertDragged (te::Track&, const juce::StringArray& keys);
    juce::String dragDescriptionFor (const juce::StringArray& keys);   // (for tests)

    // --batch plugin-browser: hiding, your folders, a drag onto a track.
    juce::String runTest (te::Edit&);
}
