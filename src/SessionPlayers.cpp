#include "SessionPlayers.h"
#include "ChordTrack.h"
#include "EngineHelpers.h"
#include "InstrumentPlayer.h"
#include "SoundLibrary.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

namespace SessionPlayers
{
namespace
{
    const juce::Identifier playerId { "SESSIONPLAYER" };
    const juce::Colour accent (0xffffb02e);

    // What a note of a pattern plays, worked out against the chord under it.
    enum class Tone { root, fifth, octave, third, chord, approach, low };

    struct Event
    {
        double step;        // 16ths from the bar's start
        double length;      // in 16ths
        Tone tone;
        float vel;          // 0..1 of the bar's dynamic
    };

    // A bar of bass for a style: richer as complexity rises.
    std::vector<Event> bassBar (int style, float cx, juce::Random& rng)
    {
        std::vector<Event> e;
        auto maybe = [&] (float threshold) { return cx > threshold && rng.nextFloat() < 0.35f + cx * 0.6f; };

        switch (style)
        {
            case 0: // Root Notes
                e = { { 0, 7.5, Tone::root, 1.0f }, { 8, 7.5, Tone::root, 0.85f } };
                if (maybe (0.45f)) { e.back().length = 5.5; e.push_back ({ 14, 1.8, Tone::approach, 0.7f }); }
                break;

            case 1: // Rock 8ths
                for (int i = 0; i < 8; ++i)
                    e.push_back ({ i * 2.0, 1.7, Tone::root, i % 2 == 0 ? 1.0f : 0.8f });
                if (maybe (0.4f)) e[6].tone = Tone::octave;
                if (maybe (0.7f)) e[7].tone = Tone::fifth;
                break;

            case 2: // Root-Fifth
                e = { { 0, 3.5, Tone::root, 1.0f }, { 8, 3.5, Tone::fifth, 0.85f } };
                if (maybe (0.3f)) e.push_back ({ 6, 1.5, Tone::root, 0.7f });
                if (maybe (0.55f)) e.push_back ({ 14, 1.5, Tone::approach, 0.7f });
                break;

            case 3: // Octaves (disco)
                for (int i = 0; i < 8; ++i)
                    e.push_back ({ i * 2.0, 1.2, i % 2 == 0 ? Tone::low : Tone::octave, i % 2 == 0 ? 0.95f : 0.85f });
                if (maybe (0.6f)) e.push_back ({ 15, 0.8, Tone::octave, 0.6f });
                break;

            case 4: // Walking
                e = { { 0, 3.6, Tone::root, 1.0f }, { 4, 3.6, Tone::chord, 0.85f }, { 8, 3.6, Tone::fifth, 0.9f }, { 12, 3.6, Tone::approach, 0.85f } };
                if (maybe (0.65f)) { e[1].length = 1.6; e.push_back ({ 6, 1.6, Tone::third, 0.7f }); }
                break;

            case 5: // Funk
                e = { { 0, 1.5, Tone::root, 1.0f }, { 3, 0.8, Tone::octave, 0.75f }, { 6, 1.5, Tone::root, 0.85f }, { 10, 0.8, Tone::octave, 0.8f },
                      { 11, 1.2, Tone::root, 0.85f } };
                if (maybe (0.35f)) e.push_back ({ 14, 0.8, Tone::fifth, 0.7f });
                if (maybe (0.6f))  e.push_back ({ 1, 0.5, Tone::low, 0.45f });   // a ghost note
                if (maybe (0.8f))  e.push_back ({ 13, 0.8, Tone::approach, 0.7f });
                break;

            case 6: // Ballad
                e = { { 0, 15.5, Tone::root, 0.9f } };
                if (maybe (0.35f)) { e[0].length = 7.5; e.push_back ({ 8, 7.5, Tone::fifth, 0.75f }); }
                if (maybe (0.75f)) { e.back().length = 5.5; e.push_back ({ 14, 1.8, Tone::approach, 0.6f }); }
                break;

            case 7: // Reggae (one drop: nothing on 1)
            default:
                e = { { 4, 2.5, Tone::root, 0.95f }, { 7, 1.0, Tone::fifth, 0.7f }, { 10, 2.5, Tone::root, 0.9f } };
                if (maybe (0.5f)) e.push_back ({ 14, 1.5, Tone::octave, 0.7f });
                break;
        }

        return e;
    }

