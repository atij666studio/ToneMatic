#include "MidiGenerators.h"
#include "pt/PTColours.h"
#include "SongKey.h"
#include "ChordTrack.h"

namespace MidiGenerators
{
namespace
{
    struct Note { double beat, length; int pitch, velocity; };

    struct Context
    {
        te::MidiClip& clip;
        te::Edit& edit;
        SongKey::Key key;
        double startBeat = 0.0, lengthBeats = 0.0, beatsPerBar = 4.0;
        juce::Random random;

        Context (te::MidiClip& c, int seed) : clip (c), edit (c.edit), random (seed * 7919 + 13)
        {
            key = SongKey::get (edit);

            if (! key.isSet())
                key = { 0, 0 };   // (C major when the song has no key)

            auto& ts = edit.tempoSequence;
            startBeat = ts.toBeats (c.getPosition().getStart()).inBeats();
            lengthBeats = ts.toBeats (c.getPosition().getEnd()).inBeats() - startBeat;
            auto& sig = ts.getTimeSigAt (c.getPosition().getStart());
            beatsPerBar = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
        }

        int bars() const   { return juce::jmax (1, (int) std::round (lengthBeats / beatsPerBar)); }

        // The chord sounding at a beat of the clip: the Chord track's, or the key's tonic triad.
        std::vector<int> chordAt (double clipBeat) const
        {
            if (auto c = ChordTrack::getChordAt (edit, startBeat + clipBeat))
                return c->getPitchClasses();

            std::vector<int> pcs;

            for (auto n : key.chordOn (0, false))
                pcs.push_back (n % 12);

            return pcs;
        }

        // Every note of the key in [low, high].
        std::vector<int> scaleNotes (int low, int high) const
        {
            std::vector<int> notes;

            for (int n = low; n <= high; ++n)
                if (key.contains (n))
                    notes.push_back (n);

            return notes;
        }

        int velocity (double clipBeat, int strong, int beat, int weak)
        {
            const bool onBar = std::abs (std::fmod (clipBeat, beatsPerBar)) < 1.0e-6;
            const bool onBeat = std::abs (clipBeat - std::round (clipBeat)) < 1.0e-6;
            return juce::jlimit (1, 127, (onBar ? strong : onBeat ? beat : weak) + random.nextInt ({ -6, 7 }));
        }
    };

    bool contains (const std::vector<int>& pcs, int note)   { return std::find (pcs.begin(), pcs.end(), note % 12) != pcs.end(); }

    // The note of `pool` nearest `pitch` whose pitch class is in `pcs`.
    int nearestIn (const std::vector<int>& pool, const std::vector<int>& pcs, int pitch)
    {
        int best = pitch, bestDistance = 1000;

        for (auto n : pool)
            if (contains (pcs, n) && std::abs (n - pitch) < bestDistance)
            {
                best = n;
                bestDistance = std::abs (n - pitch);
            }

        return best;
    }

