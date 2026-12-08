#include "ChordTools.h"
#include "ChordTrack.h"
#include "ParamKnob.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

namespace ChordTools
{
namespace
{
    const juce::Colour chordAccent (0xffd08a3e);

    struct Fixed { const char* name; std::vector<int> intervals; };

    const std::vector<Fixed>& fixedTypes()
    {
        static const std::vector<Fixed> f =
        {
            { "Major", { 0, 4, 7 } }, { "Minor", { 0, 3, 7 } }, { "Power (5)", { 0, 7, 12 } },
            { "Major 7", { 0, 4, 7, 11 } }, { "Minor 7", { 0, 3, 7, 10 } }, { "Dominant 7", { 0, 4, 7, 10 } },
            { "Sus2", { 0, 2, 7 } }, { "Sus4", { 0, 5, 7 } }, { "Add9", { 0, 4, 7, 14 } },
            { "Diminished", { 0, 3, 6 } }, { "Augmented", { 0, 4, 8 } }, { "Octaves", { 0, 12 } },
        };

        return f;
    }
}

const juce::StringArray& typeNames()
{
    static const juce::StringArray names = []
    {
        juce::StringArray n { "In key (triads)", "In key (7ths)" };

        for (auto& f : fixedTypes())
            n.add (f.name);

        return n;
    }();

    return names;
}

// The chord into a fixed buffer (no allocation: the Trigger calls this on the audio thread).
// Returns how many notes, sorted, all within 0-127.
static int buildChord (int note, int type, const SongKey::Key& keyIn, int inversion, int spread, std::array<int, 8>& notes)
{
    int count = 0;

    if (type <= 1)
    {
        // The scale's chord on the note (C major when the song has no key).
        auto key = keyIn.isSet() ? keyIn : SongKey::Key { 0, 0 };
        const int base = key.snap (note);
        const auto& steps = SongKey::scales()[(size_t) juce::jlimit (0, (int) SongKey::scales().size() - 1, key.scale)].steps;
        const int n = (int) steps.size();
        const int pc = ((base - key.root) % 12 + 12) % 12;
        int degree = 0;

        for (int i = 0; i < n; ++i)
            if (steps[(size_t) i] == pc)
                degree = i;

        for (int k = 0; k < (type == 1 ? 4 : 3); ++k)
        {
            const int index = degree + k * 2;
            notes[(size_t) count++] = base + steps[(size_t) (index % n)] + 12 * (index / n) - steps[(size_t) degree];
        }
    }
    else
    {
        const auto& f = fixedTypes()[(size_t) juce::jlimit (0, (int) fixedTypes().size() - 1, type - 2)];

        for (auto i : f.intervals)
            if (count < 6)
                notes[(size_t) count++] = note + i;
    }

    // Inversions: the lowest note up an octave, one per step.
    for (int i = 0; i < inversion && count > 1; ++i)
    {
        const int lowest = notes[0];

        for (int k = 1; k < count; ++k)
            notes[(size_t) k - 1] = notes[(size_t) k];

        notes[(size_t) count - 1] = lowest + 12;
    }

    // Spread: open (the second note an octave up) or wide (also the root doubled an octave down).
    if (spread >= 1 && count >= 3)
        notes[1] += 12;

    if (spread >= 2 && count < 8)
        notes[(size_t) count++] = notes[0] - 12;

    std::sort (notes.begin(), notes.begin() + count);

    // In range, no repeats.
    int kept = 0;

    for (int i = 0; i < count; ++i)
        if (notes[(size_t) i] >= 0 && notes[(size_t) i] <= 127 && (kept == 0 || notes[(size_t) kept - 1] != notes[(size_t) i]))
            notes[(size_t) kept++] = notes[(size_t) i];

    return kept;
}

juce::Array<int> chordFor (int note, int type, const SongKey::Key& key, int inversion, int spread)
{
    std::array<int, 8> buffer {};
    const int count = buildChord (note, type, key, inversion, spread, buffer);
    juce::Array<int> notes;

    for (int i = 0; i < count; ++i)
        notes.add (buffer[(size_t) i]);

    return notes;
}

juce::String nameOf (const juce::Array<int>& pitches, int& rootOut, juce::String& qualityOut)
{
    if (pitches.isEmpty())
        return {};

    // Each note tried as the root (the lowest first); an inversion gets its bass after a slash ("C/E").
    const int bass = pitches.getFirst();

    for (auto candidate : pitches)
    {
        std::vector<int> intervals;

        for (auto p : pitches)
        {
            const int i = ((p - candidate) % 12 + 12) % 12;

            if (std::find (intervals.begin(), intervals.end(), i) == intervals.end())
                intervals.push_back (i);
        }

        std::sort (intervals.begin(), intervals.end());

        for (auto& q : ChordTrack::getQualities())
        {
            auto want = q.intervals;

            for (auto& w : want)
                w %= 12;

            std::sort (want.begin(), want.end());
            want.erase (std::unique (want.begin(), want.end()), want.end());

            if (want == intervals)
            {
                rootOut = candidate % 12;
                qualityOut = q.suffix;
                const auto name = ChordTrack::getNoteName (rootOut) + q.suffix;
                return candidate % 12 == bass % 12 ? name : name + "/" + ChordTrack::getNoteName (bass % 12);
            }
        }
    }

    rootOut = bass % 12;
    qualityOut = {};
    return ChordTrack::getNoteName (rootOut);
}

//==============================================================================
const char* TriggerPlugin::xmlTypeName = "tonematicChordTrigger";

TriggerPlugin::TriggerPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto make = [this] (const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range, float def,
                        std::function<juce::String (float)> text)
    {
        auto* value = values.add (new juce::CachedValue<float>());
        value->referTo (state, id, getUndoManager(), def);
        auto p = addParam (id, name, range, std::move (text), [] (const juce::String& s) { return s.getFloatValue(); });
        p->attachToCurrentValue (*value);
        return p;
    };

