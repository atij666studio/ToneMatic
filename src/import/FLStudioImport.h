#pragma once

#include "ImportedProject.h"

namespace Import
{
    // FL Studio projects (.flp; binary "FLhd"/"FLdt" events). Brings in the
    // playlist: audio clips on its tracks (position, length, source offset;
    // samples found beside the project by name), and pattern placements as
    // MIDI clips -- one track per channel that plays them, sampler channels
    // with their sample in ToneMatic's sampler, plugin channels (Serum...)
    // with a General MIDI stand-in. Tempo and time signature too. Automation
    // clips, mixer settings and plugins are named in the notes.
    juce::String importFLStudio (const juce::File&, Project&);
}