    //==============================================================================
    std::vector<Note> melody (Context& c, const Settings& s)
    {
        const auto pool = c.scaleNotes (s.lowNote, s.highNote);

        if (pool.empty())
            return {};

        const int perBeat = juce::jmax (1, s.stepsPerBeat);
        const int unitBars = juce::jlimit (1, 4, s.motifBars);
        const int unitSteps = (int) (unitBars * c.beatsPerBar * perBeat);
        const double step = 1.0 / perBeat;

        // A unit's rhythm: onsets likelier on the bar and the beat.
        auto rhythm = [&]
        {
            std::vector<int> onsets { 0 };

            for (int i = 1; i < unitSteps; ++i)
            {
                double p = s.density * 0.75;

                if (i % (int) (c.beatsPerBar * perBeat) == 0)   p *= 2.0;
                else if (i % perBeat == 0)                      p *= 1.5;
                else if (perBeat == 4 && (i % 2) == 1)          p *= 0.5;

                if (c.random.nextDouble() < p)
                    onsets.push_back (i);
            }

            return onsets;
        };

        // Pitches walking the scale: steps (smoothness) or leaps, kept inside the range.
        int index = (int) pool.size() / 2;

        auto nextIndex = [&]
        {
            const int towardsMiddle = index < (int) pool.size() / 3 ? 1 : index > 2 * (int) pool.size() / 3 ? -1 : 0;
            int dir = towardsMiddle != 0 && c.random.nextDouble() < 0.6 ? towardsMiddle : (c.random.nextBool() ? 1 : -1);
            const int size = c.random.nextDouble() < s.smoothness ? (c.random.nextDouble() < 0.15 ? 0 : 1) : c.random.nextInt ({ 2, 5 });
            index = juce::jlimit (0, (int) pool.size() - 1, index + dir * size);
            return index;
        };

        struct Motif { std::vector<int> onsets; std::vector<int> degrees; };

        auto makeMotif = [&]
        {
            Motif m;
            m.onsets = rhythm();

            for (size_t i = 0; i < m.onsets.size(); ++i)
                m.degrees.push_back (nextIndex());

            return m;
        };

        // A then A' (its second half new), A, then B ending home -- in units of the motif's length.
        const auto a = makeMotif();
        std::vector<Note> notes;
        const int units = juce::jmax (1, c.bars() / unitBars);

        for (int u = 0; u < units; ++u)
        {
            Motif m = a;
            const bool last = u == units - 1;

            if (u % 4 == 1 || (last && units > 1))
            {
                const auto fresh = makeMotif();
                const int half = unitSteps / 2;
                m.onsets.clear();
                m.degrees.clear();

                for (size_t i = 0; i < a.onsets.size(); ++i)
                    if (a.onsets[i] < half) { m.onsets.push_back (a.onsets[i]); m.degrees.push_back (a.degrees[i]); }

                for (size_t i = 0; i < fresh.onsets.size(); ++i)
                    if (fresh.onsets[i] >= half) { m.onsets.push_back (fresh.onsets[i]); m.degrees.push_back (fresh.degrees[i]); }
            }

            for (size_t i = 0; i < m.onsets.size(); ++i)
            {
                const double beat = u * unitBars * c.beatsPerBar + m.onsets[i] * step;
                const int nextOnset = i + 1 < m.onsets.size() ? m.onsets[i + 1] : unitSteps;
                double length = (nextOnset - m.onsets[i]) * step;

                if (c.random.nextDouble() < 0.15 && length > step)
                    length = step;   // (now and then short)

                int pitch = pool[(size_t) juce::jlimit (0, (int) pool.size() - 1, m.degrees[i])];
                const bool strong = std::abs (beat - std::round (beat)) < 1.0e-6;

                // Chord tones on the beats; the very last note home.
                if (strong)
                    pitch = nearestIn (pool, c.chordAt (beat), pitch);

                if (last && i + 1 == m.onsets.size())
                {
                    pitch = nearestIn (pool, { c.key.root }, pitch);
                    length = unitBars * c.beatsPerBar - m.onsets[i] * step;
                }

                notes.push_back ({ beat, length * 0.95, pitch, c.velocity (beat, 96, 84, 70) });
            }
        }

        return notes;
    }

    std::vector<Note> rhythm (Context& c, const Settings& s)
    {
        std::vector<Note> notes;
        const auto hits = euclid (s.pulses, s.steps, s.rotation);
        const double step = c.beatsPerBar / juce::jmax (1, s.steps);

        for (int bar = 0; bar < c.bars(); ++bar)
            for (int i = 0; i < s.steps; ++i)
            {
                const double beat = bar * c.beatsPerBar + i * step;
                const bool hit = std::find (hits.begin(), hits.end(), i) != hits.end();

                if (hit)
                    notes.push_back ({ beat, step * 0.9, s.note, i == hits.front() ? 112 : 92 + c.random.nextInt ({ -6, 7 }) });
                else if (c.random.nextDouble() < s.density * 0.25)
                    notes.push_back ({ beat, step * 0.9, s.note, 42 + c.random.nextInt ({ 0, 12 }) });   // (a ghost)
            }

        return notes;
    }

