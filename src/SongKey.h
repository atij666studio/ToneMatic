#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The song's key (Logic's and Studio One's song key, Live 12's and Bitwig 6's
// project scale): a root and a scale, kept in the session. The MIDI editor
// shades the notes outside it and can snap to it; Chord Pads and the Chord
// Trigger build their chords from it; Transpose Song moves it. Set from the
// transport's Key button, which can also work it out from the MIDI already
// in the song.
namespace SongKey
{
    struct Scale { const char* name; const char* shortName; std::vector<int> steps; };

    inline const std::vector<Scale>& scales()
    {
        static const std::vector<Scale> s =
        {
            { "Major", "maj", { 0, 2, 4, 5, 7, 9, 11 } },
            { "Minor", "min", { 0, 2, 3, 5, 7, 8, 10 } },
            { "Harmonic Minor", "harm min", { 0, 2, 3, 5, 7, 8, 11 } },
            { "Melodic Minor", "mel min", { 0, 2, 3, 5, 7, 9, 11 } },
            { "Dorian", "dorian", { 0, 2, 3, 5, 7, 9, 10 } },
            { "Phrygian", "phryg", { 0, 1, 3, 5, 7, 8, 10 } },
            { "Lydian", "lydian", { 0, 2, 4, 6, 7, 9, 11 } },
            { "Mixolydian", "mixo", { 0, 2, 4, 5, 7, 9, 10 } },
            { "Locrian", "locrian", { 0, 1, 3, 5, 6, 8, 10 } },
            { "Major Pentatonic", "maj pent", { 0, 2, 4, 7, 9 } },
            { "Minor Pentatonic", "min pent", { 0, 3, 5, 7, 10 } },
            { "Blues", "blues", { 0, 3, 5, 6, 7, 10 } },
            { "Phrygian Dominant", "phryg dom", { 0, 1, 4, 5, 7, 8, 10 } },
        };

        return s;
    }

    inline const char* rootName (int root)
    {
        static const char* const names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        return names[((root % 12) + 12) % 12];
    }

    struct Key
    {
        int root = -1;   // -1: no key
        int scale = 0;   // index into scales()

        bool isSet() const   { return root >= 0; }

        bool contains (int note) const
        {
            if (! isSet())
                return true;

            const int degree = ((note - root) % 12 + 12) % 12;
            const auto& steps = scales()[(size_t) juce::jlimit (0, (int) scales().size() - 1, scale)].steps;
            return std::find (steps.begin(), steps.end(), degree) != steps.end();
        }

        // The nearest note in the key (down when both are as near).
        int snap (int note) const
        {
            if (contains (note))
                return note;

            for (int d = 1; d < 12; ++d)
            {
                if (note - d >= 0 && contains (note - d))   return note - d;
                if (note + d <= 127 && contains (note + d)) return note + d;
            }

            return note;
        }

        juce::String getName (bool shortForm = false) const
        {
            if (! isSet())
                return shortForm ? "Key" : "No key";

            const auto& s = scales()[(size_t) juce::jlimit (0, (int) scales().size() - 1, scale)];
            return juce::String (rootName (root)) + " " + (shortForm ? s.shortName : s.name);
        }

        // The chord on a scale degree (0-based) in close position from `octaveBase`,
        // stacked in thirds of the scale (3 notes, 4 with the seventh).
        juce::Array<int> chordOn (int degree, bool seventh, int octaveBase = 60) const
        {
            juce::Array<int> notes;
            const auto& steps = scales()[(size_t) juce::jlimit (0, (int) scales().size() - 1, scale)].steps;
            const int n = (int) steps.size();
            const int r = isSet() ? root : 0;

            for (int k = 0; k < (seventh ? 4 : 3); ++k)
            {
                const int index = degree + k * 2;
                notes.add (octaveBase + r + steps[(size_t) (index % n)] + 12 * (index / n));
            }

            return notes;
        }
    };

    inline const juce::Identifier rootProperty { "tonematicKeyRoot" }, scaleProperty { "tonematicKeyScale" };

