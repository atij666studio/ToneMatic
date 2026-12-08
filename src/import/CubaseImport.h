#pragma once

#include "ImportedProject.h"

namespace Import
{
    // Cubase / Nuendo projects (.cpr): Steinberg's archive format, read for
    // its audio arrangement -- audio tracks with their names, audio events
    // (position, length, source offset; files found in the project's Audio
    // folder), tempo and time signature. MIDI parts, mixer settings and
    // plugins are named in the notes. Reverse-engineered (Cubase 12); see the
    // notes in CubaseImport.cpp.
    juce::String importCubase (const juce::File&, Project&);
}
