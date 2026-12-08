#pragma once

#include "ImportedProject.h"

namespace Import
{
    // Reaper projects (.rpp, plain text): tracks with volume/pan/mute/solo,
    // items (active take) with position, length, source offset, fades,
    // gain and mute, audio sources (resolved next to the project, in its
    // Media/Audio folders...), MIDI notes, tempo, meter and markers.
    // Plugins, sends, playrate changes and tempo changes go in the notes.
    juce::String importReaper (const juce::File&, Project&);
}