    std::vector<Note> drums (Context& c, const Settings& s)
    {
        std::vector<Note> notes;
        const int steps = 16;
        const double step = c.beatsPerBar / steps;
        const auto kicks = euclid (3 + (int) std::round (s.density * 2.0), steps, 0);
        const auto hats = euclid (8 + (int) std::round (s.density * 8.0), steps, 0);

        for (int bar = 0; bar < c.bars(); ++bar)
        {
            const bool fill = bar == c.bars() - 1 && c.bars() > 1;

            for (int i = 0; i < steps; ++i)
            {
                const double beat = bar * c.beatsPerBar + i * step;
                auto has = [i] (const std::vector<int>& v) { return std::find (v.begin(), v.end(), i) != v.end(); };

                if (has (kicks) && ! (i == 4 || i == 12))
                    notes.push_back ({ beat, step, 36, i == 0 ? 115 : 98 });

                if (i == 4 || i == 12)
                    notes.push_back ({ beat, step, 38, 108 });
                else if (c.random.nextDouble() < s.density * 0.18 || (fill && i >= 12))
                    notes.push_back ({ beat, step, 38, fill && i >= 12 ? 70 + (i - 12) * 10 : 40 });   // (ghosts; a little fill at the end)

                if (has (hats))
                    notes.push_back ({ beat, step * 0.5, (fill && i == 14) ? 46 : 42, (i % 4 == 0 ? 92 : 68) + c.random.nextInt ({ -5, 6 }) });
            }
        }

        return notes;
    }

    std::vector<Note> chords (Context& c, const Settings&)
    {
        const auto& steps = SongKey::scales()[(size_t) juce::jlimit (0, (int) SongKey::scales().size() - 1, c.key.scale)].steps;
        const bool minorish = steps.size() >= 3 && steps[2] == 3;

        static const std::vector<std::vector<int>> majorProgressions { { 0, 4, 5, 3 }, { 5, 3, 0, 4 }, { 0, 5, 3, 4 }, { 1, 4, 0, 5 }, { 0, 3, 4, 3 }, { 3, 0, 4, 5 } };
        static const std::vector<std::vector<int>> minorProgressions { { 0, 5, 2, 6 }, { 0, 3, 4, 0 }, { 0, 6, 5, 6 }, { 0, 5, 3, 4 }, { 0, 2, 6, 3 } };
        const auto& options = minorish ? minorProgressions : majorProgressions;
        const auto& progression = options[(size_t) c.random.nextInt ((int) options.size())];

        ChordTrack::clearRange (c.edit, c.startBeat, c.startBeat + c.lengthBeats);
        std::vector<Note> notes;

        for (int bar = 0; bar < c.bars(); ++bar)
        {
            const int degree = progression[(size_t) (bar % (int) progression.size())] % (int) steps.size();
            const auto tones = c.key.chordOn (degree, false, 48);
            const int root = tones[0] % 12;
            const int third = (tones[1] - tones[0] + 12) % 12, fifth = (tones[2] - tones[0] + 12) % 12;
            const juce::String quality = third == 3 ? (fifth == 6 ? "dim" : "m") : (fifth == 8 ? "aug" : "");

            ChordTrack::Chord chord { c.startBeat + bar * c.beatsPerBar, root, quality };
            ChordTrack::setChord (c.edit, chord);

            for (auto n : ChordTrack::voice (chord))
                notes.push_back ({ bar * c.beatsPerBar, c.beatsPerBar * 0.98, n, 80 });
        }

        return notes;
    }

