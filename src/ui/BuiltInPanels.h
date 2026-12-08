#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The built-in effects as pieces of outboard gear with lit displays (Logic's
// vintage EQs and compressors, modern digital outboard): each its own unit,
// the controls laid out where the hand goes, meters and screens that move.
//  - Compressor/Limiter: a rack compressor with a VU meter (gain reduction,
//    input or output), a GR lamp, big Threshold / Ratio / Output knobs.
//  - 4-Band Equaliser: a console EQ with a display of the real curve; drag a
//    band's point on it to move its frequency and gain.
//  - Reverb: a digital reverb unit whose display draws the room (decay time,
//    damping, width) and Freeze.
//  - Delay: a tape echo -- reels turning as the transport plays, a display of
//    the repeats, Time (which had no control before) and tempo-synced notes.
namespace BuiltInPanels
{
    std::unique_ptr<te::Plugin::EditorComponent> create (te::Plugin&);   // nullptr: no panel for it
}
