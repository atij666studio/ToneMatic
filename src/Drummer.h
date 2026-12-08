#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The Drummer (Logic's Drummer / Session Players): a drum track whose
// regions play themselves from a few musical choices instead of notes --
// a style, Logic's XY pad (simple <-> complex, soft <-> loud), fills,
// swing, hats or ride, half-time, a variation number -- and can follow
// another track's hits with the kick (as Logic's Drummer follows the bass).
// The region is ordinary MIDI on General MIDI drum notes (the built-in kit,
// or Superior Drummer / EZdrummer / any GM kit), so it can be edited like
// any other; its settings stay on the region, and changing them in the
// Drummer window writes it again.
namespace Drummer
{
    enum class Style { rock, metal, pop, funk, hipHop, shuffle, punk, ballad, disco, reggae, numStyles };

    const juce::StringArray& styleNames();

    struct Settings
    {
        Style style = Style::rock;
        float complexity = 0.4f;    // 0 simple .. 1 complex   (the XY pad's x)
        float loudness = 0.55f;     // 0 soft   .. 1 loud      (the XY pad's y)
        float fills = 0.5f;         // 0 none   .. 1 busy, long fills
        float swing = 0.0f;         // 0 straight .. 1 heavy (16ths)
        bool ride = false;          // ride cymbal instead of hi-hat
        bool halfTime = false;
        int fillEvery = 4;          // bars: 4 or 8
        int variation = 1;          // a different take of the same choices
        juce::String followTrack;   // a track's id: the kick follows its hits ("" = off)
        int kit = -1;               // DrumKit's kit (-1: the one that suits the style)

        void writeTo (juce::ValueTree& clipState, juce::UndoManager*) const;
        static Settings readFrom (const juce::ValueTree& clipState);
    };

    // The built-in kit that suits a style (DrumKit::kits).
    int kitForStyle (Style);

    // The track's first Drummer region, or nullptr.
    te::MidiClip* findRegion (te::Track&);

    // The Drum Kit insert's window: the ten kits as lit keys, and Open Drummer
    // when the track has a Drummer region.
    std::unique_ptr<te::Plugin::EditorComponent> createKitEditor (te::Plugin& drumKit);

    // True if the clip is a Drummer region.
    bool isDrummerClip (const te::Clip&);

    // Writes the region's notes from its settings (replacing what's there),
    // as one undoable step.
    void generate (te::MidiClip&, const Settings&);

    // A new "Drummer" track with the drum kit and an 8-bar Drummer region from
    // the bar at the playhead; returns it (nullptr if it couldn't).
    te::AudioTrack* addDrummerTrack (te::Edit&, te::TimePosition at, int bars = 8);

    // The Drummer window for a region (one at a time; reopening retargets it).
    void showEditor (te::MidiClip&);
    void closeEditor();
    juce::Image renderEditor (te::MidiClip&);   // (for tests)

    // --batch drummer: every style generated, checked and described.
    juce::String test (te::Edit&);
}