    // A bar of keys: when the chord sounds (Tone::chord = the voicing, low = the bass hand).
    std::vector<Event> keysBar (int style, float cx, juce::Random& rng)
    {
        std::vector<Event> e;
        auto maybe = [&] (float threshold) { return cx > threshold && rng.nextFloat() < 0.35f + cx * 0.6f; };

        switch (style)
        {
            case 0: // Pads
                e = { { 0, 15.8, Tone::chord, 0.8f } };
                if (maybe (0.5f)) e.push_back ({ 0, 15.8, Tone::low, 0.7f });
                break;

            case 1: // Pop 8ths
                for (int i = 0; i < 8; ++i)
                    if (! (i == 3 && maybe (0.4f)))
                        e.push_back ({ i * 2.0, 1.5, Tone::chord, i % 2 == 0 ? 0.95f : 0.75f });
                break;

            case 2: // Ballad: the bass hand holds, the right breaks the chord
                e = { { 0, 15.8, Tone::low, 0.85f } };
                for (int i = 0; i < 8; ++i)
                    e.push_back ({ i * 2.0, 2.0, Tone::third, 0.65f + (i == 0 ? 0.2f : 0.0f) });   // (third = the next voicing note, rising)
                break;

            case 3: // Arpeggio
            {
                const int n = cx > 0.5f ? 16 : 8;
                for (int i = 0; i < n; ++i)
                    e.push_back ({ i * 16.0 / n, 16.0 / n * 0.9, Tone::third, i % (n / 4) == 0 ? 0.95f : 0.75f });
                break;
            }

            case 4: // Off-beat (reggae / ska skank)
                for (int i = 0; i < 4; ++i)
                    e.push_back ({ i * 4.0 + 2.0, 1.0, Tone::chord, 0.85f });
                if (maybe (0.6f)) e.push_back ({ 15.0, 0.6, Tone::chord, 0.55f });
                break;

            case 5: // Rock Comp: quarters, the last one pushed
                e = { { 0, 3.5, Tone::chord, 1.0f }, { 4, 3.5, Tone::chord, 0.8f }, { 8, 3.5, Tone::chord, 0.9f } };
                if (maybe (0.35f)) e.push_back ({ 14, 2.0, Tone::chord, 0.85f });   // the anticipation
                else               e.push_back ({ 12, 3.5, Tone::chord, 0.8f });
                break;

            case 6: // Funk Stabs
            default:
                e = { { 0, 0.9, Tone::chord, 1.0f }, { 3, 0.7, Tone::chord, 0.8f }, { 6, 0.9, Tone::chord, 0.85f } };
                for (int s = 8; s < 16; ++s)
                    if (rng.nextFloat() < 0.15f + cx * 0.35f)
                        e.push_back ({ (double) s, 0.7, Tone::chord, 0.7f + rng.nextFloat() * 0.2f });
                break;
        }

        return e;
    }

    // A bar of synth: pads and arps (voiced like the keys), synth basses (from the root).
    std::vector<Event> synthBar (int style, float cx, juce::Random& rng)
    {
        std::vector<Event> e;
        auto maybe = [&] (float threshold) { return cx > threshold && rng.nextFloat() < 0.35f + cx * 0.6f; };

        switch (style)
        {
            case 0: // Simple Pad
            case 1: // Modulated Pad (+ a mod-wheel sweep)
                e = { { 0, 15.8, Tone::chord, 0.75f } };
                if (maybe (0.5f)) e.push_back ({ 0, 15.8, Tone::low, 0.6f });
                break;

            case 2: // Rhythmic Chords: a gated 8th pattern
                for (int i = 0; i < 8; ++i)
                    if (i != 3 || maybe (0.4f))
                        e.push_back ({ i * 2.0, 1.0, Tone::chord, i % 2 == 0 ? 0.9f : 0.7f });
                break;

            case 3: // Arp Up
            case 4: // Arp Up/Down
            {
                const int n = cx > 0.5f ? 16 : 8;
                for (int i = 0; i < n; ++i)
                    e.push_back ({ i * 16.0 / n, 16.0 / n * 0.8, style == 3 ? Tone::third : Tone::approach, i % (n / 4) == 0 ? 0.95f : 0.72f });
                break;
            }

            case 5: // 808 Bass: long, with a pickup
                e = { { 0, 10.0, Tone::root, 1.0f } };
                if (maybe (0.3f)) e.push_back ({ 10, 2.0, Tone::root, 0.85f });
                if (maybe (0.6f)) e.push_back ({ 14, 1.6, Tone::octave, 0.8f });
                break;

            case 6: // Pump Bass: off-beat 8ths (ducked by the kick on the beat)
                for (int i = 0; i < 4; ++i)
                    e.push_back ({ i * 4.0 + 2.0, 1.6, Tone::root, 0.9f });
                if (maybe (0.5f)) e.push_back ({ 15, 0.8, Tone::octave, 0.7f });
                break;

            case 7: // Sequenced Bass: 16ths, root and octave
            default:
                for (int i = 0; i < 16; ++i)
                    e.push_back ({ (double) i, 0.8, (i % 4 == 2 && maybe (0.3f)) ? Tone::octave : (i % 8 == 7 && maybe (0.6f) ? Tone::fifth : Tone::root),
                                   i % 4 == 0 ? 1.0f : 0.72f });
                break;
        }

        return e;
    }

