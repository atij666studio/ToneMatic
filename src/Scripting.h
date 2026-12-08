#pragma once

#include <JuceHeader.h>

namespace te = tracktion;
class ActionList;

// Reaper-style scripting and custom actions, in Lua 5.4 (third_party/lua).
// Scripts live in %APPDATA%/Tonematic/Scripts (*.lua); each is an action
// ("script:<file name>") in the Scripts menu and the Actions window, so it
// can have a shortcut. A custom action is a script made by the New Custom
// Action dialog: a list of existing actions run in order. Every script runs
// as one undo step. The API, a table called `tm`:
//
//   tm.action (id)                 run any ToneMatic action ("play", "newTracks"...)
//   tm.message (text)              show a message in the status line
//   tm.tracks ()                   number of tracks
//   tm.name (i) / tm.setName (i, s)              track i (1-based)
//   tm.volume (i) / tm.setVolume (i, dB)
//   tm.pan (i) / tm.setPan (i, -1..1)
//   tm.mute (i [, on]) / tm.solo (i [, on])      read, or set when `on` is given
//   tm.addTrack ([name])           a new audio track; returns its number
//   tm.selected ()                 the selected tracks' numbers, as a list
//   tm.clips (i)                   number of clips on track i
//   tm.clip (i, c)                 {name, start, length} of clip c (seconds)
//   tm.addNote (i, c, pitch, beat, lengthBeats, velocity)   into a MIDI clip
//   tm.play () / tm.stop () / tm.position () / tm.setPosition (seconds)
//   tm.tempo () / tm.setTempo (bpm)
//
//   Plugins on track i, numbered f from 1 in signal order (as the chain list shows them):
//   tm.fxCount (i) / tm.fxName (i, f)
//   tm.addFX (i, name [, position])  by its name in the Plugin Browser ("ToneMatic Delay", "Density")
//                                  or key ("aw:Density"); returns its number
//   tm.removeFX (i, f) / tm.moveFX (i, f, to) / tm.openFX (i, f) / tm.renameFX (i, f [, name])
//   tm.fxEnabled (i, f [, on])     read, or switch on / bypass
//   tm.audition (i, f) / tm.audition (i)         just that one on / everything back
//   tm.fxParams (i, f)             the parameters' names, as a list
//   tm.fxParam (i, f, p [, value]) read, or set, a parameter (p: its number or name) in its own units
//   tm.fxParamText (i, f, p)       its value as the plugin shows it ("-6.0 dB")
//   tm.fxParamRange (i, f, p)      its lowest and highest values
//   tm.loadChain (i, name) / tm.saveChain (i, name)   .tonechain files in the FX Chains folder
//
//   tm.markers () / tm.marker (m)  {name, time}, from 1 in time order
//   tm.addMarker (seconds [, name]) / tm.removeMarker (m)
//   tm.moveClip (i, c, seconds) / tm.setClipLength (i, c, seconds) / tm.setClipName (i, c, name)
//   tm.splitClip (i, c, seconds)   returns the right-hand part's number
//   tm.deleteClip (i, c)
//   print (...)                    to the status line (and the script's log)
namespace Scripting
{
    struct Context
    {
        te::Edit* edit = nullptr;
        const ActionList* actions = nullptr;
        std::function<juce::Array<te::Track*>()> selectedTracks;
        std::function<void (const juce::String&)> status;
    };

    juce::File getScriptsFolder();     // made (with examples) the first time
    juce::Array<juce::File> getScripts();

    // Runs a script's text; returns "" or the error. `log` gets what it prints.
    juce::String run (const juce::String& code, const juce::String& name, Context&, juce::String* log = nullptr);
    juce::String runFile (const juce::File&, Context&, juce::String* log = nullptr);

    // A custom action: a script that runs these actions in order.
    juce::File makeCustomAction (const juce::String& name, const juce::StringArray& actionIds);
}
