#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Logic's Score: a MIDI region as notation. A grand staff (treble above
// middle C, bass below), notes quantised for reading (1/16 or 1/8), chords
// stacked on one stem, beams within each beat, sharps, rests filling the
// gaps, ties across bar lines, clefs and the time signature; systems wrap
// to the window. Editable: click a staff to add a note of the chosen length
// (Shift or # for a sharp), drag a note up or down by lines and spaces,
// Alt+click or Delete removes it -- the MIDI editor follows, and the other way
// round. Zoom and Export (PNG, PDF or MusicXML). Clip menu > Score..., or Event > Score.
namespace ScoreView
{
    void show (te::MidiClip&);
    void closeAll();
    juce::String testEditing (te::MidiClip&);   // --batch score-edit

    // The score of a clip, `width` pixels wide, at `scale` (1 = 100%); for
    // tests and the PNG export. `stats` (if given) gets "bars N, notes N, rests N".
    juce::Image render (te::MidiClip&, int width, float scale, int quantiseSixteenths, juce::String* stats = nullptr);

    // The whole session's score -- one grand staff per track with MIDI, from
    // bar 1 -- to a PDF (A4, the title, a page never breaking a system) or
    // MusicXML (.musicxml / .xml: MuseScore, Sibelius, Dorico, Finale).
    // An error, or empty. File > Export Score... asks where (showExportDialog).
    juce::String exportSession (te::Edit&, const juce::File& pdfOrMusicXml, int quantiseSixteenths = 1);
    void showExportDialog (te::Edit&);
}
