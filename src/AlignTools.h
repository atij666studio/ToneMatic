#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Built-in alignment (Sound Radix Auto-Align, Synchro Arts VocAlign, PT's
// Beat Detective), each one undo step and adjustable afterwards:
//
//  - Phase Align: tracks recording one source with several mics (kick in /
//    out, snare top / bottom, overheads, a DI and its amp) lined up with a
//    reference track -- the time offset and polarity measured by
//    cross-correlation, then set on each track's Ø and delay (TrackAlign.h).
//
//  - Align to Guide: a double, a backing vocal or a doubled guitar part
//    matched to the timing of a guide track -- the two compared moment by
//    moment by their spectra and lined up by dynamic time warping, the result
//    written as warp markers (WarpMarkers.h) that can still be dragged.
//
//  - Quantize Together: a multi-mic drum recording quantized to the grid as
//    one -- the hits found in all the tracks together and every track warped
//    the same way, so the mics stay in phase with each other.
namespace AlignTools
{
    struct PhaseResult
    {
        juce::String track;
        double offsetMs = 0.0;   // how late it was against the reference (+ = later)
        bool flipped = false;
        float correlation = 0.0f;
        bool applied = false;
    };

    // Each track lined up with `reference` (searching +-maxMs); sets Ø and delay. One undo step.
    std::vector<PhaseResult> phaseAlign (te::AudioTrack& reference, const juce::Array<te::AudioTrack*>& tracks, double maxMs = 30.0);
    void showPhaseAlignResult (const juce::String& reference, const std::vector<PhaseResult>&);

    // The clip's timing matched to the guide track's (tightness 0..1). Markers placed; empty or an error.
    juce::String alignToGuide (te::AudioClipBase& clip, te::AudioTrack& guide, double tightness = 1.0, int* markersPlaced = nullptr,
                              bool renderNow = false);   // (else the warped audio is made in the background)
    void showAlignToGuideDialog (te::AudioClipBase&);

    // Every clip on the tracks quantized with the same warp (the hits found in
    // their sum). `snap`: an edit time -> its grid line. Hits found.
    int quantizeTogether (const juce::Array<te::AudioTrack*>&, std::function<double (double)> snap, double strength = 1.0, bool renderNow = false);

    // --batch align: phase (a delayed, flipped copy found and fixed), guide
    // (a sloppy double brought onto the guide), together (two mics quantized
    // with their offset kept).
    juce::String test (te::Edit&, const juce::File& folder);
}
