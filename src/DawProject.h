#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// DAWproject export (the open exchange format Bitwig and PreSonus made,
// read by Studio One, Cubase 14+, Bitwig and others): File > Export
// DAWproject writes a .dawproject -- a zip of project.xml, metadata.xml and
// the audio -- with the tempo (and its changes), time signature, markers,
// every track's name, colour, volume, pan, mute and solo, its audio clips
// (where they sit, which part of the file they play, fades) and MIDI clips
// (notes with velocity). Plugins aren't carried (each DAW has its own);
// tracks inside stacks come out as plain tracks to the master.
namespace DawProject
{
    // "" or the error.
    juce::String exportTo (te::Edit&, const juce::File& dest);

    void exportWithChooser (te::Edit&, const juce::File& sessionFile);

    // --batch dawproject: the test session exported, read back.
    juce::String test (te::Edit&, const juce::File& folder);
}