    bool isSynthBass (const Settings& s)   { return s.player == Player::synth && s.style >= 5; }

    // The nearest pitch of a pitch class to a target.
    int nearest (int pc, int target)
    {
        int best = pc, bestDistance = 1000;

        for (int p = pc; p < 128; p += 12)
            if (std::abs (p - target) < bestDistance)
            {
                bestDistance = std::abs (p - target);
                best = p;
            }

        return best;
    }

    // The chord's notes near `centre`, low to high (voice leading: they move least).
    std::vector<int> voicing (const ChordTrack::Chord& c, double centre)
    {
        std::vector<int> v;

        for (auto pc : c.getPitchClasses())
            v.push_back (nearest (pc, juce::roundToInt (centre)));

        std::sort (v.begin(), v.end());
        v.erase (std::unique (v.begin(), v.end()), v.end());
        return v;
    }

    // The chord at a session beat (before the first: the first).
    ChordTrack::Chord chordAt (const std::vector<ChordTrack::Chord>& chords, double beat)
    {
        ChordTrack::Chord found = chords.front();

        for (auto& c : chords)
            if (c.beat <= beat + 1.0e-6)
                found = c;

        return found;
    }
}

//==============================================================================
const juce::StringArray& styleNames (Player p)
{
    static const juce::StringArray bass { "Root Notes", "Rock 8ths", "Root-Fifth", "Octaves", "Walking", "Funk", "Ballad", "Reggae" };
    static const juce::StringArray keys { "Pads", "Pop 8ths", "Ballad", "Arpeggio", "Off-beat", "Rock Comp", "Funk Stabs" };
    static const juce::StringArray synth { "Simple Pad", "Modulated Pad", "Rhythmic Chords", "Arp Up", "Arp Up/Down", "808 Bass", "Pump Bass", "Sequenced Bass" };
    return p == Player::bass ? bass : p == Player::keys ? keys : synth;
}

void Settings::writeTo (juce::ValueTree& clipState, juce::UndoManager* um) const
{
    auto v = clipState.getOrCreateChildWithName (playerId, um);
    v.setProperty ("player", player == Player::bass ? "bass" : player == Player::keys ? "keys" : "synth", um);
    v.setProperty ("style", style, um);
    v.setProperty ("complexity", complexity, um);
    v.setProperty ("loudness", loudness, um);
    v.setProperty ("octave", octave, um);
    v.setProperty ("variation", variation, um);
}

Settings Settings::readFrom (const juce::ValueTree& clipState)
{
    Settings s;
    auto v = clipState.getChildWithName (playerId);
    s.player = v["player"].toString() == "keys" ? Player::keys : v["player"].toString() == "synth" ? Player::synth : Player::bass;
    s.style = juce::jlimit (0, styleNames (s.player).size() - 1, (int) v.getProperty ("style", 0));
    s.complexity = (float) v.getProperty ("complexity", 0.4f);
    s.loudness = (float) v.getProperty ("loudness", 0.6f);
    s.octave = juce::jlimit (-2, 2, (int) v.getProperty ("octave", 0));
    s.variation = juce::jmax (1, (int) v.getProperty ("variation", 1));
    return s;
}

bool isPlayerClip (const te::Clip& clip)
{
    return dynamic_cast<const te::MidiClip*> (&clip) != nullptr && clip.state.getChildWithName (playerId).isValid();
}

void generate (te::MidiClip& clip, const Settings& s)
{
    auto& edit = clip.edit;
    auto* um = &edit.getUndoManager();
    s.writeTo (clip.state, um);

    auto& ts = edit.tempoSequence;
    const auto start = clip.getPosition().getStart();
    const double startBeat = ts.toBeats (start).inBeats();
    const auto& sig = ts.getTimeSigAt (start);
    const double beatsPerBar = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
    const double clipBeats = ts.toBeats (clip.getPosition().getEnd()).inBeats() - startBeat;
    const int bars = juce::jmax (1, (int) std::ceil (clipBeats / beatsPerBar - 0.001));

    // The song's chords; none yet: a I-V-vi-IV in C, a chord a bar, written
    // into the Chord track so every player (and you) can see and change it.
    auto chords = ChordTrack::getChords (edit);

    if (chords.empty())
    {
        const std::pair<int, const char*> progression[] = { { 0, "" }, { 7, "" }, { 9, "m" }, { 5, "" } };

        for (int bar = 0; bar < bars; ++bar)
        {
            ChordTrack::Chord c;
            c.beat = startBeat + bar * beatsPerBar;
            c.root = progression[bar % 4].first;
            c.quality = progression[bar % 4].second;
            ChordTrack::setChord (edit, c);
        }

        chords = ChordTrack::getChords (edit);
    }

    auto& seq = clip.getSequence();
    seq.clear (um);
    const double offset = clip.getOffsetInBeats().inBeats();
    const float dynamic = 0.35f + s.loudness * 0.6f;

    double bassTarget = (isSynthBass (s) ? 33.0 : 38.0) + s.octave * 12;      // around D (a bass guitar's low register); lower for a synth bass
    double keysCentre = (s.player == Player::synth ? 67.0 : 64.0) + s.octave * 12;      // around E4 (a synth a little higher)
    int arpIndex = 0;

    for (int bar = 0; bar < bars; ++bar)
    {
        juce::Random rng ((juce::int64) s.variation * 100003 + bar * 7919 + s.style * 131 + (s.player == Player::keys ? 17 : s.player == Player::synth ? 29 : 0));
        auto events = s.player == Player::bass ? bassBar (s.style, s.complexity, rng)
                    : s.player == Player::keys ? keysBar (s.style, s.complexity, rng)
                                               : synthBar (s.style, s.complexity, rng);
        std::sort (events.begin(), events.end(), [] (auto& a, auto& b) { return a.step < b.step; });

        for (auto& ev : events)
        {
            const double beat = bar * beatsPerBar + ev.step / 4.0;

            if (beat >= clipBeats - 1.0e-6)
                continue;

            const double sessionBeat = startBeat + beat;
            const auto chord = chordAt (chords, sessionBeat);
            const auto pcs = chord.getPitchClasses();

            if (pcs.empty())
                continue;

            // Notes end at the next chord change (pads, held bass) or the region's end.
            double length = ev.length / 4.0;

            for (auto& c : chords)
                if (c.beat > sessionBeat + 1.0e-6 && c.beat < sessionBeat + length)
                    length = c.beat - sessionBeat - 0.02;

            length = juce::jmax (0.05, juce::jmin (length, clipBeats - beat));
            const int velocity = juce::jlimit (1, 127, juce::roundToInt (127.0f * dynamic * ev.vel + (rng.nextFloat() - 0.5f) * 8.0f));
            auto add = [&] (int pitch, int vel)
            {
                if (pitch >= 0 && pitch < 128)
                    seq.addNote (pitch, te::BeatPosition::fromBeats (beat + offset), te::BeatDuration::fromBeats (length), vel, 0, um);
            };

            if (s.player == Player::bass || isSynthBass (s))
            {
                const int rootPitch = nearest (chord.root, juce::roundToInt (bassTarget));
                int pitch = rootPitch;

                switch (ev.tone)
                {
                    case Tone::root:     pitch = rootPitch; break;
                    case Tone::low:      pitch = rootPitch; break;
                    case Tone::octave:   pitch = rootPitch + 12; break;
                    case Tone::fifth:    pitch = rootPitch + (pcs.size() > 2 ? (pcs[2] - chord.root + 12) % 12 : 7); break;
                    case Tone::third:    pitch = rootPitch + (pcs.size() > 1 ? (pcs[1] - chord.root + 12) % 12 : 4); break;
                    case Tone::chord:    pitch = rootPitch + (pcs[(size_t) rng.nextInt ((int) pcs.size())] - chord.root + 12) % 12; break;
                    case Tone::approach:
                    {
                        // Into the next chord's root: a half step below or above.
                        const auto next = chordAt (chords, sessionBeat + 1.0);
                        const int target = nearest (next.root, rootPitch);
                        pitch = target + (rng.nextBool() ? -1 : 1);
                        break;
                    }
                }

                // Within a bass guitar's range: low E (28) up to about G (55).
                while (pitch < 28 + s.octave * 12)  pitch += 12;
                while (pitch > 55 + s.octave * 12)  pitch -= 12;

                add (pitch, ev.tone == Tone::low && ev.vel < 0.5f ? velocity / 2 : velocity);
                bassTarget = bassTarget * 0.7 + rootPitch * 0.3;   // (stays near where it's been)
                bassTarget = juce::jlimit (33.0 + s.octave * 12, 45.0 + s.octave * 12, bassTarget);
            }
            else
            {
                const auto v = voicing (chord, keysCentre);

                switch (ev.tone)
                {
                    case Tone::low:
                        add (nearest (chord.root, 43 + s.octave * 12), velocity);   // the left hand, around G2
                        break;

                    case Tone::third:   // a broken chord: up through the voicing and its octave
                    {
                        std::vector<int> up = v;

                        for (auto p : v)
                            up.push_back (p + 12);

                        add (up[(size_t) (arpIndex++ % (int) up.size())], velocity);
                        break;
                    }

                    case Tone::approach:   // (the synth's up-and-down arp)
                    {
                        std::vector<int> up = v;

                        for (auto p : v)
                            up.push_back (p + 12);

                        const int n = (int) up.size(), cycle = juce::jmax (1, 2 * n - 2);
                        const int k = arpIndex++ % cycle;
                        add (up[(size_t) (k < n ? k : cycle - k)], velocity);
                        break;
                    }

                    default:
                        for (auto p : v)
                            add (p, velocity);
                        break;
                }

                double mean = 0.0;

                for (auto p : v)
                    mean += p;

                keysCentre = juce::jlimit (56.0 + s.octave * 12, 70.0 + s.octave * 12, mean / (double) v.size());
            }
        }
    }

    // The Modulated Pad: the mod wheel rises and falls over each bar (the synth's filter / vibrato).
    if (s.player == Player::synth && s.style == 1)
        for (int bar = 0; bar < bars; ++bar)
            for (int k = 0; k <= 8; ++k)
            {
                const double beat = bar * beatsPerBar + k * beatsPerBar / 8.0;

                if (beat < clipBeats)
                    seq.addControllerEvent (te::BeatPosition::fromBeats (beat + offset), 1,
                                            juce::roundToInt ((0.25 + 0.5 * std::sin (juce::MathConstants<double>::pi * k / 8.0) * (0.6 + 0.4 * s.complexity)) * 127.0) * 128, um);
            }
}

te::AudioTrack* addTrack (te::Edit& edit, Player player, te::TimePosition at, int bars)
{
    auto* track = AtijEngine::getOrAddAudioTrack (edit, (int) te::getAudioTracks (edit).size());

    if (track == nullptr)
        return nullptr;

    const juce::String base (player == Player::bass ? "Bass Player" : player == Player::keys ? "Keyboard Player" : "Synth Player");
    juce::StringArray names;

    for (auto* t : te::getAudioTracks (edit))
        names.add (t->getName());

    int n = 1;
    while (names.contains (n == 1 ? base : base + " " + juce::String (n)))
        ++n;

    track->setName (n == 1 ? base : base + " " + juce::String (n));

    // Its instrument: the Sound Library's finger bass / grand piano, else General MIDI's; the synth player plays 4OSC.
    if (player == Player::synth)
    {
        if (auto plugin = edit.getPluginCache().createNewPlugin (te::FourOscPlugin::xmlTypeName, {}))
            track->pluginList.insertPlugin (plugin, 0, nullptr);
    }
    else if (auto plugin = edit.getPluginCache().createNewPlugin (InstrumentPlayer::xmlTypeName, {}))
    {
        track->pluginList.insertPlugin (plugin, 0, nullptr);

        if (auto* ip = dynamic_cast<InstrumentPlayer*> (plugin.get()))
        {
            auto* sound = SoundLibrary::find (player == Player::bass ? "Finger Bass YR" : "YDP Grand Piano");

            if (sound != nullptr && SoundLibrary::isInstalled (*sound))
                ip->loadSound (SoundLibrary::getFile (*sound), sound->family);
            else
                ip->choosePreset (0, player == Player::bass ? 33 : 0);

            ip->room->setParameter (player == Player::bass ? 0.0f : 0.2f, juce::dontSendNotification);
        }
    }

    auto& ts = edit.tempoSequence;
    auto barStart = ts.toTime (te::tempo::BarsAndBeats { ts.toBarsAndBeats (at).bars, {} });
    const auto& sig = ts.getTimeSigAt (barStart);
    const double beatsPerBar = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
    auto end = ts.toTime (ts.toBeats (barStart) + te::BeatDuration::fromBeats (beatsPerBar * bars));

    Settings s;
    s.player = player;
    s.style = player == Player::synth ? 0 : 1;   // Rock 8ths / Pop 8ths / Simple Pad

    if (auto clip = track->insertMIDIClip (base + ": " + styleNames (player)[s.style], { barStart, end }, nullptr))
        generate (*clip, s);

    return track;
}

//==============================================================================
namespace
{
    // Logic's pad: across, simple to complex; up, soft to loud.
    class XYPad : public juce::Component
    {
    public:
        std::function<void (float x, float y, bool finished)> onMove;
        float x = 0.4f, y = 0.6f;

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (2.0f);
            HardwareStyle::drawDisplayWindow (g, r, juce::Colour (0xff101214));
            g.setColour (juce::Colours::white.withAlpha (0.06f));

