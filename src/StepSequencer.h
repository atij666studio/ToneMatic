#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Logic's Step Sequencer / a drum machine grid for one MIDI clip, in its
// own window (right-click a MIDI clip > Step Sequencer, or Track > New
// Drum Track). One row per drum (the built-in kit's General MIDI notes,
// plus any other pitch already in the clip), one column per step.
//  - Click a step to turn it on or off; drag to paint (or erase) more.
//    Shift+click turns it on as an accent. Ctrl/Cmd+drag up or down on a
//    step sets its velocity; right-click a step for velocity presets.
//  - Click a row's name to hear it; right-click it to fill (every 1/2/4/8
//    steps), shift the row left/right, or clear it.
//  - Steps (1/8, 1/16, 1/32), the pattern length in bars (the clip's
//    length) and swing (on every second step) in the tool bar; Play loops
//    the pattern.
// Steps are ordinary MIDI notes, so the MIDI editor shows the same
// pattern, and every change goes through the Edit's undo manager.
namespace StepSequencer
{
    void open (te::MidiClip&);

    // Closes every open window -- call before the Edit they point into is
    // destroyed.
    void closeAll();

    // Keys the window doesn't use itself (Space, Ctrl+Z, ...) go here.
    void setFallbackKeyHandler (std::function<bool (const juce::KeyPress&)>);
}
