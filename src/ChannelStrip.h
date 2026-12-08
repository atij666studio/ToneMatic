#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// A console channel strip built from the user's Analog Obsession plugins
// (%APPDATA%/Tonematic/Plugins/Analog Obsession/<category>/, see
// PluginHosting::getUserPluginsFolder): Preamp -> EQ -> Dynamics -> Color,
// one module per slot, stacked like a rack in one window. Each module's
// header picks which plugin of its category fills the slot (or none) and
// bypasses it; under it is the plugin's own panel.
//
// The modules are ordinary inserts on the track, in slot order after its
// other inserts, each tagged with its slot -- so they show in the inline
// insert chain, save with the session and undo like any insert, and
// clicking one opens the strip rather than a lone plugin window.
namespace ChannelStrip
{
    // The strip window for this track; a track without a strip gets the
    // default modules (a preamp, an EQ and a compressor) first.
    void show (te::AudioTrack&);

    // The strip slot a plugin fills ("preamp", "eq"...), or empty.
    juce::String getSlot (const te::Plugin&);

    // True if the user's Analog Obsession folder has any plugins to offer.
    bool isAvailable (te::Engine&);

    // Closes every strip window -- before their session goes away.
    void closeAll();
}
