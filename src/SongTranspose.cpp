#include "SongTranspose.h"
#include "SongKey.h"
#include "ChordTrack.h"
#include "ClipProcess.h"
#include "DrumKit.h"
#include "InstrumentPlayer.h"
#include "Drummer.h"

namespace SongTranspose
{
bool isDrumTrack (te::Track& track)
{
    for (auto* p : track.pluginList)
        if (dynamic_cast<DrumKit::Plugin*> (p) != nullptr)
            return true;
        else if (auto* player = dynamic_cast<InstrumentPlayer*> (p); player != nullptr && player->getFamily() == "Drum Kits")
            return true;

    if (auto* ct = dynamic_cast<te::ClipTrack*> (&track))
        for (auto* c : ct->getClips())
            if (auto* mc = dynamic_cast<te::MidiClip*> (c); mc != nullptr && Drummer::isDrummerClip (*mc))
                return true;

    return false;
}

Result transpose (te::Edit& edit, int semitones, const Options& options)
{
    Result result;

    if (semitones == 0)
        return result;

    auto* um = &edit.getUndoManager();
    um->beginNewTransaction ("Transpose Song");
    const bool wholeSong = options.range.isEmpty();

    auto inRange = [&] (te::Clip& c) { return wholeSong || options.range.contains (c.getPosition().getStart()); };

    for (auto* track : te::getAudioTracks (edit))
    {
        if (isDrumTrack (*track))
            continue;

        for (auto* c : track->getClips())
        {
            if (! inRange (*c))
                continue;

            if (auto* mc = dynamic_cast<te::MidiClip*> (c); mc != nullptr && options.midi)
            {
                for (auto* n : mc->getSequence().getNotes())
                {
                    n->setNoteNumber (juce::jlimit (0, 127, n->getNoteNumber() + semitones), um);
                    ++result.notes;
                }
            }
            else if (auto* ac = dynamic_cast<te::AudioClipBase*> (c); ac != nullptr && options.audio)
            {
                ClipProcess::transpose (*ac, juce::jlimit (-48.0f, 48.0f, ac->getPitchChange() + (float) semitones), false);
                ++result.audioClips;
            }
        }
    }

    if (options.chords)
    {
        const auto from = wholeSong ? -1.0e9 : edit.tempoSequence.toBeats (options.range.getStart()).inBeats();
        const auto to = wholeSong ? 1.0e9 : edit.tempoSequence.toBeats (options.range.getEnd()).inBeats();

        for (auto v : ChordTrack::getState (edit))
            if (v.hasType (ChordTrack::chordType))
                if (const double b = v[ChordTrack::beatProp]; b >= from && b < to)
                {
                    v.setProperty (ChordTrack::rootProp, (((int) v[ChordTrack::rootProp] + semitones) % 12 + 12) % 12, um);
                    ++result.chords;
                }

        // The song's key moves with a whole-song transpose.
        if (wholeSong)
            if (auto key = SongKey::get (edit); key.isSet())
            {
                edit.state.setProperty (SongKey::rootProperty, ((key.root + semitones) % 12 + 12) % 12, um);
            }
    }

    return result;
}

void showDialog (te::Edit& edit, te::TimeRange selection)
{
    const auto key = SongKey::get (edit);
    auto* w = new juce::AlertWindow ("Transpose Song",
                                     "Moves the song up or down (drum tracks stay as they are). Song key now: " + key.getName() + ".",
                                     juce::MessageBoxIconType::NoIcon);
    juce::StringArray amounts;

    for (int s = 12; s >= -12; --s)
        if (s != 0)
            amounts.add ((s > 0 ? "+" : "") + juce::String (s) + " semitone" + (std::abs (s) == 1 ? "" : "s")
                         + (key.isSet() ? "  (to " + juce::String (SongKey::rootName (key.root + s)) + ")" : juce::String()));

    w->addComboBox ("amount", amounts, "By");
    w->getComboBoxComponent ("amount")->setSelectedItemIndex (11);   // +1
    w->addComboBox ("what", { "MIDI and chords", "MIDI, chords and audio clips (pitch-shifted)", "Audio clips only" }, "What");
    w->getComboBoxComponent ("what")->setSelectedItemIndex (0);
    w->addComboBox ("range", { "The whole song", "Only clips that start in the time selection" }, "Where");
    w->getComboBoxComponent ("range")->setSelectedItemIndex (0);
    w->getComboBoxComponent ("range")->setItemEnabled (2, ! selection.isEmpty());
    w->addButton ("Transpose", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    auto* e = &edit;

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, e, selection] (int r)
    {
        if (r == 0)
            return;

        const int index = w->getComboBoxComponent ("amount")->getSelectedItemIndex();
        const int semitones = index < 12 ? 12 - index : 11 - index;
        const int what = w->getComboBoxComponent ("what")->getSelectedItemIndex();
        Options o;
        o.midi = what != 2;
        o.chords = what != 2;
        o.audio = what != 0;
        o.range = w->getComboBoxComponent ("range")->getSelectedItemIndex() == 1 ? selection : te::TimeRange();
        transpose (*e, semitones, o);
    }), true);
}
}