    inline Key get (const te::Edit& edit)
    {
        return { (int) edit.state.getProperty (rootProperty, -1), (int) edit.state.getProperty (scaleProperty, 0) };
    }

    inline void set (te::Edit& edit, Key key)
    {
        auto* um = &edit.getUndoManager();
        um->beginNewTransaction ("Song Key");
        edit.state.setProperty (rootProperty, key.root, um);
        edit.state.setProperty (scaleProperty, key.scale, um);
    }

    // Krumhansl-Schmuckler: the major or minor key whose profile best matches
    // how much each pitch class sounds (`score`: the correlation, -1..1).
    inline Key fromWeights (const std::array<double, 12>& weight, double* score = nullptr)
    {
        static const double major[] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        static const double minor[] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

        auto correlate = [&weight] (const double* profile, int root)
        {
            double mx = 0.0, my = 0.0;

            for (int i = 0; i < 12; ++i) { mx += weight[(size_t) i]; my += profile[i]; }

            mx /= 12.0; my /= 12.0;
            double num = 0.0, dx = 0.0, dy = 0.0;

            for (int i = 0; i < 12; ++i)
            {
                const double x = weight[(size_t) ((i + root) % 12)] - mx, y = profile[i] - my;
                num += x * y; dx += x * x; dy += y * y;
            }

            return dx > 0.0 && dy > 0.0 ? num / std::sqrt (dx * dy) : -1.0;
        };

        Key best;
        double bestScore = -2.0;

        for (int root = 0; root < 12; ++root)
            for (int s = 0; s < 2; ++s)
                if (const double sc = correlate (s == 0 ? major : minor, root); sc > bestScore)
                {
                    bestScore = sc;
                    best = { root, s };
                }

        if (score != nullptr)
            *score = bestScore;

        return bestScore > 0.3 ? best : Key();
    }

    // The key of the MIDI clips: how long each pitch class sounds (drums left out).
    inline Key detect (te::Edit& edit)
    {
        std::array<double, 12> weight {};

        for (auto* t : te::getAudioTracks (edit))
        {
            if (t->getName().containsIgnoreCase ("drum"))
                continue;

            for (auto* c : t->getClips())
                if (auto* mc = dynamic_cast<te::MidiClip*> (c))
                    for (auto* n : mc->getSequence().getNotes())
                        weight[(size_t) (n->getNoteNumber() % 12)] += n->getLengthBeats().inBeats();
        }

        return fromWeights (weight);
    }

    // The menu behind the transport's Key button (and the MIDI editor's).
    inline void showMenu (te::Edit& edit, juce::Component* target, std::function<void()> changed)
    {
        const auto now = get (edit);
        juce::PopupMenu menu;
        menu.addSectionHeader ("Song key: " + now.getName());
        menu.addItem (1, "No Key", true, ! now.isSet());
        menu.addItem (2, "Detect from the MIDI in the Song");
        menu.addSeparator();

        for (int root = 0; root < 12; ++root)
        {
            juce::PopupMenu sub;

            for (int s = 0; s < (int) scales().size(); ++s)
                sub.addItem (1000 + root * 100 + s, scales()[(size_t) s].name, true, now.root == root && now.scale == s);

            menu.addSubMenu (rootName (root), sub, true, nullptr, now.root == root);
        }

        auto* e = &edit;
        menu.showMenuAsync (target != nullptr ? juce::PopupMenu::Options().withTargetComponent (target) : juce::PopupMenu::Options(),
                            [e, changed] (int r)
        {
            if (r == 0)
                return;

            if (r == 1)
                set (*e, {});
            else if (r == 2)
            {
                auto found = detect (*e);

                if (! found.isSet())
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Song Key",
                                                            "There isn't enough MIDI with pitches yet to tell the key.");
                    return;
                }

                set (*e, found);
            }
            else if (r >= 1000)
                set (*e, { (r - 1000) / 100, (r - 1000) % 100 });

            if (changed)
                changed();
        });
    }
}
