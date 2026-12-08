#pragma once

#include <JuceHeader.h>
#include <numeric>
#include <optional>

namespace te = tracktion;

// The song's chords (Logic's Chord Track, Pro Tools' chord symbols): a
// list of chord symbols on the timeline, shown in the ruler's Chords lane.
// Stored in the session, undoable:
//   <TONEMATIC_CHORDS> <CHORD beat="8.0" root="9" quality="m7"/> ... </...>
// A chord lasts until the next one. Besides typing them in, chords can be
// detected from a MIDI clip, and a MIDI clip can be made from them
// (block chords or one per beat, with a bass note) to sketch a song fast.
namespace ChordTrack
{
    inline const juce::Identifier chordsType { "TONEMATIC_CHORDS" }, chordType { "CHORD" },
                                  beatProp { "beat" }, rootProp { "root" }, qualityProp { "quality" };

    struct Quality { const char* suffix; std::vector<int> intervals; };

    // Most common first: detection prefers earlier entries on a tie.
    inline const std::vector<Quality>& getQualities()
    {
        static const std::vector<Quality> q =
        {
            { "",     { 0, 4, 7 } },
            { "m",    { 0, 3, 7 } },
            { "7",    { 0, 4, 7, 10 } },
            { "maj7", { 0, 4, 7, 11 } },
            { "m7",   { 0, 3, 7, 10 } },
            { "sus4", { 0, 5, 7 } },
            { "sus2", { 0, 2, 7 } },
            { "6",    { 0, 4, 7, 9 } },
            { "m6",   { 0, 3, 7, 9 } },
            { "add9", { 0, 4, 7, 2 } },
            { "9",    { 0, 4, 7, 10, 2 } },
            { "m9",   { 0, 3, 7, 10, 2 } },
            { "dim",  { 0, 3, 6 } },
            { "m7b5", { 0, 3, 6, 10 } },
            { "dim7", { 0, 3, 6, 9 } },
            { "aug",  { 0, 4, 8 } },
            { "5",    { 0, 7 } },
        };

        return q;
    }

    inline const Quality* findQuality (const juce::String& suffix)
    {
        for (auto& q : getQualities())
            if (suffix == q.suffix)
                return &q;

        return nullptr;
    }

    inline juce::String getNoteName (int pitchClass)
    {
        static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        return names[((pitchClass % 12) + 12) % 12];
    }

    struct Chord
    {
        double beat = 0.0;
        int root = 0;           // pitch class, 0 = C
        juce::String quality;   // a suffix from getQualities()

        juce::String getName() const   { return getNoteName (root) + quality; }

        std::vector<int> getPitchClasses() const
        {
            std::vector<int> pcs;

            if (auto* q = findQuality (quality))
                for (auto i : q->intervals)
                    pcs.push_back ((root + i) % 12);

            return pcs;
        }
    };

    // "Am7", "c#", "Bbmaj7", "F#m7b5", "Gsus4", "Dmin", "Emaj", "C-7"...;
    // false if it isn't a chord this knows.
    inline bool parse (juce::String text, int& root, juce::String& quality)
    {
        text = text.trim().removeCharacters (" ");

        if (text.isEmpty())
            return false;

        static const int letterPcs[] = { 9, 11, 0, 2, 4, 5, 7 }; // A..G
        auto letter = juce::CharacterFunctions::toUpperCase (text[0]);

        if (letter < 'A' || letter > 'G')
            return false;

        root = letterPcs[letter - 'A'];
        int i = 1;

        for (; i < text.length(); ++i)
        {
            if (text[i] == '#')                  root = (root + 1) % 12;
            else if (text[i] == 'b' && i == 1)   root = (root + 11) % 12;
            else                                 break;
        }

        auto suffix = text.substring (i);

        // Common spellings.
        if (suffix == "maj" || suffix == "M")                      suffix = "";
        else if (suffix == "min" || suffix == "-")                 suffix = "m";
        else if (suffix == "min7" || suffix == "-7")               suffix = "m7";
        else if (suffix == "M7" || suffix == "Maj7" || suffix == "^7")  suffix = "maj7";
        else if (suffix == "o")                                    suffix = "dim";
        else if (suffix == "o7")                                   suffix = "dim7";
        else if (suffix == "min7b5")                               suffix = "m7b5";
        else if (suffix == "+")                                    suffix = "aug";
        else if (suffix == "sus")                                  suffix = "sus4";

        if (findQuality (suffix) == nullptr)
            return false;

        quality = suffix;
        return true;
    }

    //==============================================================================
    inline juce::ValueTree getState (te::Edit& edit)
    {
        return edit.state.getOrCreateChildWithName (chordsType, nullptr);
    }

