#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// MIDI Learn (Logic's Learn Mode, Reaper's "Learn", PT's MIDI controller
// assignment): any automatable parameter -- a track's fader or pan, a send,
// a plugin knob -- follows a knob, fader or the pitch wheel on a MIDI
// controller. Arm a parameter (right-click its control > MIDI Learn), move a
// control on the controller, done. Mappings are saved with the session
// (Window > MIDI Learn Mappings lists and removes them).
//
// Messages come from every hardware MIDI input (Tracktion's
// PhysicalMidiInputDevice listeners, on the MIDI thread), are queued, and are
// applied on the message thread ~60 times a second (only the latest value per
// control). Mapped controller messages still reach the tracks, as in Reaper.
namespace MidiLearn
{
    struct Mapping
    {
        int channel = 0;          // 1-16
        int controller = 0;       // CC number, or pitchWheel
        juce::String pluginID, paramID;
        juce::String describe (te::Edit&) const;
    };

    constexpr int pitchWheel = 128;

    // The session the controllers act on (MainComponent calls this on each session change).
    void setEdit (te::Engine&, te::Edit*);

    // The next controller moved maps to this parameter. onLearnt (message thread)
    // gets a description, e.g. "CC 7 (ch 1) -> Audio 1: Volume".
    void arm (te::AutomatableParameter&, std::function<void (juce::String)> onLearnt = {});
    void disarm();
    bool isArmed();
    juce::String getArmedName();

    juce::Array<Mapping> getMappings (te::Edit&);
    void removeMapping (te::Edit&, int index);
    void removeMappingsFor (te::AutomatableParameter&);
    bool isMapped (te::AutomatableParameter&);

    // Adds "MIDI Learn" / "Forget MIDI Control" for a parameter to a menu.
    void addToMenu (juce::PopupMenu&, te::AutomatableParameter&);

    // A message as if a controller had sent it (tests; the MIDI thread path otherwise).
    void handleMessage (const juce::MidiMessage&);
    void applyPendingNow();   // tests: apply queued values without waiting for the timer

    void showMappingsWindow (te::Edit&);
}
