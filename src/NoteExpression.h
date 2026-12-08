#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// MPE -- per-note pitch bend, pressure and slide (Roli Seaboard, Linnstrument,
// Osmose, Continuum, Sensel...), on Tracktion's note expression: each note
// keeps its own curves (points at beats from the note's start), and a clip in
// MPE mode plays every note on its own channel (2-15) with its curves. A MIDI
// input marked as an MPE controller records into them (MidiInputs / Options >
// MPE Controllers); the MIDI editor's bottom lane edits them (Note Pitch Bend,
// Note Pressure, Note Slide).
namespace NoteExpression
{
    enum Kind { bend = 0, pressure, slide };

    inline juce::Identifier idOf (Kind k)   { return k == bend ? te::IDs::PITCHBEND : k == pressure ? te::IDs::PRESSURE : te::IDs::TIMBRE; }
    inline juce::String nameOf (Kind k)     { return k == bend ? "Note Pitch Bend (MPE)" : k == pressure ? "Note Pressure (MPE)" : "Note Slide (MPE)"; }

    // What can be stored: semitones for bend (MPE's member channels bend +-48),
    // 0..1 otherwise; and the resting value.
    inline float minOf (Kind k)       { return k == bend ? -48.0f : 0.0f; }
    inline float maxOf (Kind k)       { return k == bend ? 48.0f : 1.0f; }
    inline float restingOf (Kind k)   { return k == slide ? (float) te::MidiList::defaultInitialTimbreValue : 0.0f; }

    struct Point
    {
        double beat;   // from the note's start
        float value;
        juce::ValueTree state;
    };

    inline std::vector<Point> pointsOf (const te::MidiNote& note, Kind k)
    {
        std::vector<Point> points;

        for (auto child : note.state)
            if (child.hasType (idOf (k)))
                points.push_back ({ (double) child[te::IDs::b], (float) child[te::IDs::v], child });

        std::sort (points.begin(), points.end(), [] (const Point& a, const Point& b) { return a.beat < b.beat; });
        return points;
    }

    inline bool hasAny (const te::MidiNote& note, Kind k)   { return note.state.getChildWithName (idOf (k)).isValid(); }

    // A point (undoable), kept in time order among the note's others.
    inline juce::ValueTree addPoint (te::MidiNote& note, Kind k, double beatFromStart, float value, juce::UndoManager* um)
    {
        juce::ValueTree p (idOf (k));
        p.setProperty (te::IDs::b, juce::jmax (0.0, beatFromStart), nullptr);
        p.setProperty (te::IDs::v, juce::jlimit (minOf (k), maxOf (k), value), nullptr);

        int index = 0;

        for (; index < note.state.getNumChildren(); ++index)
        {
            auto c = note.state.getChild (index);

            if (c.hasType (idOf (k)) && (double) c[te::IDs::b] > beatFromStart)
                break;
        }

        note.state.addChild (p, index, um);
        return p;
    }

    inline void removePoint (te::MidiNote& note, const juce::ValueTree& point, juce::UndoManager* um)
    {
        note.state.removeChild (point, um);
    }

    // The Pencil over a note: its points of this kind between two beats (from
    // its start) replaced by one every `step` beats, valued along the stroke.
    inline int draw (te::MidiNote& note, Kind k, double fromBeat, double toBeat, std::function<float (double)> valueAt,
                     juce::UndoManager* um, double step = 1.0 / 32.0)
    {
        const double length = note.getLengthBeats().inBeats();
        fromBeat = juce::jlimit (0.0, length, fromBeat);
        toBeat = juce::jlimit (0.0, length, toBeat);

        if (toBeat < fromBeat)
            std::swap (fromBeat, toBeat);

        for (auto& p : pointsOf (note, k))
            if (p.beat >= fromBeat - 1.0e-6 && p.beat <= toBeat + 1.0e-6)
                removePoint (note, p.state, um);

        int added = 0;
        const double first = std::ceil (fromBeat / step - 1.0e-6) * step, last = toBeat;

        for (double b = first; b <= last + 1.0e-6; b += step, ++added)
            addPoint (note, k, b, valueAt (b), um);

        if (added == 0)   // (inside one step: the nearest)
        {
            addPoint (note, k, fromBeat, valueAt (fromBeat), um);
            added = 1;
        }

        return added;
    }

    inline bool clipHasExpression (te::MidiClip& clip)
    {
        for (auto* n : clip.getSequence().getNotes())
            if (n->state.getNumChildren() > 0)
                return true;

        return false;
    }

    // A clip with per-note expression plays it: MPE mode on (a clip recorded
    // from an MPE controller, or drawn into).
    inline void useMpeWhereThereIsExpression (te::Edit& edit)
    {
        for (auto* t : te::getAudioTracks (edit))
            for (auto* c : t->getClips())
                if (auto* mc = dynamic_cast<te::MidiClip*> (c); mc != nullptr && ! mc->getMPEMode() && clipHasExpression (*mc))
                    mc->setMPEMode (true);
    }

    //==============================================================================
    // MIDI inputs that are MPE controllers: they record into note expression.
    // Known ones (by name) are marked when first seen; any can be marked.
    inline bool looksLikeMpeController (const juce::String& name)
    {
        for (auto* known : { "Seaboard", "LUMI", "Linnstrument", "LinnStrument", "Osmose", "Continuum", "ContinuuMini", "Sensel",
                             "Joue", "Joué", "MPE", "Erae", "Push 3", "Striso", "Hakenaudio", "Eigenharp", "Roli", "ROLI" })
            if (name.containsIgnoreCase (known))
                return true;

        return false;
    }

    inline void setMpeController (te::MidiInputDevice& input, bool isMpe)
    {
        input.recordToNoteAutomation = isMpe;
        input.saveProps();
    }

    inline void markKnownControllers (te::Engine& engine)
    {
        for (auto& d : engine.getDeviceManager().getMidiInDevices())
            if (auto* in = dynamic_cast<te::PhysicalMidiInputDevice*> (d.get()); in != nullptr && looksLikeMpeController (in->getName()) && ! in->recordToNoteAutomation)
                setMpeController (*in, true);
    }

    // Options > MPE Controllers: tick the MIDI inputs that send MPE.
    void showControllersDialog (te::Engine&);

    // --batch mpe: an MPE performance recorded into a clip, played back as MPE,
    // drawn into and undone.
    juce::String test (te::Edit&);
}