    // Sorted by beat.
    inline std::vector<Chord> getChords (te::Edit& edit)
    {
        std::vector<Chord> chords;

        for (auto v : edit.state.getChildWithName (chordsType))
            if (v.hasType (chordType))
                chords.push_back ({ (double) v[beatProp], (int) v[rootProp], v[qualityProp].toString() });

        std::stable_sort (chords.begin(), chords.end(), [] (auto& a, auto& b) { return a.beat < b.beat; });
        return chords;
    }

    inline juce::ValueTree findChordState (te::Edit& edit, double beat)
    {
        for (auto v : edit.state.getChildWithName (chordsType))
            if (v.hasType (chordType) && std::abs ((double) v[beatProp] - beat) < 1.0e-6)
                return v;

        return {};
    }

    // Adds a chord, replacing any already at that beat.
    inline void setChord (te::Edit& edit, const Chord& c)
    {
        auto* um = &edit.getUndoManager();

        if (auto existing = findChordState (edit, c.beat); existing.isValid())
        {
            existing.setProperty (rootProp, c.root, um);
            existing.setProperty (qualityProp, c.quality, um);
            return;
        }

        juce::ValueTree v (chordType, { { beatProp, c.beat }, { rootProp, c.root }, { qualityProp, c.quality } });
        getState (edit).appendChild (v, um);
    }

    inline void removeChord (te::Edit& edit, double beat)
    {
        if (auto v = findChordState (edit, beat); v.isValid())
            v.getParent().removeChild (v, &edit.getUndoManager());
    }

    inline void moveChord (te::Edit& edit, double fromBeat, double toBeat)
    {
        if (std::abs (fromBeat - toBeat) < 1.0e-6)
            return;

        auto v = findChordState (edit, fromBeat);

        if (! v.isValid())
            return;

        removeChord (edit, toBeat); // whatever was already there gives way
        v.setProperty (beatProp, toBeat, &edit.getUndoManager());
    }

    inline void clearRange (te::Edit& edit, double startBeat, double endBeat)
    {
        for (auto& c : getChords (edit))
            if (c.beat >= startBeat - 1.0e-6 && c.beat < endBeat - 1.0e-6)
                removeChord (edit, c.beat);
    }

    // The chord sounding at a beat, or nullptr-like (empty optional).
    inline std::optional<Chord> getChordAt (te::Edit& edit, double beat)
    {
        std::optional<Chord> result;

        for (auto& c : getChords (edit))
            if (c.beat <= beat + 1.0e-6)
                result = c;

        return result;
    }

    //==============================================================================
    // Names the chord in a weighted pitch-class profile (or returns false
    // if nothing fits). Weights are note durations, the lowest note counting
    // extra so inversions still find the right root.
    inline bool identify (const std::array<double, 12>& weights, int bassPc, int& root, juce::String& quality)
    {
        auto total = std::accumulate (weights.begin(), weights.end(), 0.0);

        if (total <= 0.0)
            return false;

        double bestScore = -1.0e9;
        auto& qualities = getQualities();

        for (int r = 0; r < 12; ++r)
        {
            for (int qi = 0; qi < (int) qualities.size(); ++qi)
            {
                auto& q = qualities[(size_t) qi];
                double inside = 0.0;
                int missing = 0;

                for (auto i : q.intervals)
                {
                    auto w = weights[(size_t) ((r + i) % 12)];
                    inside += w;

                    if (w <= 0.0)
                        ++missing;
                }

                // Notes in the chord count for it, notes outside against it,
                // chord tones that aren't there cost a little (fifths are
                // often left out), bigger chords need to earn their extra notes.
                auto score = inside - 1.2 * (total - inside) - missing * total * 0.35
                               - (double) q.intervals.size() * total * 0.02 - qi * total * 0.001;

                if (r == bassPc)
                    score += total * 0.15;

                if (score > bestScore)
                {
                    bestScore = score;
                    root = r;
                    quality = q.suffix;
                }
            }
        }

        return bestScore > 0.0;
    }

