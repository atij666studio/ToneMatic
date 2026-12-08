#include "NoteExtras.h"
#include "pt/PTColours.h"

namespace NoteExtras
{
static const juce::Identifier chanceProp ("chance"), articProp ("artic"), setType ("ARTICULATIONS"), itemType ("ARTICULATION"),
                              nameProp ("name"), kindProp ("kind"), numberProp ("number"), valueProp ("value");

float getChance (const te::MidiNote& n)
{
    return n.state.hasProperty (chanceProp) ? juce::jlimit (0.0f, 1.0f, (float) n.state[chanceProp]) : 1.0f;
}

void setChance (te::MidiNote& n, float chance, juce::UndoManager* um)
{
    chance = juce::jlimit (0.0f, 1.0f, chance);

    if (chance >= 0.999f)
        n.state.removeProperty (chanceProp, um);
    else
        n.state.setProperty (chanceProp, chance, um);
}

juce::Array<Articulation> getArticulations (const te::Track& t)
{
    juce::Array<Articulation> list;

    for (auto v : t.state.getChildWithName (setType))
        if (v.hasType (itemType))
            list.add ({ v[nameProp].toString(), (Articulation::Kind) (int) v[kindProp], (int) v[numberProp], (int) v.getProperty (valueProp, 127) });

    return list;
}

void setArticulations (te::Track& t, const juce::Array<Articulation>& list)
{
    auto* um = &t.edit.getUndoManager();
    um->beginNewTransaction ("Articulation Set");
    auto existing = t.state.getChildWithName (setType);

    if (existing.isValid())
        t.state.removeChild (existing, um);

    if (list.isEmpty())
        return;

    juce::ValueTree set (setType);

    for (auto& a : list)
        set.appendChild (juce::ValueTree (itemType, { { nameProp, a.name }, { kindProp, (int) a.kind }, { numberProp, a.number }, { valueProp, a.value } }), nullptr);

    t.state.appendChild (set, um);
}

int getArticulation (const te::MidiNote& n)   { return n.state.hasProperty (articProp) ? (int) n.state[articProp] : -1; }

void setArticulation (te::MidiNote& n, int index, juce::UndoManager* um)
{
    if (index < 0)
        n.state.removeProperty (articProp, um);
    else
        n.state.setProperty (articProp, index, um);
}

juce::StringArray presetNames()
{
    return { "Strings (keyswitches C0 up)", "Brass and Winds (keyswitches C0 up)", "Guitar (keyswitches C0 up)", "Strings (CC 32 values)" };
}

juce::Array<Articulation> preset (const juce::String& name)
{
    auto keys = [] (std::initializer_list<const char*> names)
    {
        juce::Array<Articulation> list;
        int note = 24;   // C0, as the MIDI editor names it (C3 = 60)

        for (auto* n : names)
            list.add ({ n, Articulation::keyswitch, note++, 127 });

        return list;
    };

    if (name.startsWith ("Strings (CC"))
    {
        juce::Array<Articulation> list;
        int value = 0;

        for (auto* n : { "Sustain", "Legato", "Staccato", "Spiccato", "Pizzicato", "Tremolo", "Col Legno", "Harmonics" })
            list.add ({ n, Articulation::controller, 32, value++ * 16 });

        return list;
    }

    if (name.startsWith ("Brass"))  return keys ({ "Sustain", "Staccato", "Marcato", "Sforzando", "Swell", "Trill", "Flutter" });
    if (name.startsWith ("Guitar")) return keys ({ "Sustain", "Palm Mute", "Harmonics", "Slide", "Hammer-on", "Dead Note" });

    return keys ({ "Sustain", "Legato", "Staccato", "Spiccato", "Pizzicato", "Tremolo", "Trill" });
}

//==============================================================================
juce::MidiMessageSequence decorate (const te::MidiList& list, te::MidiClip& clip, te::MidiList::TimeBase timeBase, bool mpe,
                                    juce::MidiMessageSequence seq)
{
    if (mpe)
        return seq;

    auto& notes = list.getNotes();
    const auto articulations = clip.getTrack() != nullptr ? getArticulations (*clip.getTrack()) : juce::Array<Articulation>();
    bool any = false;

    for (auto* n : notes)
        any = any || getChance (*n) < 1.0f || (getArticulation (*n) >= 0 && getArticulation (*n) < articulations.size());

    if (! any)
        return seq;

    // The notes that made it into the sequence, as the default builder chose them
    // (MidiList::createDefaultPlaybackMidiSequence), queued per pitch in time order.
    auto& ts = clip.edit.tempoSequence;
    const auto midiStartBeat = clip.getContentStartBeat();
    const auto allowance = te::BeatDuration::fromBeats (0.5);
    const auto first = timeBase == te::MidiList::TimeBase::beatsRaw ? list.getFirstBeatNumber() - allowance
                                                                    : te::BeatPosition() + (ts.toBeats (clip.getPosition().getStart()) - midiStartBeat - allowance);
    const auto last = timeBase == te::MidiList::TimeBase::beatsRaw ? list.getLastBeatNumber() + allowance
                                                                   : te::BeatPosition() + (ts.toBeats (clip.getPosition().getEnd()) - midiStartBeat + allowance);
    std::array<std::vector<const te::MidiNote*>, 128> queued;
    std::array<size_t, 128> next {};

    for (auto* n : notes)
    {
        if (n->getStartBeat() >= last)
            break;

        if (n->getEndBeat() > first)
            queued[(size_t) n->getNoteNumber()].push_back (n);
    }

    // A little before the note: switches land ahead of it.
    const double lead = timeBase == te::MidiList::TimeBase::seconds ? 0.003 : 0.006;
    const int channel = list.getMidiChannel().getChannelNumber();
    juce::MidiMessageSequence result;

    for (int i = 0; i < seq.getNumEvents(); ++i)
    {
        const auto& m = seq.getEventPointer (i)->message;

        if (m.isNoteOn())
        {
            auto& q = queued[(size_t) m.getNoteNumber()];
            auto& k = next[(size_t) m.getNoteNumber()];

            if (k < q.size())
            {
                const auto* note = q[k++];
                const double t = m.getTimeStamp();
                const int ch = juce::jmax (1, m.getChannel());

                if (const int a = getArticulation (*note); a >= 0 && a < articulations.size())
                {
                    const auto& art = articulations.getReference (a);

                    if (art.kind == Articulation::keyswitch)
                    {
                        result.addEvent (juce::MidiMessage::noteOn (ch, juce::jlimit (0, 127, art.number), (juce::uint8) 100), t - lead);
                        result.addEvent (juce::MidiMessage::noteOff (ch, juce::jlimit (0, 127, art.number)), t - lead * 0.5);
                    }
                    else if (art.kind == Articulation::controller)
                    {
                        result.addEvent (juce::MidiMessage::controllerEvent (ch, juce::jlimit (0, 127, art.number), juce::jlimit (0, 127, art.value)), t - lead);
                    }
                    else
                    {
                        result.addEvent (juce::MidiMessage::programChange (ch, juce::jlimit (0, 127, art.number)), t - lead);
                    }
                }

                if (const auto chance = getChance (*note); chance < 1.0f)
                    result.addEvent (juce::MidiMessage::controllerEvent (ch, chanceController, juce::jlimit (0, 127, juce::roundToInt (chance * 127.0f))), t);
            }
        }

        result.addEvent (m, m.getTimeStamp());
    }

    juce::ignoreUnused (channel);
    result.updateMatchedPairs();
    return result;
}

//==============================================================================
void ChancePlugin::reset()
{
    nextChance.fill (-1.0f);
    dropped.fill (false);
}

void ChancePlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.bufferForMidiMessages != nullptr)
        process (*fc.bufferForMidiMessages);
}

