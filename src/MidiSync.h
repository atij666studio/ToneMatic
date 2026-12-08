#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Options > MIDI Sync Out (PT's Peripherals > Synchronization, Logic's MIDI
// Sync, Reaper's per-device clock / timecode): send MIDI clock (with song
// position, so a drum machine follows the tempo and where you start) and/or
// MIDI timecode (MTC, for video or another recorder) out of any MIDI output.
// Tracktion makes the messages; this switches them on per output (kept in
// the device settings) and rebuilds playback so they start at once.
namespace MidiSync
{
    struct Output
    {
        juce::String name;
        bool enabled, clock, timecode;
    };

    juce::Array<Output> getOutputs (te::Engine&);
    void setClock (te::Engine&, const juce::String& output, bool on);
    void setTimecode (te::Engine&, const juce::String& output, bool on);
    void setEnabled (te::Engine&, const juce::String& output, bool on);

    void showDialog (te::Engine&, std::function<void()> restartPlayback);

    // --batch midi-sync: each output's clock and timecode switched on and back off.
    juce::String test (te::Engine&);
}
