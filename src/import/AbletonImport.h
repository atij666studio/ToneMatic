#pragma once

#include "ImportedProject.h"

namespace Import
{
    // Ableton Live sets (.als: gzipped XML, Live 8 onwards): tracks with
    // their volume, pan, mute and solo, groups (as Track Stacks), return
    // tracks and sends, tempo, and the arrangement's audio and MIDI clips
    // (loops unrolled). A Drum Rack of Simpler pads becomes ToneMatic's
    // sampler with each pad's sample on its note; pads holding Instrument
    // Racks whose chain is switched by an automated macro (a Launchpad-style
    // set) become one track per bank, each note on the bank that was
    // selected when it played. Session View clips and other devices are
    // listed in the report.
    juce::String importAbleton (const juce::File&, Project&);
}
