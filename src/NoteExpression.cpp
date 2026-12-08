#include "NoteExpression.h"
#include "pt/PTColours.h"

namespace NoteExpression
{
namespace
{
    class ControllersPanel : public juce::Component
    {
    public:
        explicit ControllersPanel (te::Engine& e)
        {
            note.setText ("Tick the MIDI inputs that are MPE controllers (Seaboard, Linnstrument, Osmose, Continuum...). "
                          "What they play records each note's own pitch bend, pressure and slide; the clip plays them back as MPE, "
                          "and the MIDI editor's bottom lane edits them. Known controllers are ticked for you.",
                          juce::dontSendNotification);
            note.setColour (juce::Label::textColourId, PT::textSecondary);
            note.setJustificationType (juce::Justification::topLeft);
            addAndMakeVisible (note);

            for (auto& d : e.getDeviceManager().getMidiInDevices())
                if (auto* in = dynamic_cast<te::PhysicalMidiInputDevice*> (d.get()))
                {
                    auto* box = boxes.add (new juce::ToggleButton (in->getName()));
                    box->setToggleState (in->recordToNoteAutomation, juce::dontSendNotification);
                    // (Weakly: a dialog left open until quitting mustn't keep the device past the engine.)
                    std::weak_ptr<te::MidiInputDevice> device (d);
                    box->onClick = [box, device]
                    {
                        if (auto dev = device.lock())
                            setMpeController (*dev, box->getToggleState());
                    };
                    addAndMakeVisible (box);
                }

            if (boxes.isEmpty())
            {
                none.setText ("(No MIDI inputs found.)", juce::dontSendNotification);
                addAndMakeVisible (none);
            }

            setSize (440, 110 + juce::jmax (1, boxes.size()) * 28);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (14);
            note.setBounds (r.removeFromTop (70));
            none.setBounds (r.removeFromTop (26));

            for (auto* b : boxes)
                b->setBounds (r.removeFromTop (28));
        }

    private:
        juce::Label note, none;
        juce::OwnedArray<juce::ToggleButton> boxes;
    };
}

void showControllersDialog (te::Engine& engine)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new ControllersPanel (engine));
    o.dialogTitle = "MPE Controllers";
    o.dialogBackgroundColour = PT::panelBg;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

//==============================================================================
juce::String test (te::Edit& edit)
{
    juce::String r;
    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);

    if (track == nullptr)
        return "no track";

    track->setName ("MPE");
    auto& ts = edit.tempoSequence;
    const auto clipEnd = ts.toTime (te::BeatPosition::fromBeats (8.0));
    auto clip = track->insertMIDIClip ({ te::TimePosition(), clipEnd }, nullptr);

    if (clip == nullptr)
        return "no clip";

    // What an MPE controller sends: a note per channel, each with its own bend
    // (member channels bend +-48 semitones), pressure (channel pressure) and slide (CC74).
    juce::MidiMessageSequence played;
    auto at = [&ts] (double beat) { return ts.toTime (te::BeatPosition::fromBeats (beat)).inSeconds(); };

    played.addEvent (juce::MidiMessage::noteOn (2, 60, (juce::uint8) 100), at (1.0));

    for (int i = 0; i <= 20; ++i)
    {
        const double beat = 1.0 + i * 0.1;
        const int bend = 8192 + juce::roundToInt (8191.0 * (2.0 * i / 20.0) / 48.0);   // up to +2 semitones
        played.addEvent (juce::MidiMessage::pitchWheel (2, bend), at (beat));
        played.addEvent (juce::MidiMessage::channelPressureChange (2, i * 6), at (beat));
        played.addEvent (juce::MidiMessage::controllerEvent (2, 74, 64 + i), at (beat));
    }

    played.addEvent (juce::MidiMessage::noteOff (2, 60), at (4.0));
    played.addEvent (juce::MidiMessage::noteOn (3, 64, (juce::uint8) 90), at (2.0));
    played.addEvent (juce::MidiMessage::noteOff (3, 64), at (5.0));
    played.sort();
    played.updateMatchedPairs();

    clip->getSequence().importFromEditTimeSequenceWithNoteExpression (played, &edit, te::TimePosition(), nullptr);
    auto& notes = clip->getSequence().getNotes();
    r << "recorded: " << notes.size() << " notes" << juce::newLine;

    for (auto* n : notes)
    {
        const auto bends = pointsOf (*n, bend);
        float maxBend = 0.0f;

        for (auto& p : bends)
            maxBend = juce::jmax (maxBend, p.value);

        r << "  key " << n->getNoteNumber() << " at beat " << juce::String (n->getStartBeat().inBeats(), 2) << ": bend "
          << (int) bends.size() << " points (up to " << juce::String (maxBend, 2) << " st), pressure " << (int) pointsOf (*n, pressure).size()
          << ", slide " << (int) pointsOf (*n, slide).size() << juce::newLine;
    }

    useMpeWhereThereIsExpression (edit);
    r << "clip in MPE mode: " << (clip->getMPEMode() ? "yes" : "no") << juce::newLine;

    // Played back: each note on its own channel, with its own curves.
    auto playback = clip->getSequence().exportToPlaybackMidiSequence (*clip, te::MidiList::TimeBase::beats, true);
    std::map<int, std::array<int, 4>> perChannel;   // channel -> note-ons, bends, pressures, CC74s
    int maxBendValue = 8192;

    for (auto* e : playback)
    {
        auto& m = e->message;
        auto& counts = perChannel[m.getChannel()];

        if (m.isNoteOn())             ++counts[0];
        if (m.isPitchWheel())         { ++counts[1]; maxBendValue = juce::jmax (maxBendValue, m.getPitchWheelValue()); }
        if (m.isChannelPressure())    ++counts[2];
        if (m.isController() && m.getControllerNumber() == 74)   ++counts[3];
    }

    r << "played back:";

    for (auto& [channel, c] : perChannel)
        if (c[0] + c[1] + c[2] + c[3] > 0)
            r << " ch" << channel << " (" << c[0] << " note, " << c[1] << " bends, " << c[2] << " pressures, " << c[3] << " slides)";

    r << "; highest bend " << maxBendValue << juce::newLine;

    // Drawing into the second note: a bend up a semitone over its first beat; undone.
    if (notes.size() >= 2)
    {
        auto* second = notes[1];
        juce::UndoManager um;
        um.beginNewTransaction ("draw");
        const int drawn = draw (*second, bend, 0.0, 1.0, [] (double b) { return (float) b; }, &um);
        const auto after = pointsOf (*second, bend);
        r << "drawn into key " << second->getNoteNumber() << ": " << drawn << " points, last " << juce::String (after.empty() ? 0.0f : after.back().value, 2)
          << " st at beat " << juce::String (after.empty() ? 0.0 : after.back().beat, 3);
        um.undo();
        r << "; undone: " << (int) pointsOf (*second, bend).size() << " points" << juce::newLine;
    }

    return r;
}
}
