#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// PT's MIDI Editor for one MIDI clip, in its own window (double-click a
// MIDI clip in the Edit window). Tool bar (Grab / Pencil, Grid incl.
// triplets, new-note length and velocity, Quantize, zoom, Hear, Play), a
// bar ruler (click to locate), a piano keyboard (click a key: hear it and
// select every note of that pitch), the note grid and a velocity lane.
//  - Grab: click/Shift+click/drag a box to select; drag notes to move them
//    (snapped to the grid, every selected note together), drag either edge
//    to resize, Alt+drag to copy, Alt+click to delete, Ctrl/Cmd+drag to
//    change velocity; double-click empty space to draw a note.
//  - Pencil: click to draw a note, drag right to lengthen it.
//  - Velocity lane: drag a stalk (the selected ones move together); with
//    the Pencil, draw across stalks to set them.
//  - Keys: arrows transpose (Shift = octave) / nudge by the grid, Q
//    quantize, Delete, Ctrl+A/C/X/V/D, Ctrl+Z/Shift+Z, Space play/stop,
//    F8/F10 tools, Ctrl+[ / ] zoom; wheel scrolls (Shift = sideways,
//    Ctrl = zoom, Alt = note height).
// Notes sound through the track's own instrument as you click, draw and
// move them. Notes past the clip's end extend the clip to the next bar.
// Every change goes through the Edit's undo manager.
namespace MidiEditor
{
    // Opens the clip in the editor docked under the tracks (LowerZone.h, when the
    // main window hosts it and docking is on), else in its own window.
    void open (te::MidiClip&);
    void openInWindow (te::MidiClip&);

    // Closes every open editor -- call before the Edit they point into is
    // destroyed (MainComponent does this when a session is replaced).
    void closeAll();

    // Keys the editor doesn't use itself (Ctrl+S, Ctrl+Shift+I, ...) go here,
    // so the session's shortcuts work while the editor has focus.
    void setFallbackKeyHandler (std::function<bool (const juce::KeyPress&)>);

    // Test hook (--batch cc-lane): draws in the controller lane with mouse
    // events, reports what was stored and played, and snapshots the editor.
    juce::String testControllerLane (te::MidiClip&, const juce::File& png);
    juce::String testStepInput (te::MidiClip&);   // --batch step-input
    juce::String testLook (te::MidiClip&, const juce::File& png);   // --batch midi-look (drum names, key, chord)
    juce::String testMpeLook (te::MidiClip&, const juce::File& png);   // --batch mpe (the Note Pitch Bend lane)
    juce::String testEventList (te::MidiClip&, const juce::File& png);   // --batch event-list
}
