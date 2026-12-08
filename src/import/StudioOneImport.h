#pragma once

#include "ImportedProject.h"

namespace Import
{
    // Studio One songs (.song): a zip of XML (Song/song.xml, the media pool,
    // the mixer) plus MIDI parts as UBJSON ("Performances/*.musicx"). Brings
    // in audio and instrument tracks with their mixer volume/pan/mute/solo,
    // audio events (position, length, source offset; files resolved next to
    // the song or by the original path) and MIDI parts with their notes,
    // tempo, time signature and markers. Plugins and instruments are named
    // in the notes.
    juce::String importStudioOne (const juce::File&, Project&);
}
