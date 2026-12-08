#pragma once

#include <JuceHeader.h>

// Album assembly (WaveLab's montage, Studio One's Project page, Pro Tools'
// and Reaper's CD markers): the album's finished masters in order, with the
// gap before each (2 s by default; 0 for songs that run into each other), a
// title, performer and ISRC each, and the album's title, artist and UPC/EAN.
// File > Album Assembly. Export writes the CD image -- a Red Book BIN
// (44.1 kHz / 16-bit, dithered, every track on a whole CD frame) with its CUE
// sheet (track and index points, the pregaps, ISRCs, CD-Text titles) for CD
// burners, the DDP 2.00 master for the plant (src/Ddp.h), and a WAV per track.
// The window shows the running times and the total, against the CD's 79:57.
namespace AlbumAssembly
{
    struct Song
    {
        juce::File file;
        juce::String title, performer, isrc;
        double gapBefore = 2.0;   // seconds of silence before it (the first: the CD's own 2 s pregap at least)
    };

    struct Album
    {
        juce::String title, artist, upc;
        std::vector<Song> songs;
    };

    // CD frames: 75 a second, 588 stereo samples each.
    constexpr int samplesPerFrame = 588;
    juce::String msf (juce::int64 frames);   // "mm:ss:ff"

    // Writes <name>.bin + <name>.cue (and <name> - NN Title.wav per song) into `folder`. "" or the error.
    juce::String exportImage (const Album&, const juce::File& folder, const juce::String& name, juce::StringArray* log = nullptr);

    void showWindow();

    // --batch album: three made-up songs (one at 48 kHz mono) with gaps 2, 0 and 1.5 s, exported and read back.
    juce::String test (const juce::File& folder);
}
