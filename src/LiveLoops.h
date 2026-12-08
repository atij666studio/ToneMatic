#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Logic's Live Loops (Ableton / Bitwig's session view), on Tracktion's clip
// launcher: a grid of loop cells -- a row per track, a column per scene --
// beside the arrangement. Click a cell to start its loop (in time, on the
// launch quantise), click it again to stop; a scene's button starts its whole
// column; a track playing a cell plays that instead of its arrangement clips,
// and goes back to them when the cell stops. Cells hold ordinary clips (MIDI
// or audio), saved with the session.
namespace LiveLoops
{
    void show (te::Edit&, std::function<void (te::Clip&)> openMidiEditor);
    void closeAll();
    bool isShowing();

    // The cell's clip starts on the next launch-quantise point (others on its
    // track stop); starts the transport if it's stopped.
    void launch (te::Clip&);
    void launchScene (te::Edit&, int scene);
    void stopAll (te::Edit&);

    // A copy of `clip` in a track's cell (its own clip, looping over its length).
    te::Clip* copyIntoCell (te::Clip& clip, te::AudioTrack& track, int scene);

    // Test hook (--batch live-loops): fills cells, launches, and snapshots the grid.
    juce::String test (te::Edit&, const juce::File& png);
}