void ChancePlugin::process (te::MidiMessageArray& midi)
{
    if (midi.isAllNotesOff)
        reset();

    bool touched = false;

    for (auto& m : midi)
        touched = touched || (m.isController() && m.getControllerNumber() == chanceController) || m.isNoteOff();

    if (! touched)
        return;

    out.clear();

    for (auto& m : midi)
    {
        const int ch = juce::jlimit (1, 16, m.getChannel()) - 1;

        if (m.isController() && m.getControllerNumber() == chanceController)
        {
            nextChance[(size_t) ch] = m.getControllerValue() / 127.0f;
            continue;
        }

        if (m.isNoteOn())
        {
            const auto chance = nextChance[(size_t) ch];
            nextChance[(size_t) ch] = -1.0f;

            if (chance >= 0.0f && random.nextFloat() >= chance)
            {
                dropped[(size_t) (ch * 128 + m.getNoteNumber())] = true;
                continue;
            }
        }
        else if (m.isNoteOff() && dropped[(size_t) (ch * 128 + m.getNoteNumber())])
        {
            dropped[(size_t) (ch * 128 + m.getNoteNumber())] = false;
            continue;
        }

        out.add (m);
    }

    midi.swapWith (out);
    midi.isAllNotesOff = out.isAllNotesOff;
}

bool isHiddenPlugin (te::Plugin* p)   { return dynamic_cast<ChancePlugin*> (p) != nullptr; }

