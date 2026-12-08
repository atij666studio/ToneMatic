#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Hand-made panels for favourite third-party plugins (Dragonfly reverbs,
// ChowTape, the ZAM compressors, x42-comp): each laid out like the unit it
// would be -- engraved sections ("LEVELS", "SPACE", "TONE"...), big knobs
// for the controls that matter most, lit buttons for on/off switches,
// selectors for modes -- in its own hardware finish (HardwareStyle). They
// drive the plugin's real parameters, like the generic ToneMatic Panel, and
// are what those plugins show by default; the window's "ToneMatic Panel"
// switch goes back to the plugin's own GUI.
namespace PluginPanels
{
    // True if there's a hand-made panel for this plugin.
    bool has (te::Plugin&);

    // The panel, or nullptr if there isn't one.
    std::unique_ptr<te::Plugin::EditorComponent> create (te::Plugin&);
}
