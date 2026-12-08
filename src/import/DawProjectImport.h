#pragma once

#include "ImportedProject.h"

namespace Import
{
    // DAWproject (.dawproject): the open exchange format Bitwig, Studio One
    // and Cubase (14+) save -- a zip of project.xml plus the audio. Brings
    // in tracks (folders become Track Stacks) with volume/pan/mute/solo,
    // audio clips (position, length, source offset, fades) and MIDI clips
    // (notes), tempo, time signature and markers. The audio is unpacked
    // next to the .dawproject ("<name> Audio"). Plugins, sends, automation
    // and warped (stretched) audio go in the notes.
    juce::String importDawProject (const juce::File&, Project&);
}
