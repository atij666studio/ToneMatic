#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Recording settings beyond arming and inputs (Options > Recording):
//  - The file format and bit depth new recordings are written in (WAV, AIFF,
//    FLAC; 16 / 24 / 32-bit float), for every audio input.
//  - The click's sounds: your own files for the accented and the other beats.
//  - Record Safe (PT): a track that can't be armed by accident (Ctrl+click its R).
//  - Low Latency Monitoring (Logic's Low Latency Mode): while recording through
//    plugins, the ones that delay the sound are bypassed on the armed tracks and
//    the master, and come back as they were when it's switched off.
//  - Recording time left on the session's drive, and a warning before
//    recording when it's short.
namespace RecordingOptions
{
    juce::StringArray getFormats (te::Engine&);
    juce::String getFormat (te::Engine&);
    juce::Array<int> getBitDepths (te::Engine&);   // for the format in use (32 = float)
    int getBitDepth (te::Engine&);
    void setFormat (te::Engine&, const juce::String& formatName);
    void setBitDepth (te::Engine&, int);

    // The click: "" for ToneMatic's own sounds.
    juce::String getClickFile (te::Engine&, bool accent);
    void setClickFile (te::Engine&, bool accent, const juce::File&);

    // Record Safe, kept on the track (undoable).
    bool isRecordSafe (const te::Track&);
    void setRecordSafe (te::Track&, bool);
    void styleArmButton (juce::Button&, const te::Track&);   // an R button: struck through and dim while safe

    // Low Latency Monitoring. Returns how many plugins it bypassed (on) or put back (off).
    bool isLowLatency (te::Edit&);
    int setLowLatency (te::Edit&, bool);
    int refreshLowLatency (te::Edit&);   // tracks armed since: theirs too

    // Minutes of recording left on the session's drive for the armed tracks
    // (at the device rate, the format's bit depth, stereo); -1 if unknown.
    double minutesLeft (te::Edit&);

    // The Options > Recording menu (format, bit depth, click sounds, low latency, time left).
    juce::PopupMenu createMenu (te::Edit&, std::function<void (const juce::String&)> status);

    // --batch recording-options: what each one does.
    juce::String runTest (te::Edit&);
}