    type      = make ("type", "Chord", { 0.0f, (float) typeNames().size() - 1.0f, 1.0f }, 0.0f,
                      [] (float v) { return typeNames()[juce::roundToInt (v)]; });
    inversion = make ("inversion", "Inversion", { 0.0f, 3.0f, 1.0f }, 0.0f,
                      [] (float v) { const int n = juce::roundToInt (v); return n == 0 ? juce::String ("Root") : juce::String (n) + (n == 1 ? "st" : n == 2 ? "nd" : "rd"); });
    spread    = make ("spread", "Spread", { 0.0f, 2.0f, 1.0f }, 0.0f,
                      [] (float v) { const int n = juce::roundToInt (v); return n == 0 ? "Close" : n == 1 ? "Open" : "Wide"; });
    octave    = make ("octave", "Octave", { -2.0f, 2.0f, 1.0f }, 0.0f,
                      [] (float v) { const int n = juce::roundToInt (v); return (n > 0 ? "+" : "") + juce::String (n); });
    strum     = make ("strum", "Strum", { 0.0f, 120.0f, 1.0f }, 0.0f,
                      [] (float v) { return v < 0.5f ? juce::String ("Off") : juce::String (juce::roundToInt (v)) + " ms"; });

    for (auto& p : playing)
        p.fill (-1);

    timerCallback();
    startTimer (300);
}

TriggerPlugin::~TriggerPlugin()
{
    stopTimer();
    notifyListenersOfDeletion();

    for (auto* p : getAutomatableParameters())
        p->detachFromCurrentValue();
}

void TriggerPlugin::timerCallback()
{
    const auto key = SongKey::get (edit);
    keyRoot = key.root;
    keyScale = key.scale;
}

void TriggerPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (auto* p : getAutomatableParameters())
        if (v.hasProperty (p->paramID))
            p->setParameter ((float) v[p->paramID], juce::dontSendNotification);
}

void TriggerPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    pending.reserve (256);
    waiting.reserve (256);
    out.reserve (512);
    reset();
}

void TriggerPlugin::reset()
{
    pending.clear();

    for (auto& p : playing)
        p.fill (-1);
}

void TriggerPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.bufferForMidiMessages != nullptr && fc.bufferNumSamples > 0)
        process (*fc.bufferForMidiMessages, fc.bufferNumSamples / juce::jmax (1.0, sampleRate));
}

void TriggerPlugin::process (te::MidiMessageArray& midi, double blockSeconds)
{
    out.clear();

    if (midi.isAllNotesOff)
    {
        pending.clear();

        for (auto& p : playing)
            p.fill (-1);
    }

    auto emit = [this, blockSeconds] (juce::MidiMessage m, double t)
    {
        if (t < blockSeconds)
        {
            out.addMidiMessage (m, juce::jmax (0.0, t), {});
        }
        else if (pending.size() < pending.capacity())
        {
            m.setTimeStamp (t - blockSeconds);
            pending.push_back (m);
        }
    };

    waiting.clear();
    waiting.swap (pending);

    for (auto& m : waiting)
        emit (m, m.getTimeStamp());

    const SongKey::Key key { keyRoot.load(), keyScale.load() };
    const int chordType = juce::roundToInt (type->getCurrentValue());
    const int inv = juce::roundToInt (inversion->getCurrentValue()), spr = juce::roundToInt (spread->getCurrentValue());
    const int shift = juce::roundToInt (octave->getCurrentValue()) * 12;
    const double strumSeconds = strum->getCurrentValue() / 1000.0;

    for (auto& m : midi)
    {
        const int ch = juce::jlimit (1, 16, m.getChannel());
        const double t = m.getTimeStamp();

        if (m.isNoteOn())
        {
            auto& slot = playing[(size_t) ((ch - 1) * 128 + m.getNoteNumber())];
            std::array<int, 8> chord {};
            const int count = buildChord (m.getNoteNumber() + shift, chordType, key, inv, spr, chord);
            slot.fill (-1);

            for (int i = 0; i < count && i < maxChordNotes; ++i)
            {
                slot[(size_t) i] = chord[(size_t) i];
                emit (juce::MidiMessage::noteOn (ch, chord[(size_t) i], m.getVelocity()), t + strumSeconds * i);
            }
        }
        else if (m.isNoteOff())
        {
            auto& slot = playing[(size_t) ((ch - 1) * 128 + m.getNoteNumber())];

            for (int i = 0; i < maxChordNotes; ++i)
                if (slot[(size_t) i] >= 0)
                    emit (juce::MidiMessage::noteOff (ch, slot[(size_t) i], m.getVelocity()), t + strumSeconds * i);

            slot.fill (-1);
        }
        else
        {
            emit (m, t);
        }
    }

    out.sortByTimestamp();
    midi.swapWith (out);
    midi.isAllNotesOff = out.isAllNotesOff;
}

namespace
{
    class TriggerEditor : public te::Plugin::EditorComponent, private juce::Timer
    {
    public:
        explicit TriggerEditor (TriggerPlugin& p) : plugin (p)
        {
            for (auto [param, label] : { std::pair { p.type.get(), "CHORD" }, std::pair { p.inversion.get(), "INVERSION" },
                                         std::pair { p.spread.get(), "SPREAD" }, std::pair { p.octave.get(), "OCTAVE" },
                                         std::pair { p.strum.get(), "STRUM" } })
                addAndMakeVisible (knobs.add (new ParamKnob (*param, label, chordAccent)));

            setSize (560, 214);
            startTimerHz (10);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            const SongKey::Key key { plugin.keyRoot.load(), plugin.keyScale.load() };
            HardwareStyle::drawPanel (g, getLocalBounds(), "Chord Trigger", "ToneMatic  /  MIDI FX", chordAccent,
                                      "One note in, a chord out. In key: the song's key (" + key.getName() + ").");
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20, 10).withTrimmedTop (62);
            const int w = r.getWidth() / knobs.size();

            for (auto* k : knobs)
                k->setBounds (r.removeFromLeft (w).reduced (4, 0));
        }

    private:
        TriggerPlugin& plugin;
        juce::OwnedArray<ParamKnob> knobs;

