#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Logic's Session Players beside the Drummer: a Bass Player, a Keyboard
// Player and (Logic 12's) a Synth Player -- pads, arps and synth basses --
// whose regions play themselves from the song's chords (the Chord
// track; a I-V-vi-IV in C is written there if it has none). Each region
// keeps a style, Logic's XY pad (simple <-> complex, soft <-> loud), an
// octave and a take number; its notes are ordinary MIDI -- written again
// when the settings change -- played by ToneMatic Instruments (the Sound
// Library's finger bass / grand piano when downloaded).
namespace SessionPlayers
{
    enum class Player { bass, keys, synth };

    const juce::StringArray& styleNames (Player);

    struct Settings
    {
        Player player = Player::bass;
        int style = 0;
        float complexity = 0.4f;    // 0 simple .. 1 complex   (the pad's x)
        float loudness = 0.6f;      // 0 soft   .. 1 loud      (the pad's y)
        int octave = 0;             // -1 lower, +1 higher
        int variation = 1;          // a different take of the same choices

        void writeTo (juce::ValueTree& clipState, juce::UndoManager*) const;
        static Settings readFrom (const juce::ValueTree& clipState);
    };

    // True if the clip is a Bass / Keyboard Player region.
    bool isPlayerClip (const te::Clip&);

    // Writes the region's notes from its settings and the chords under it
    // (replacing what's there), as one undoable step.
    void generate (te::MidiClip&, const Settings&);

    // A new "Bass Player" / "Keyboard Player" track with its instrument and
    // an 8-bar region from the bar at the playhead; returns it.
    te::AudioTrack* addTrack (te::Edit&, Player, te::TimePosition at, int bars = 8);

    // The player's window for a region (one at a time; reopening retargets it).
    void showEditor (te::MidiClip&);
    void closeEditor();
    juce::Image renderEditor (te::MidiClip&);   // (for tests)

    // --batch session-players: every style over Am-F-C-G, checked against the chords.
    juce::String test (te::Edit&);
}