            for (int i = 1; i < 4; ++i)
            {
                g.drawVerticalLine ((int) (r.getX() + r.getWidth() * i / 4.0f), r.getY() + 4.0f, r.getBottom() - 4.0f);
                g.drawHorizontalLine ((int) (r.getY() + r.getHeight() * i / 4.0f), r.getX() + 4.0f, r.getRight() - 4.0f);
            }

            g.setColour (juce::Colour (0xffb9bcc2).withAlpha (0.7f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.1f));
            g.drawText ("LOUD", r.reduced (8.0f), juce::Justification::centredTop);
            g.drawText ("SOFT", r.reduced (8.0f), juce::Justification::centredBottom);
            g.drawText ("SIMPLE", r.reduced (8.0f), juce::Justification::centredLeft);
            g.drawText ("COMPLEX", r.reduced (8.0f), juce::Justification::centredRight);

            const auto p = puck();
            g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.45f), p.x, p.y, accent.withAlpha (0.0f), p.x + 26.0f, p.y, true));
            g.fillEllipse (juce::Rectangle<float> (52.0f, 52.0f).withCentre (p));
            g.setColour (accent);
            g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p));
            g.setColour (juce::Colours::white.withAlpha (0.8f));
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (p.translated (-2.0f, -2.0f)));
        }

        void mouseDown (const juce::MouseEvent& e) override   { moveTo (e.position, false); }
        void mouseDrag (const juce::MouseEvent& e) override   { moveTo (e.position, false); }
        void mouseUp (const juce::MouseEvent& e) override     { moveTo (e.position, true); }

    private:
        juce::Rectangle<float> area() const   { return getLocalBounds().toFloat().reduced (14.0f); }

        juce::Point<float> puck() const
        {
            auto a = area();
            return { a.getX() + x * a.getWidth(), a.getBottom() - y * a.getHeight() };
        }

        void moveTo (juce::Point<float> p, bool finished)
        {
            auto a = area();
            x = juce::jlimit (0.0f, 1.0f, (p.x - a.getX()) / a.getWidth());
            y = juce::jlimit (0.0f, 1.0f, (a.getBottom() - p.y) / a.getHeight());
            repaint();

            if (onMove)
                onMove (x, y, finished);
        }
    };

    class PlayerEditor : public juce::Component,
                         private juce::Timer
    {
    public:
        explicit PlayerEditor (te::MidiClip& c)
        {
            pad.onMove = [this] (float x, float y, bool finished)
            {
                settings.complexity = x;
                settings.loudness = y;
                changed (finished);
            };
            addAndMakeVisible (pad);

            for (auto* b : { &lowerButton, &higherButton, &takeButton, &soundButton })
            {
                b->setLookAndFeel (&keys);
                addAndMakeVisible (b);
            }

            lowerButton.onClick = [this] { settings.octave = juce::jmax (-2, settings.octave - 1); changed (true); };
            higherButton.onClick = [this] { settings.octave = juce::jmin (2, settings.octave + 1); changed (true); };
            takeButton.onClick = [this] { ++settings.variation; changed (true); };
            takeButton.setTooltip ("A different take with the same settings");
            soundButton.setTooltip ("The instrument playing it (ToneMatic Instruments: pick any sound)");
            soundButton.onClick = [this]
            {
                if (clip != nullptr)
                    if (auto* track = clip->getTrack())
                        for (auto* p : track->pluginList)
                            if (p->isSynth())
                            {
                                p->showWindowExplicitly();
                                break;
                            }
            };

            setClip (c);
            setSize (860, 420);
            startTimerHz (2);
        }

        ~PlayerEditor() override
        {
            for (auto* b : styleButtons) b->setLookAndFeel (nullptr);
            for (auto* b : { &lowerButton, &higherButton, &takeButton, &soundButton }) b->setLookAndFeel (nullptr);
        }

        void setClip (te::MidiClip& c)
        {
            clip = &c;
            settings = Settings::readFrom (c.state);

            for (auto* b : styleButtons) b->setLookAndFeel (nullptr);
            styleButtons.clear();

            for (int i = 0; i < styleNames (settings.player).size(); ++i)
            {
                auto* b = styleButtons.add (new juce::TextButton (styleNames (settings.player)[i]));
                b->setLookAndFeel (&keys);
                b->getProperties().set ("ledColour", (juce::int64) accent.getARGB());
                b->onClick = [this, i] { settings.style = i; changed (true); };
                addAndMakeVisible (b);
            }

            look = HardwareStyle::makeLook (settings.player == Player::bass ? HardwareStyle::Look::Finish::charcoal : HardwareStyle::Look::Finish::anodised,
                                            HardwareStyle::Look::Knob::machined, true);
            resized();
            showSettings();
        }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), look);
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight),
                                          settings.player == Player::bass ? "Bass Player" : settings.player == Player::keys ? "Keyboard Player" : "Synth Player",
                                          clip != nullptr ? clip->getName() : juce::String(), accent, look);

            g.setColour (look.ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.18f));
            g.drawText ("STYLE", styleArea.withHeight (14), juce::Justification::centredLeft);
            g.drawText ("FEEL", padArea.withHeight (14), juce::Justification::centredLeft);
            g.drawText ("CHORDS (CHORD TRACK)", chordsArea.withHeight (14), juce::Justification::centredLeft);
            g.drawText ("OCTAVE " + juce::String (settings.octave > 0 ? "+" : "") + juce::String (settings.octave), octaveCaption, juce::Justification::centredLeft);

            auto lcd = chordsArea.withTrimmedTop (18).toFloat();
            HardwareStyle::drawDisplayWindow (g, lcd, juce::Colour (0xff0b0c0d));
            g.setColour (accent);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::bold)));
            g.drawFittedText (chordText, lcd.reduced (10.0f, 6.0f).toNearestInt(), juce::Justification::topLeft, 6, 0.8f);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 10).withTrimmedTop (HardwareStyle::panelHeaderHeight);
            styleArea = r.removeFromLeft (200);
            r.removeFromLeft (16);
            auto detail = r.removeFromRight (230);
            r.removeFromRight (16);
            padArea = r;

            auto styles = styleArea.withTrimmedTop (18);
            const int rows = juce::jmax (1, (styleButtons.size() + 1) / 2);

            for (int i = 0; i < styleButtons.size(); ++i)
                styleButtons[i]->setBounds (styles.getX() + (i % 2) * (styles.getWidth() / 2), styles.getY() + (i / 2) * juce::jmin (44, styles.getHeight() / rows),
                                            styles.getWidth() / 2, juce::jmin (44, styles.getHeight() / rows) - 2);

            pad.setBounds (padArea.withTrimmedTop (18));

            chordsArea = detail.removeFromTop (150);
            detail.removeFromTop (12);
            octaveCaption = detail.removeFromTop (14);
            auto row = detail.removeFromTop (32);
            lowerButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2));
            higherButton.setBounds (row.reduced (2));
            detail.removeFromTop (8);
            takeButton.setBounds (detail.removeFromTop (32).reduced (2));
            detail.removeFromTop (8);
            soundButton.setBounds (detail.removeFromTop (32).reduced (2));
        }

        te::MidiClip* getClip() const   { return clip.get(); }

    private:
        te::MidiClip::Ptr clip;
        Settings settings;
        HardwareStyle::Look look;
        HardwareStyle::KeysLookAndFeel keys;
        juce::OwnedArray<juce::TextButton> styleButtons;
        XYPad pad;
        juce::TextButton lowerButton { "Lower" }, higherButton { "Higher" }, takeButton { "New Take" }, soundButton { "Sound..." };
        juce::Rectangle<int> styleArea, padArea, chordsArea, octaveCaption;
        juce::String chordText;
        bool regeneratePending = false;

        void showSettings()
        {
            for (int i = 0; i < styleButtons.size(); ++i)
            {
                styleButtons[i]->getProperties().set ("lit", i == settings.style);
                styleButtons[i]->repaint();
            }

            pad.x = settings.complexity;
            pad.y = settings.loudness;
            pad.repaint();
            takeButton.setButtonText ("Take " + juce::String (settings.variation) + " >");
            updateChordText();
            repaint();
        }

        // The chords under the region, as the players read them.
        void updateChordText()
        {
            if (clip == nullptr)
                return;

            auto& ts = clip->edit.tempoSequence;
            const double from = ts.toBeats (clip->getPosition().getStart()).inBeats(), to = ts.toBeats (clip->getPosition().getEnd()).inBeats();
            juce::StringArray names;

            for (auto& c : ChordTrack::getChords (clip->edit))
                if (c.beat < to - 1.0e-6 && (c.beat >= from - 1.0e-6 || names.isEmpty()))
                    names.add (ChordTrack::getNoteName (c.root) + c.quality);

            const auto text = names.isEmpty() ? juce::String ("(none yet: the player writes a I-V-vi-IV)") : names.joinIntoString ("  ");

            if (text != chordText)
            {
                chordText = text;
                repaint (chordsArea);
            }
        }

        void changed (bool now)
        {
            showSettings();

            if (now)
                regenerate();
            else
                regeneratePending = true;
        }

        void timerCallback() override
        {
            updateChordText();

            if (regeneratePending)
            {
                regeneratePending = false;
                regenerate();
            }
        }

        void regenerate()
        {
            if (clip == nullptr)
                return;

            clip->edit.getUndoManager().beginNewTransaction (settings.player == Player::bass ? "Bass Player" : settings.player == Player::keys ? "Keyboard Player" : "Synth Player");
            clip->setName (juce::String (settings.player == Player::bass ? "Bass Player: " : settings.player == Player::keys ? "Keyboard Player: " : "Synth Player: ")
                           + styleNames (settings.player)[settings.style]);
            generate (*clip, settings);
            updateChordText();
            repaint();
        }
    };

    class PlayerWindow : public juce::DocumentWindow
    {
    public:
        explicit PlayerWindow (te::MidiClip& clip)
            : DocumentWindow ("Session Player", PT::panelBg, DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (editor = new PlayerEditor (clip), true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            setAlwaysOnTop (true);
        }

        void closeButtonPressed() override;
        PlayerEditor* editor = nullptr;
    };

    std::unique_ptr<PlayerWindow>& window()
    {
        static std::unique_ptr<PlayerWindow> w;
        return w;
    }

    void PlayerWindow::closeButtonPressed()   { juce::MessageManager::callAsync ([] { window().reset(); }); }
}