        void timerCallback() override
        {
            for (auto* k : knobs)
                k->refresh();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> TriggerPlugin::createEditor()
{
    return std::make_unique<TriggerEditor> (*this);
}

//==============================================================================
namespace
{
    class Pads : public juce::Component, private juce::Timer
    {
    public:
        Pads (te::Edit& e, std::function<te::AudioTrack*()> target) : edit (e), targetTrack (std::move (target))
        {
            addAndMakeVisible (keyButton);
            keyButton.onClick = [this] { SongKey::showMenu (edit, &keyButton, [this] { repaint(); }); };
            addAndMakeVisible (writeButton);
            writeButton.setClickingTogglesState (true);
            writeButton.setTooltip ("Write: each pad also goes into the Chord track at the playhead, and the playhead moves on a bar");
            addAndMakeVisible (octaveBox);
            octaveBox.addItemList ({ "Around C1", "Around C2", "Around C3 (middle C)", "Around C4" }, 1);
            octaveBox.setSelectedId (3, juce::dontSendNotification);
            setWantsKeyboardFocus (true);
            setSize (720, 300);
            startTimerHz (4);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            auto top = r.removeFromTop (28);
            keyButton.setBounds (top.removeFromLeft (180));
            top.removeFromLeft (8);
            octaveBox.setBounds (top.removeFromLeft (170));   // ("Around C3 (middle C)" in full)
            writeButton.setBounds (top.removeFromRight (150));
            r.removeFromTop (10);
            padArea = r;
        }

        juce::Rectangle<int> padBounds (int row, int degree) const
        {
            auto r = padArea;
            const int h = r.getHeight() / 2, w = r.getWidth() / 7;
            return juce::Rectangle<int> (r.getX() + degree * w, r.getY() + row * h, w, h).reduced (4);
        }

        SongKey::Key key() const   { auto k = SongKey::get (edit); return k.isSet() ? k : SongKey::Key { 0, 0 }; }

        juce::Array<int> chordOf (int row, int degree) const
        {
            const int base = 12 * (octaveBox.getSelectedId() + 2);   // (C3 = 60, as the MIDI editor names notes)
            return key().chordOn (degree, row == 1, base);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            static const char* roman[] = { "I", "II", "III", "IV", "V", "VI", "VII" };
            const auto k = key();

            for (int row = 0; row < 2; ++row)
                for (int d = 0; d < (int) SongKey::scales()[(size_t) k.scale].steps.size() && d < 7; ++d)
                {
                    auto b = padBounds (row, d);
                    const bool down = row == downRow && d == downDegree;
                    int root = 0;
                    juce::String quality;
                    const auto name = nameOf (chordOf (row, d), root, quality);
                    g.setColour (down ? chordAccent : PT::recessedBg.brighter (row == 0 ? 0.08f : 0.0f));
                    g.fillRoundedRectangle (b.toFloat(), 6.0f);
                    g.setColour (chordAccent.withAlpha (down ? 1.0f : 0.5f));
                    g.drawRoundedRectangle (b.toFloat().reduced (0.5f), 6.0f, 1.5f);
                    g.setColour (down ? juce::Colours::black : PT::textPrimary);
                    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
                    g.drawText (name, b.withTrimmedBottom (b.getHeight() / 3), juce::Justification::centredBottom);
                    g.setColour (down ? juce::Colours::black : PT::textSecondary);
                    g.setFont (juce::FontOptions (12.0f));
                    g.drawText (juce::String (roman[d]) + "   key " + (row == 0 ? juce::String (d + 1) : "Shift+" + juce::String (d + 1)),
                                b.withTrimmedTop (b.getHeight() * 2 / 3), juce::Justification::centredTop);
                }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            for (int row = 0; row < 2; ++row)
                for (int d = 0; d < 7; ++d)
                    if (padBounds (row, d).contains (e.getPosition()))
                        press (row, d);
        }

        void mouseUp (const juce::MouseEvent&) override   { release(); }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int c = k.getKeyCode();

            if (c >= '1' && c <= '7')
            {
                if (downDegree < 0)
                    press (k.getModifiers().isShiftDown() ? 1 : 0, c - '1');

                return true;
            }

            return false;
        }

        bool keyStateChanged (bool isDown) override
        {
            if (! isDown && downDegree >= 0)
            {
                bool anyDown = false;

                for (int c = '1'; c <= '7'; ++c)
                    anyDown = anyDown || juce::KeyPress::isKeyCurrentlyDown (c);

                if (! anyDown)
                    release();
            }

            return false;
        }

    private:
        te::Edit& edit;
        std::function<te::AudioTrack*()> targetTrack;
        juce::TextButton keyButton { "Key" }, writeButton { "Write to Chord Track" };
        juce::ComboBox octaveBox;
        juce::Rectangle<int> padArea;
        int downRow = -1, downDegree = -1;

        void press (int row, int degree)
        {
            if (degree >= (int) SongKey::scales()[(size_t) key().scale].steps.size())
                return;

            downRow = row;
            downDegree = degree;
            const auto chord = chordOf (row, degree);

            if (auto* t = targetTrack ? targetTrack() : nullptr)
            {
                juce::Array<int> velocities;

                for (int i = 0; i < chord.size(); ++i)
                    velocities.add (100);

                t->playGuideNotes (chord, te::MidiChannel (1), velocities, true);
            }

            if (writeButton.getToggleState())
            {
                int root = 0;
                juce::String quality;
                nameOf (chord, root, quality);
                auto& transport = edit.getTransport();
                auto& seq = edit.tempoSequence;
                const auto bar = seq.toBarsAndBeats (transport.getPosition()).bars;
                const auto beat = seq.toBeats (seq.toTime (te::tempo::BarsAndBeats { bar, {} })).inBeats();
                edit.getUndoManager().beginNewTransaction ("Chord Pad");
                ChordTrack::setChord (edit, { beat, root, quality });
                transport.setPosition (seq.toTime (te::tempo::BarsAndBeats { bar + 1, {} }));
            }

            repaint();
        }

        void release()
        {
            if (auto* t = targetTrack ? targetTrack() : nullptr)
                t->turnOffGuideNotes();

            downRow = downDegree = -1;
            repaint();
        }

        void timerCallback() override
        {
            const auto text = "Key: " + SongKey::get (edit).getName() + (SongKey::get (edit).isSet() ? "" : " (C major)");

            if (keyButton.getButtonText() != text)
            {
                keyButton.setButtonText (text);
                repaint();
            }
        }
    };
}

PadsWindow::PadsWindow (te::Edit& edit, std::function<te::AudioTrack*()> targetTrack)
    : juce::DocumentWindow ("Chord Pads", PT::panelBg, juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Pads (edit, std::move (targetTrack)), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight());
}

