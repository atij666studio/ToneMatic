#pragma once

#include "ImportedProject.h"

namespace Import
{
    // Pro Tools sessions (.ptx from PT 10 on, .ptf / .pts before), read with
    // libptformat (third_party/ptformat): tracks, every region on them with
    // its position, trim and length, and the audio files, found in the
    // session's Audio Files folder. Pro Tools keeps a stereo track as two
    // mono files (".L" / ".R"); those come in as one stereo track again
    // (the pair interleaved into one file). Mixer settings, plugins and fades
    // aren't in what libptformat reads; the report says so.
    juce::String importProTools (const juce::File&, Project&);
}