    std::vector<Note> arpeggio (Context& c, const Settings& s)
    {
        std::vector<Note> notes;
        const double step = 1.0 / juce::jmax (1, s.stepsPerBeat);
        const int count = (int) std::round (c.lengthBeats / step);
        int position = 0, direction = 1;
        std::vector<int> lastPcs;

        for (int i = 0; i < count; ++i)
        {
            const double beat = i * step;
            const auto pcs = c.chordAt (beat);

            if (pcs != lastPcs)
            {
                position = 0;
                direction = 1;
                lastPcs = pcs;
            }

            // The chord's notes over two octaves from the bottom of the range.
            std::vector<int> tones;

            for (int n = s.lowNote; n < s.lowNote + 24 && n <= 127; ++n)
                if (contains (pcs, n))
                    tones.push_back (n);

            if (tones.empty())
                continue;

            const int size = (int) tones.size();
            int index = 0;

            switch (s.arpPattern)
            {
                case 1:  index = size - 1 - position % size; break;
                case 2:
                    index = position;

                    if (position + direction >= size || position + direction < 0)
                        direction = -direction;

                    break;
                case 3:  index = c.random.nextInt (size); break;
                default: index = position % size; break;
            }

            notes.push_back ({ beat, step * 0.9, tones[(size_t) juce::jlimit (0, size - 1, index)], c.velocity (beat, 100, 88, 72) });
            position = s.arpPattern == 2 ? juce::jlimit (0, size - 1, position + direction) : position + 1;
        }

        return notes;
    }
}

juce::StringArray kindNames()   { return { "Melody", "Rhythm (Euclidean)", "Drum Groove", "Chords", "Arpeggio" }; }

std::vector<int> euclid (int pulses, int steps, int rotation)
{
    std::vector<int> hits;
    steps = juce::jmax (1, steps);
    pulses = juce::jlimit (0, steps, pulses);

    // Bresenham: a hit wherever the running total of pulses/steps crosses a whole number.
    for (int i = 0; i < steps; ++i)
        if ((i * pulses) % steps < pulses)
            hits.push_back (((i + rotation) % steps + steps) % steps);

    std::sort (hits.begin(), hits.end());
    return hits;
}

int generate (te::MidiClip& clip, const Settings& s)
{
    Context c (clip, s.seed);
    clip.edit.getUndoManager().beginNewTransaction ("Generate " + kindNames()[(int) s.kind]);

    std::vector<Note> notes;

    switch (s.kind)
    {
        case Kind::melody:   notes = melody (c, s); break;
        case Kind::rhythm:   notes = rhythm (c, s); break;
        case Kind::drums:    notes = drums (c, s); break;
        case Kind::chords:   notes = chords (c, s); break;
        case Kind::arpeggio: notes = arpeggio (c, s); break;
    }

    auto* um = &clip.edit.getUndoManager();
    auto& seq = clip.getSequence();
    seq.clear (um);
    const double offset = clip.getOffsetInBeats().inBeats();

    for (auto& n : notes)
        if (n.beat < c.lengthBeats - 1.0e-6)
            seq.addNote (juce::jlimit (0, 127, n.pitch), te::BeatPosition::fromBeats (n.beat + offset),
                         te::BeatDuration::fromBeats (juce::jmin (n.length, c.lengthBeats - n.beat)), n.velocity, 0, um);

    return seq.getNumNotes();
}

//==============================================================================
namespace
{
    Settings lastSettings;

    class Panel : public juce::Component
    {
    public:
        explicit Panel (te::MidiClip& c) : clip (&c)
        {
            s = lastSettings;

            for (auto* comp : std::initializer_list<juce::Component*> { &kind, &range, &grid, &arp, &density, &smoothness, &pulses, &generateButton, &newIdeaButton,
                                                                         &densityLabel, &smoothLabel, &pulsesLabel, &info })
                addAndMakeVisible (comp);

            kind.addItemList (kindNames(), 1);
            kind.setSelectedItemIndex ((int) s.kind, juce::dontSendNotification);
            range.addItemList ({ "Low (C2-C4)", "Middle (C4-G5)", "High (C5-C7)" }, 1);
            range.setSelectedItemIndex (s.lowNote < 48 ? 0 : s.lowNote >= 72 ? 2 : 1, juce::dontSendNotification);
            grid.addItemList ({ "8th notes", "16th notes" }, 1);
            grid.setSelectedItemIndex (s.stepsPerBeat == 2 ? 0 : 1, juce::dontSendNotification);
            arp.addItemList ({ "Up", "Down", "Up-Down", "Random" }, 1);
            arp.setSelectedItemIndex (s.arpPattern, juce::dontSendNotification);

            for (auto* slider : { &density, &smoothness, &pulses })
                slider->setSliderStyle (juce::Slider::LinearHorizontal), slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 20);

