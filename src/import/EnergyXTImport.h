#pragma once

#include "ImportedProject.h"

namespace Import
{
    // energyXT projects (.xt, the "XTF" binary format -- reverse-engineered
    // from the user's own album sessions, no public documentation exists).
    //
    // The file is a tree of length-prefixed (name, data) chunks. The
    // Sequencer component holds the arrangement: every "track" chunk first
    // (name at byte 8), then a pool of MIDI patterns, then each track's parts
    // after a "ptrack" separator. Parts (positions in 960-per-beat ticks):
    //   02 01 00  MIDI part with its own "mevents"
    //   02 01 01  MIDI part linked to pool pattern #(bytes 3-6)
    //   02 02 01  audio part; "aevents" = sample index, gain, source range
    // Imported: tempo, tracks, audio clips (files found in the project's
    // _audio folder even when the original D:\... paths are gone), MIDI
    // parts with their notes. Reported, not imported: plugins (VST/VSTi
    // states), mixer levels and the modular routing.
    juce::String importEnergyXT (const juce::File&, Project&);
}