//==============================================================================
juce::String test()
{
    juce::String r;
    auto names = [] (const juce::Array<int>& notes)
    {
        juce::StringArray s;

        for (auto n : notes)
            s.add (juce::String (n));

        int root = 0;
        juce::String quality;
        return s.joinIntoString (" ") + " (" + nameOf (notes, root, quality) + ")";
    };

    const SongKey::Key aMinor { 9, 1 }, cMajor { 0, 0 };
    r << "in C major: D " << names (chordFor (62, 0, cMajor, 0, 0)) << ", G7 " << names (chordFor (67, 1, cMajor, 0, 0))
      << ", B " << names (chordFor (71, 0, cMajor, 0, 0)) << ", C# (not in the key) " << names (chordFor (61, 0, cMajor, 0, 0)) << juce::newLine;
    r << "in A minor: E " << names (chordFor (64, 0, aMinor, 0, 0)) << "; fixed Dominant 7 on F " << names (chordFor (65, 2 + 5, aMinor, 0, 0))
      << "; C major 1st inversion " << names (chordFor (60, 2, cMajor, 1, 0)) << ", open " << names (chordFor (60, 2, cMajor, 0, 1)) << juce::newLine;

    r << "pads in D dorian: ";
    const SongKey::Key dDorian { 2, 4 };

    for (int d = 0; d < 7; ++d)
        r << names (dDorian.chordOn (d, false, 48)).fromFirstOccurrenceOf ("(", false, false).upToFirstOccurrenceOf (")", false, false) << " ";

    r << juce::newLine;
    return r;
}
}