            density.setRange (0.0, 1.0, 0.01);
            density.setValue (s.density, juce::dontSendNotification);
            smoothness.setRange (0.0, 1.0, 0.01);
            smoothness.setValue (s.smoothness, juce::dontSendNotification);
            pulses.setRange (1, 16, 1);
            pulses.setValue (s.pulses, juce::dontSendNotification);
            densityLabel.setText ("Density", juce::dontSendNotification);
            smoothLabel.setText ("Steps / leaps", juce::dontSendNotification);
            pulsesLabel.setText ("Hits per bar", juce::dontSendNotification);

            kind.onChange = [this] { updateVisibility(); };
            generateButton.onClick = [this] { run(); };
            newIdeaButton.onClick = [this] { s.seed = juce::Random::getSystemRandom().nextInt ({ 1, 100000 }); run(); };
            updateVisibility();
            setSize (420, 230);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            auto row = [&r] { auto x = r.removeFromTop (24); r.removeFromTop (6); return x; };
            auto top = row();
            kind.setBounds (top.removeFromLeft (180));
            top.removeFromLeft (8);
            range.setBounds (top);
            auto second = row();
            grid.setBounds (second.removeFromLeft (180));
            second.removeFromLeft (8);
            arp.setBounds (second);
            auto d = row();
            densityLabel.setBounds (d.removeFromLeft (100));
            density.setBounds (d);
            auto sm = row();
            smoothLabel.setBounds (sm.removeFromLeft (100));
            smoothness.setBounds (sm);
            auto p = row();
            pulsesLabel.setBounds (p.removeFromLeft (100));
            pulses.setBounds (p);
            auto bottom = r.removeFromBottom (26);
            generateButton.setBounds (bottom.removeFromRight (100));
            bottom.removeFromRight (6);
            newIdeaButton.setBounds (bottom.removeFromRight (100));
            info.setBounds (bottom);
        }

    private:
        te::Clip::Ptr clip;
        Settings s;
        juce::ComboBox kind, range, grid, arp;
        juce::Slider density, smoothness, pulses;
        juce::Label densityLabel, smoothLabel, pulsesLabel, info;
        juce::TextButton generateButton { "Generate" }, newIdeaButton { "New Idea" };

        void updateVisibility()
        {
            const auto k = (Kind) kind.getSelectedItemIndex();
            smoothness.setVisible (k == Kind::melody);
            smoothLabel.setVisible (k == Kind::melody);
            pulses.setVisible (k == Kind::rhythm);
            pulsesLabel.setVisible (k == Kind::rhythm);
            arp.setVisible (k == Kind::arpeggio);
            range.setVisible (k == Kind::melody || k == Kind::arpeggio);
            grid.setVisible (k == Kind::melody || k == Kind::arpeggio);
        }

        void run()
        {
            auto* mc = dynamic_cast<te::MidiClip*> (clip.get());

            if (mc == nullptr)
                return;

            s.kind = (Kind) kind.getSelectedItemIndex();
            const int lows[] = { 36, 60, 72 }, highs[] = { 60, 79, 96 };
            s.lowNote = lows[juce::jlimit (0, 2, range.getSelectedItemIndex())];
            s.highNote = highs[juce::jlimit (0, 2, range.getSelectedItemIndex())];
            s.stepsPerBeat = grid.getSelectedItemIndex() == 0 ? 2 : 4;
            s.arpPattern = arp.getSelectedItemIndex();
            s.density = (float) density.getValue();
            s.smoothness = (float) smoothness.getValue();
            s.pulses = (int) pulses.getValue();
            lastSettings = s;
            const int n = generate (*mc, s);
            info.setText (juce::String (n) + " notes (idea " + juce::String (s.seed) + ")", juce::dontSendNotification);
        }
    };
}

void showDialog (te::MidiClip& clip)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new Panel (clip));
    o.dialogTitle = "Generate: " + clip.getName();
    o.dialogBackgroundColour = PT::panelBg;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