void ensureChancePlayer (te::Track& track)
{
    for (auto* p : track.pluginList)
        if (dynamic_cast<ChancePlugin*> (p) != nullptr)
            return;

    if (auto created = track.edit.getPluginCache().createNewPlugin (ChancePlugin::xmlTypeName, {}))
        track.pluginList.insertPlugin (created, 0, nullptr);   // first: before any MIDI FX and the instrument
}

//==============================================================================
namespace
{
    class ArticulationEditor : public juce::Component, private juce::TableListBoxModel
    {
    public:
        explicit ArticulationEditor (te::Track& t) : track (&t), list (getArticulations (t))
        {
            addAndMakeVisible (table);
            table.setModel (this);
            table.setRowHeight (24);
            auto& h = table.getHeader();
            h.addColumn ("Articulation", 1, 180);
            h.addColumn ("Sends", 2, 130);
            h.addColumn ("Number", 3, 110);
            h.addColumn ("Value", 4, 70);

            for (auto* b : { &addButton, &removeButton, &presetButton, &doneButton })
                addAndMakeVisible (*b);

            addButton.onClick = [this] { list.add ({ "New", Articulation::keyswitch, 24 + list.size(), 127 }); table.updateContent(); };
            removeButton.onClick = [this]
            {
                if (const int r = table.getSelectedRow(); r >= 0)
                    list.remove (r);

                table.updateContent();
            };
            presetButton.onClick = [this]
            {
                juce::PopupMenu m;
                auto names = presetNames();

                for (int i = 0; i < names.size(); ++i)
                    m.addItem (i + 1, names[i]);

                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetButton), [this, names] (int r)
                {
                    if (r > 0)
                    {
                        list = preset (names[r - 1]);
                        table.updateContent();
                        table.repaint();
                    }
                });
            };
            doneButton.onClick = [this]
            {
                if (track != nullptr)
                    setArticulations (*track, list);

                if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                    w->exitModalState (1);
            };

            setSize (540, 360);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            auto buttons = r.removeFromBottom (28);
            doneButton.setBounds (buttons.removeFromRight (90));
            presetButton.setBounds (buttons.removeFromLeft (110));
            buttons.removeFromLeft (6);
            addButton.setBounds (buttons.removeFromLeft (60));
            buttons.removeFromLeft (6);
            removeButton.setBounds (buttons.removeFromLeft (80));
            r.removeFromBottom (8);
            table.setBounds (r);
        }

        void paint (juce::Graphics& g) override   { g.fillAll (PT::panelBg); }

    private:
        te::Track::Ptr track;
        juce::Array<Articulation> list;
        juce::TableListBox table;
        juce::TextButton addButton { "Add" }, removeButton { "Remove" }, presetButton { "Presets..." }, doneButton { "Done" };

        int getNumRows() override   { return list.size(); }

        void paintRowBackground (juce::Graphics& g, int row, int, int, bool selected) override
        {
            g.fillAll (selected ? PT::toolSelected.withAlpha (0.4f) : (row % 2 ? PT::recessedBg : PT::panelBg));
        }

        void paintCell (juce::Graphics&, int, int, int, int, bool) override {}

        juce::Component* refreshComponentForCell (int row, int column, bool, juce::Component* existing) override
        {
            delete existing;

            if (row >= list.size())
                return nullptr;

            if (column == 2)
            {
                auto* box = new juce::ComboBox();
                box->addItemList ({ "Keyswitch note", "Controller (CC)", "Program change" }, 1);
                box->setSelectedId ((int) list[row].kind + 1, juce::dontSendNotification);
                box->onChange = [this, row, box] { list.getReference (row).kind = (Articulation::Kind) (box->getSelectedId() - 1); table.repaint(); };
                return box;
            }

            auto* label = new juce::Label();
            label->setEditable (true);
            label->setColour (juce::Label::textColourId, PT::textPrimary);
            const auto& a = list.getReference (row);
            label->setText (column == 1 ? a.name : column == 3 ? juce::String (a.number) : (a.kind == Articulation::controller ? juce::String (a.value) : "-"),
                            juce::dontSendNotification);
            label->onTextChange = [this, row, column, label]
            {
                auto& item = list.getReference (row);

                if (column == 1)       item.name = label->getText();
                else if (column == 3)  item.number = juce::jlimit (0, 127, label->getText().getIntValue());
                else                   item.value = juce::jlimit (0, 127, label->getText().getIntValue());
            };
            return label;
        }
    };
}

void showArticulationEditor (te::Track& track)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = "Articulation Set - " + track.getName();
    o.content.setOwned (new ArticulationEditor (track));
    o.dialogBackgroundColour = PT::panelBg;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}
}
