#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// AAF (Advanced Authoring Format: how sessions move between Pro Tools, Media
// Composer, Premiere, Resolve, Logic, Cubase and Nuendo for post-production):
//  - File > Export AAF: every audio track as a track of the composition, its
//    clips where they sit and the part of the file each plays, the audio
//    linked (the WAVs stay where they are; send the Audio Files folder with
//    it). Clip gain, fades and plugins aren't carried.
//  - File > Import AAF: the composition's audio tracks as new tracks, linked
//    audio found where the AAF says (or beside it), embedded audio (PCM, WAVE,
//    AIFC) written out to the session's Audio Files; through master mobs,
//    nested sequences, effects (their first input), transitions (the overlap
//    taken off) and each slot's own edit rate.
// The file is Microsoft structured storage (src/Cfb.h) holding AAF's object
// model. Export starts from a template made by pyaaf2 (tools/aaf) -- the
// MetaDictionary and Dictionary every reader needs -- and writes the
// session's mobs into it the way pyaaf2 writes them; the tests read the
// result back with pyaaf2 (tools/aaf/check.py) as well as with this reader.
namespace Aaf
{
    struct Report { bool ok = false; juce::String text; };

    Report exportSession (te::Edit&, const juce::File& dest);
    Report importInto (te::Edit&, const juce::File& aaf, const juce::File& audioFolder);

    void exportWithChooser (te::Edit&, const juce::File& sessionFile);
    void importWithChooser (te::Edit&, const juce::File& audioFolder);

    // --batch aaf: the test session exported and read back; TONEMATIC_AAF_IMPORT (pyaaf2-made, embedded audio) imported.
    juce::String test (te::Edit&, const juce::File& folder);
}