    // Detects the chords a MIDI clip plays, one per `stepBeats` (a bar by
    // default), merging repeats. Returns how many chord changes it wrote.
    inline int detectFromClip (te::MidiClip& clip, double stepBeats = 0.0)
    {
        auto& edit = clip.edit;
        auto& ts = edit.tempoSequence;
        auto clipStart = clip.getPosition().getStart();
        auto clipStartBeat = ts.toBeats (clipStart).inBeats();
        auto clipEndBeat = ts.toBeats (clip.getPosition().getEnd()).inBeats();

        if (stepBeats <= 0.0)
        {
            auto& sig = ts.getTimeSigAt (clipStart);
            stepBeats = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
        }

        // Session beat of a note's content beat.
        auto contentToSession = [&] (double contentBeat)
        {
            return clipStartBeat + contentBeat - clip.getContentBeatAtTime (clipStart).inBeats();
        };

        clearRange (edit, clipStartBeat, clipEndBeat);

        int written = 0;
        juce::String lastName;

        for (auto windowStart = clipStartBeat; windowStart < clipEndBeat - 1.0e-6; windowStart += stepBeats)
        {
            auto windowEnd = juce::jmin (clipEndBeat, windowStart + stepBeats);
            std::array<double, 12> weights {};
            int lowest = 128;

            for (auto* n : clip.getSequence().getNotes())
            {
                auto s = juce::jmax (windowStart, contentToSession (n->getStartBeat().inBeats()));
                auto e = juce::jmin (windowEnd, contentToSession (n->getEndBeat().inBeats()));

                if (e > s)
                {
                    weights[(size_t) (n->getNoteNumber() % 12)] += e - s;
                    lowest = juce::jmin (lowest, n->getNoteNumber());
                }
            }

            int root = 0;
            juce::String quality;

            if (! identify (weights, lowest < 128 ? lowest % 12 : -1, root, quality))
            {
                lastName = {};
                continue;
            }

            Chord c { windowStart, root, quality };

            if (c.getName() != lastName)
            {
                setChord (edit, c);
                ++written;
                lastName = c.getName();
            }
        }

        return written;
    }

    //==============================================================================
    // A playable voicing: chord tones as close as possible around middle C
    // (smooth from one chord to the next), plus the root an octave or two below.
    inline std::vector<int> voice (const Chord& c, int bassOctaveNote = 36, int centre = 62)
    {
        std::vector<int> notes;

        for (auto pc : c.getPitchClasses())
        {
            // The nearest note of this pitch class to the centre.
            auto n = centre - ((centre - pc) % 12 + 12) % 12;

            if (centre - n > 6)
                n += 12;

            notes.push_back (n);
        }

        std::sort (notes.begin(), notes.end());
        notes.erase (std::unique (notes.begin(), notes.end()), notes.end());

        if (bassOctaveNote > 0)
            notes.insert (notes.begin(), bassOctaveNote + ((c.root - bassOctaveNote) % 12 + 12) % 12);

        return notes;
    }

    enum class Pattern { pad, beats, eighths };

    // Writes the chords between two session beats into a new MIDI clip on
    // the track; returns it (or nullptr if there were no chords there).
    inline te::MidiClip* createClipFromChords (te::AudioTrack& track, double startBeat, double endBeat, Pattern pattern, bool withBass)
    {
        auto& edit = track.edit;
        auto& ts = edit.tempoSequence;
        auto chords = getChords (edit);

        // The chord already sounding at the start counts from the start.
        std::vector<Chord> inRange;

        for (size_t i = 0; i < chords.size(); ++i)
        {
            auto next = i + 1 < chords.size() ? chords[i + 1].beat : endBeat;

            if (next > startBeat + 1.0e-6 && chords[i].beat < endBeat - 1.0e-6)
                inRange.push_back ({ juce::jmax (startBeat, chords[i].beat), chords[i].root, chords[i].quality });
        }

        if (inRange.empty())
            return nullptr;

        te::TimeRange range (ts.toTime (te::BeatPosition::fromBeats (startBeat)), ts.toTime (te::BeatPosition::fromBeats (endBeat)));
        auto clip = track.insertMIDIClip ("Chords", range, nullptr);

        if (clip == nullptr)
            return nullptr;

        auto* um = &edit.getUndoManager();
        auto& seq = clip->getSequence();
        auto contentStart = clip->getContentBeatAtTime (range.getStart()).inBeats();

        for (size_t i = 0; i < inRange.size(); ++i)
        {
            auto& c = inRange[i];
            auto end = i + 1 < inRange.size() ? inRange[i + 1].beat : endBeat;
            auto notes = voice (c, withBass ? 36 : 0);
            auto step = pattern == Pattern::pad ? end - c.beat : pattern == Pattern::beats ? 1.0 : 0.5;

            for (auto t = c.beat; t < end - 1.0e-6; t += step)
            {
                auto length = juce::jmin (step, end - t);

                for (size_t k = 0; k < notes.size(); ++k)
                {
                    // The bass holds the whole chord in the rhythmic patterns.
                    auto isBass = withBass && k == 0;

                    if (isBass && t > c.beat + 1.0e-6)
                        continue;

                    seq.addNote (notes[k], te::BeatPosition::fromBeats (contentStart + t - startBeat),
                                 te::BeatDuration::fromBeats ((isBass ? end - t : length) * 0.95),
                                 isBass ? 100 : (pattern == Pattern::pad ? 80 : 90), 0, um);
                }
            }
        }

        return clip.get();
    }
}
