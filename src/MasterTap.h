#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The very end of the session's output, after the master inserts and the
// master fader (EditNodeBuilder's last-stage hook), shared with the Master
// tab:
//  - copies what's played into a FIFO the Master tab's meters read
//    (only while someone is listening -- setAnalysing)
//  - plays a reference track *instead of* the mix while "B" is selected,
//    in step with the transport (for A/B comparisons), at a level the
//    Master tab sets (level matching)
// One tap for the app; install() once at startup.
namespace MasterTap
{
    void install();

    // --- metering -------------------------------------------------------
    void setAnalysing (bool);
    double getSampleRate();

    // Interleaved stereo frames played since the last call (up to maxFrames).
    int readFrames (float* interleavedStereo, int maxFrames);

    // A second, separate feed for the transport's loudness readout, so it
    // never takes audio from the Master tab's meters.
    void setGlancing (bool);
    int readGlanceFrames (float* interleavedStereo, int maxFrames);

    // --- printing the master (MasterPrint) -----------------------------------
    // Everything played goes to the writer (on its own thread) until stopCapture(), which finishes the file.
    void startCapture (std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>);
    void stopCapture();
    bool isCapturing();
    void captureForTest (const juce::AudioBuffer<float>&);   // (what the tap does with a block it plays)

    // --- reference track (A/B) --------------------------------------------
    // Takes audio already at getSampleRate() (MasterPanel resamples it).
    void setReference (std::shared_ptr<const juce::AudioBuffer<float>>);
    bool hasReference();
    void setPlayingReference (bool);   // B
    bool isPlayingReference();
    void setReferenceGain (float);
    void setReferencePosition (double seconds); // follow the transport
    double getReferencePosition();
    void setTransportPlaying (bool);
}