juce::String test (te::Edit& edit)
{
    juce::String report;
    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);
    const double bar = edit.tempoSequence.toTime (te::BeatPosition::fromBeats (4.0)).inSeconds();
    const auto at = te::TimePosition::fromSeconds (bar * 40.0);   // (bar 41, past the test session's music)
    auto clip = track->insertMIDIClip ({ at, at + te::TimeDuration::fromSeconds (bar * 8.0) }, nullptr);

    if (clip == nullptr)
        return "no clip\n";

    SongKey::set (edit, { 9, 1 });   // A minor
    report << "euclid E(5,16): ";

    for (auto i : euclid (5, 16, 0))
        report << i << " ";

    report << "; E(3,8) rotated 1: ";

    for (auto i : euclid (3, 8, 1))
        report << i << " ";

    report << juce::newLine;

    auto describe = [&] (const juce::String& name, int count)
    {
        auto& seq = clip->getSequence();
        int inKey = 0, low = 127, high = 0;

        for (auto* n : seq.getNotes())
        {
            inKey += SongKey::get (edit).contains (n->getNoteNumber()) ? 1 : 0;
            low = juce::jmin (low, n->getNoteNumber());
            high = juce::jmax (high, n->getNoteNumber());
        }

        report << name << ": " << count << " notes, " << inKey << " in A minor, range " << low << "-" << high;
    };

    // Chords first (they go on the Chord track the others follow).
    Settings s;
    s.kind = Kind::chords;
    s.seed = 3;
    describe ("chords", generate (*clip, s));
    juce::StringArray names;

    for (auto& c : ChordTrack::getChords (edit))
        if (c.beat >= edit.tempoSequence.toBeats (at).inBeats() - 0.01)
            names.add (c.getName());

    report << "; on the Chord track: " << names.joinIntoString (" ") << juce::newLine;

    // Melody: in key, in range, chord tones on the beats, ends on A.
    s.kind = Kind::melody;
    s.lowNote = 60;
    s.highNote = 79;
    s.seed = 11;
    describe ("melody", generate (*clip, s));
    {
        int onBeats = 0, chordTones = 0;
        const double clipStart = edit.tempoSequence.toBeats (at).inBeats();

        for (auto* n : clip->getSequence().getNotes())
        {
            const double b = n->getStartBeat().inBeats();

            if (std::abs (b - std::round (b)) < 1.0e-6)
            {
                ++onBeats;

                if (auto c = ChordTrack::getChordAt (edit, clipStart + b))
                    chordTones += contains (c->getPitchClasses(), n->getNoteNumber()) ? 1 : 0;
            }
        }

        auto* last = clip->getSequence().getNotes().getLast();
        report << "; chord tones on " << chordTones << " of " << onBeats << " beats; last note " << (last != nullptr ? juce::MidiMessage::getMidiNoteName (last->getNoteNumber(), true, true, 4) : juce::String ("-"))
               << " ending at beat " << (last != nullptr ? juce::String (last->getEndBeat().inBeats(), 2) : juce::String()) << juce::newLine;
    }

    // Same seed, same idea; another seed, another.
    const int again = generate (*clip, s);
    s.seed = 12;
    const int other = generate (*clip, s);
    report << "seed 11 again: " << again << " notes; seed 12: " << other << " notes" << juce::newLine;

    s.kind = Kind::rhythm;
    s.note = 37;
    describe ("rhythm E(5,16)", generate (*clip, s));
    report << juce::newLine;
    s.kind = Kind::drums;
    describe ("drum groove", generate (*clip, s));
    report << juce::newLine;
    s.kind = Kind::arpeggio;
    s.lowNote = 57;
    s.stepsPerBeat = 4;
    s.arpPattern = 2;
    describe ("arpeggio up-down 16ths", generate (*clip, s));
    {
        int inChord = 0;
        const double clipStart = edit.tempoSequence.toBeats (at).inBeats();

        for (auto* n : clip->getSequence().getNotes())
            if (auto c = ChordTrack::getChordAt (edit, clipStart + n->getStartBeat().inBeats()))
                inChord += contains (c->getPitchClasses(), n->getNoteNumber()) ? 1 : 0;

        report << "; " << inChord << " in the chord sounding" << juce::newLine;
    }

    edit.getUndoManager().undo();
    report << "undone: " << clip->getSequence().getNumNotes() << " notes (the drum groove back)" << juce::newLine;
    return report;
}
}
