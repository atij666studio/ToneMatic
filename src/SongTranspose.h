#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Track > Transpose Song (Studio One's global transpose, Logic's transpose
// track, Cubase's chord-track follow): the whole song -- or the clips in the
// time selection -- up or down by semitones in one undo step. MIDI notes move
// (drum tracks are left alone: their notes are drums, not pitches), the Chord
// track and the song key follow, and audio clips can be pitch-shifted too
// (timing kept).
namespace SongTranspose
{
    struct Options
    {
        bool midi = true, audio = false, chords = true;
        te::TimeRange range;   // empty: the whole song
    };

    struct Result { int notes = 0, audioClips = 0, chords = 0; };

    bool isDrumTrack (te::Track&);
    Result transpose (te::Edit&, int semitones, const Options&);
    void showDialog (te::Edit&, te::TimeRange selection);
}
