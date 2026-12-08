#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// File > Export MIDI File...: the session's MIDI as a Standard MIDI File
// (type 1, 960 ticks a quarter note) for another DAW, a notation program or
// a collaborator -- one MIDI track per ToneMatic track that has MIDI clips
// (named after it, on the clips' channel), notes and controllers as they
// play (loops, quantize and groove applied; muted clips left out), plus the tempo
// map (ramps included), the time signatures and the markers.
namespace MidiFileExport
{
    // Only these tracks (all of them when empty). The written number of tracks in `tracksWritten`.
    juce::Result write (te::Edit&, const juce::File&, const juce::Array<te::Track*>& only = {}, int* tracksWritten = nullptr);

    // Asks where (selected tracks only, if there's a choice) and writes it.
    void showExportDialog (te::Edit&, const juce::Array<te::Track*>& selected);

    // --batch midi-export: a clip at a known place under a tempo change, written and read back.
    juce::String runTest (te::Edit&, const juce::File& folder, bool& ok);
}
