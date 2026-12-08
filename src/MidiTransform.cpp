#include "MidiTransform.h"
#include "NoteExtras.h"

namespace MidiTransform
{
juce::StringArray actionNames()
{
    return { "Select them", "Delete them", "Set velocity to", "Add to velocity", "Scale velocity (%)", "Randomise velocity (+/-)",
             "Transpose (semitones)", "Set length (beats)", "Scale length (%)", "Set chance (%)" };
}

juce::StringArray presetNames()
{
    return { "(Your own rule)", "Delete tiny notes (shorter than a 1/64)", "Offbeats 20 softer", "Downbeats 10 louder",
             "Ghost notes (velocity under 40) at 50% chance", "Humanise velocity (+/- 8)", "Select everything below C2",
             "Staccato: every note half as long" };
}

Rule preset (int index)
{
    Rule r;

    switch (index)
    {
        case 1: r.lengthMax = 1.0 / 16.0 - 1.0e-6; r.action = Rule::remove; break;
        case 2: r.position = Rule::offTheBeat; r.action = Rule::addVelocity; r.amount = -20; break;
        case 3: r.position = Rule::onDownbeats; r.action = Rule::addVelocity; r.amount = 10; break;
        case 4: r.velocityMax = 39; r.action = Rule::setChance; r.amount = 50; break;
        case 5: r.action = Rule::randomVelocity; r.amount = 8; break;
        case 6: r.pitchMax = 47; r.action = Rule::select; break;   // C2 = 48 (C3 = 60)
        case 7: r.action = Rule::scaleLength; r.amount = 50; break;
        default: break;
    }

    return r;
}

bool matches (const te::MidiNote& n, const Rule& r, int beatsPerBar)
{
    if (n.getNoteNumber() < r.pitchMin || n.getNoteNumber() > r.pitchMax)  return false;
    if (n.getVelocity() < r.velocityMin || n.getVelocity() > r.velocityMax) return false;

    const double length = n.getLengthBeats().inBeats();

    if (length < r.lengthMin || length > r.lengthMax)
        return false;

    const double beat = n.getStartBeat().inBeats();
    const double tolerance = 0.03;
    const bool onBeat = std::abs (beat - std::round (beat)) < tolerance;

    switch (r.position)
    {
        case Rule::onTheBeat:   return onBeat;
        case Rule::offTheBeat:  return ! onBeat && std::abs (beat * 2.0 - std::round (beat * 2.0)) < tolerance * 2.0;
        case Rule::onDownbeats:
        {
            const double inBar = std::fmod (beat, (double) juce::jmax (1, beatsPerBar));
            return inBar < tolerance || inBar > beatsPerBar - tolerance;
        }
        default:                return true;
    }
}

juce::Array<te::MidiNote*> apply (te::MidiClip& clip, const Rule& r, const juce::Array<te::MidiNote*>& selection, juce::UndoManager* um)
{
    juce::Array<te::MidiNote*> found;
    auto& seq = clip.getSequence();
    const int beatsPerBar = clip.edit.tempoSequence.getTimeSigAt (clip.getPosition().getStart()).numerator;

    for (auto* n : seq.getNotes())
        if ((! r.selectedOnly || selection.contains (n)) && matches (*n, r, beatsPerBar))
            found.add (n);

    juce::Random random;

    for (auto* n : found)
    {
        const int v = n->getVelocity();

        switch (r.action)
        {
            case Rule::remove:          seq.removeNote (*n, um); break;
            case Rule::setVelocity:     n->setVelocity (juce::jlimit (1, 127, juce::roundToInt (r.amount)), um); break;
            case Rule::addVelocity:     n->setVelocity (juce::jlimit (1, 127, v + juce::roundToInt (r.amount)), um); break;
            case Rule::scaleVelocity:   n->setVelocity (juce::jlimit (1, 127, juce::roundToInt (v * r.amount / 100.0)), um); break;
            case Rule::randomVelocity:  n->setVelocity (juce::jlimit (1, 127, v + juce::roundToInt ((random.nextDouble() * 2.0 - 1.0) * r.amount)), um); break;
            case Rule::transpose:       n->setNoteNumber (juce::jlimit (0, 127, n->getNoteNumber() + juce::roundToInt (r.amount)), um); break;
            case Rule::setLength:       n->setStartAndLength (n->getStartBeat(), te::BeatDuration::fromBeats (juce::jmax (1.0 / 64.0, r.amount)), um); break;
            case Rule::scaleLength:     n->setStartAndLength (n->getStartBeat(), te::BeatDuration::fromBeats (juce::jmax (1.0 / 64.0, n->getLengthBeats().inBeats() * r.amount / 100.0)), um); break;
            case Rule::setChance:
                NoteExtras::setChance (*n, (float) (r.amount / 100.0), um);

                if (auto* t = clip.getTrack())
                    NoteExtras::ensureChancePlayer (*t);

                break;
            case Rule::select:
            default: break;
        }
    }

    if (r.action == Rule::remove)
        found.clearQuick();

    return found;
}

//==============================================================================
void showDialog (te::MidiClip& clip, juce::Array<te::MidiNote*> selection, std::function<void (juce::Array<te::MidiNote*>)> done)
{
    auto* w = new juce::AlertWindow ("Transform MIDI", "Find notes by rule, then do one thing to all of them. Ranges are \"low-high\"; pitches as numbers "
                                                       "(C3 = 60) or names (C2-G4).", juce::MessageBoxIconType::NoIcon);
    w->addComboBox ("preset", presetNames(), "Preset");
    w->addTextEditor ("pitch", "0-127", "Pitch");
    w->addTextEditor ("velocity", "1-127", "Velocity");
    w->addTextEditor ("length", "any", "Length in 16ths (e.g. 0-1)");
    w->addComboBox ("position", { "Anywhere", "On the beat", "Off the beat (8ths)", "On downbeats" }, "Where");
    w->addComboBox ("scope", { "Every note in the clip", "Only the selected notes" }, "Look at");
    w->addComboBox ("action", actionNames(), "Then");
    w->addTextEditor ("amount", "0", "Amount");

    for (auto* id : { "preset", "position", "scope", "action" })
        w->getComboBoxComponent (id)->setSelectedItemIndex (0, juce::dontSendNotification);

    w->getComboBoxComponent ("scope")->setSelectedItemIndex (selection.isEmpty() ? 0 : 1, juce::dontSendNotification);

    // A preset fills the fields in.
    auto* presetBox = w->getComboBoxComponent ("preset");
    presetBox->onChange = [w, presetBox]
    {
        const auto r = preset (presetBox->getSelectedItemIndex());
        w->getTextEditor ("pitch")->setText (juce::String (r.pitchMin) + "-" + juce::String (r.pitchMax));
        w->getTextEditor ("velocity")->setText (juce::String (r.velocityMin) + "-" + juce::String (r.velocityMax));
        w->getTextEditor ("length")->setText (r.lengthMin <= 0.0 && r.lengthMax > 1.0e8 ? juce::String ("any")
                                                                                     : juce::String (r.lengthMin * 4.0, 3) + "-" + juce::String (r.lengthMax * 4.0, 3));
        w->getComboBoxComponent ("position")->setSelectedItemIndex ((int) r.position);
        w->getComboBoxComponent ("action")->setSelectedItemIndex ((int) r.action);
        w->getTextEditor ("amount")->setText (juce::String (r.amount));
    };

    w->addButton ("Apply", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    te::Clip::Ptr cp (&clip);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, cp, selection, done] (int result)
    {
        auto* mc = dynamic_cast<te::MidiClip*> (cp.get());

        if (result == 0 || mc == nullptr)
            return;

        auto parsePitch = [] (const juce::String& s)
        {
            if (s.trim().containsOnly ("0123456789"))
                return s.getIntValue();

            static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            auto t = s.trim().toUpperCase();

            for (int pc = 11; pc >= 0; --pc)
                if (t.startsWith (names[pc]))
                    return juce::jlimit (0, 127, pc + (t.substring ((int) strlen (names[pc])).getIntValue() + 2) * 12);

            return 0;
        };

        auto range = [] (const juce::String& s, std::function<double (const juce::String&)> parse, double lo, double hi)
        {
            if (s.trim().equalsIgnoreCase ("any") || s.trim().isEmpty())
                return std::pair { lo, hi };

            // (a dash after the first character splits it, so "-5-5" works too)
            const int dash = s.indexOfChar (1, '-');
            return dash > 0 ? std::pair { parse (s.substring (0, dash)), parse (s.substring (dash + 1)) } : std::pair { parse (s), parse (s) };
        };

        Rule r;
        const auto pitch = range (w->getTextEditorContents ("pitch"), [&parsePitch] (const juce::String& s) { return (double) parsePitch (s); }, 0, 127);
        const auto velocity = range (w->getTextEditorContents ("velocity"), [] (const juce::String& s) { return s.getDoubleValue(); }, 1, 127);
        const auto length = range (w->getTextEditorContents ("length"), [] (const juce::String& s) { return s.getDoubleValue() / 4.0; }, 0.0, 1.0e9);
        r.pitchMin = (int) pitch.first;   r.pitchMax = (int) pitch.second;
        r.velocityMin = (int) velocity.first;   r.velocityMax = (int) velocity.second;
        r.lengthMin = length.first;   r.lengthMax = length.second;
        r.position = (Rule::Position) w->getComboBoxComponent ("position")->getSelectedItemIndex();
        r.selectedOnly = w->getComboBoxComponent ("scope")->getSelectedItemIndex() == 1;
        r.action = (Rule::Action) w->getComboBoxComponent ("action")->getSelectedItemIndex();
        r.amount = w->getTextEditorContents ("amount").getDoubleValue();

        mc->edit.getUndoManager().beginNewTransaction ("Transform MIDI");
        auto found = apply (*mc, r, selection, &mc->edit.getUndoManager());

        if (done)
            done (found);
    }), true);
}