void showEditor (te::MidiClip& clip)
{
    auto& w = window();

    if (w != nullptr)
    {
        w->editor->setClip (clip);
        w->toFront (true);
        return;
    }

    w = std::make_unique<PlayerWindow> (clip);
}

void closeEditor()   { window().reset(); }

juce::Image renderEditor (te::MidiClip& clip)
{
    PlayerEditor editor (clip);
    return editor.createComponentSnapshot (editor.getLocalBounds());
}

//==============================================================================
juce::String test (te::Edit& edit)
{
    juce::String r;

    // Am F C G, a bar each, from bar 1.
    ChordTrack::clearRange (edit, 0.0, 1.0e6);
    const std::pair<int, const char*> song[] = { { 9, "m" }, { 5, "" }, { 0, "" }, { 7, "" } };

    for (int i = 0; i < 4; ++i)
    {
        ChordTrack::Chord c;
        c.beat = i * 4.0;
        c.root = song[i].first;
        c.quality = song[i].second;
        ChordTrack::setChord (edit, c);
    }

    const auto chords = ChordTrack::getChords (edit);

    for (auto player : { Player::bass, Player::keys, Player::synth })
    {
        auto* track = addTrack (edit, player, te::TimePosition(), 4);
        auto* clip = track != nullptr ? dynamic_cast<te::MidiClip*> (track->getClips().getFirst()) : nullptr;

        if (clip == nullptr)
            return r + "FAIL: no region";

        r << track->getName() << " (" << [&] { for (auto* p : track->pluginList) if (auto* ip = dynamic_cast<InstrumentPlayer*> (p)) return ip->getPresetName(); return juce::String ("?"); }() << "):" << juce::newLine;

        for (int style = 0; style < styleNames (player).size(); ++style)
        {
            Settings s;
            s.player = player;
            s.style = style;
            s.complexity = 0.7f;
            generate (*clip, s);

            // Checked against the chords: bass notes on a chord's first beat are
            // its root; keys notes are in the chord.
            int notes = 0, onChord = 0, chordTones = 0, rootsOnChange = 0, changes = 0, lo = 127, hi = 0;
            double loBeat = 0.0;

            for (auto* n : clip->getSequence().getNotes())
            {
                ++notes;
                if (n->getNoteNumber() < lo)
                    loBeat = n->getStartBeat().inBeats();

                lo = juce::jmin (lo, n->getNoteNumber());
                hi = juce::jmax (hi, n->getNoteNumber());
                const auto c = chordAt (chords, n->getStartBeat().inBeats());
                const auto pcs = c.getPitchClasses();

                if (std::find (pcs.begin(), pcs.end(), n->getNoteNumber() % 12) != pcs.end())
                    ++chordTones;

                if (std::abs (n->getStartBeat().inBeats() - c.beat) < 0.01)
                {
                    ++changes;

                    if (n->getNoteNumber() % 12 == c.root)
                        ++rootsOnChange;
                }

                ++onChord;
            }

            r << "  " << styleNames (player)[style].paddedRight (' ', 11) << " notes " << juce::String (notes).paddedLeft (' ', 3)
              << "  chord tones " << juce::String (notes > 0 ? 100 * chordTones / notes : 0).paddedLeft (' ', 3) << "%"
              << "  roots on the changes " << rootsOnChange << "/" << changes
              << "  range " << juce::MidiMessage::getMidiNoteName (lo, true, true, 3) << "-" << juce::MidiMessage::getMidiNoteName (hi, true, true, 3)
              << " (lowest " << lo << " at beat " << juce::String (loBeat, 2) << ")" << juce::newLine;
        }
    }

    return r;
}
}