//==============================================================================
juce::String test (te::MidiClip& clip)
{
    juce::String r;
    auto& seq = clip.getSequence();
    auto* um = &clip.edit.getUndoManager();
    seq.clear (um);

    // A bar of 8ths on the hats (42), kick (36) on 1 and 3, snare (38) on 2 and 4, two ghost snares and a 1/128 blip.
    for (int i = 0; i < 8; ++i)
        seq.addNote (42, te::BeatPosition::fromBeats (i * 0.5), te::BeatDuration::fromBeats (0.25), 90, 0, um);

    for (double b : { 0.0, 2.0 })  seq.addNote (36, te::BeatPosition::fromBeats (b), te::BeatDuration::fromBeats (0.5), 110, 0, um);
    for (double b : { 1.0, 3.0 })  seq.addNote (38, te::BeatPosition::fromBeats (b), te::BeatDuration::fromBeats (0.5), 100, 0, um);
    for (double b : { 1.75, 3.75 }) seq.addNote (38, te::BeatPosition::fromBeats (b), te::BeatDuration::fromBeats (0.25), 30, 0, um);
    seq.addNote (49, te::BeatPosition::fromBeats (3.9), te::BeatDuration::fromBeats (1.0 / 32.0), 60, 0, um);

    auto count = [&seq] () { return seq.getNotes().size(); };
    auto velocitiesOf = [&seq] (int pitch)
    {
        juce::StringArray s;

        for (auto* n : seq.getNotes())
            if (n->getNoteNumber() == pitch)
                s.add (juce::String (n->getVelocity()));

        return s.joinIntoString (" ");
    };

    r << "made " << count() << " notes" << juce::newLine;
    apply (clip, preset (1), {}, um);
    r << "delete tiny notes: " << count() << " left" << juce::newLine;
    apply (clip, preset (2), {}, um);
    r << "offbeats 20 softer: hats " << velocitiesOf (42) << juce::newLine;
    apply (clip, preset (4), {}, um);
    int chanced = 0;

    for (auto* n : seq.getNotes())
        chanced += NoteExtras::getChance (*n) < 1.0f ? 1 : 0;

    r << "ghost notes at 50%: " << chanced << " notes with a chance; the track has its chance player: ";
    bool player = false;

    if (auto* t = clip.getTrack())
        for (auto* p : t->pluginList)
            player = player || NoteExtras::isHiddenPlugin (p);

    r << (player ? "yes" : "no") << juce::newLine;
    Rule below;
    below.pitchMax = 40;
    r << "select below E1 (40): " << apply (clip, below, {}, um).size() << " notes (the kicks and snares)" << juce::newLine;
    return r;
}
}
