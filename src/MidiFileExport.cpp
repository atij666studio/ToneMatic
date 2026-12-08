#include "MidiFileExport.h"

namespace MidiFileExport
{
namespace
{
    constexpr int ticksPerQuarter = 960;

    // Edit time <-> quarter notes, through the tempo map (whatever the time signature's denominator).
    struct Clock
    {
        explicit Clock (te::Edit& edit) : position (te::createPosition (edit.tempoSequence)) {}

        double quarters (te::TimePosition t)   { position.set (t); return position.getPPQTime(); }
        double quarters (te::BeatPosition b)   { position.set (b); return position.getPPQTime(); }
        double seconds (double quarterNotes)   { position.setPPQTime (quarterNotes); return position.getTime().inSeconds(); }

        te::tempo::Sequence::Position position;
    };

    // (MidiMessageSequence::addEvent adds its time to the message's own.)
    void add (juce::MidiMessageSequence& seq, juce::MidiMessage m, double quarters)
    {
        m.setTimeStamp (std::round (quarters * ticksPerQuarter));
        seq.addEvent (m);
    }

    bool hasMidi (te::AudioTrack& track)
    {
        for (auto* c : track.getClips())
            if (dynamic_cast<te::MidiClip*> (c) != nullptr && ! c->isMuted())
                return true;

        return false;
    }

    juce::Array<te::AudioTrack*> tracksToWrite (te::Edit& edit, const juce::Array<te::Track*>& only)
    {
        juce::Array<te::AudioTrack*> result;

        for (auto* t : te::getAudioTracks (edit))
            if ((only.isEmpty() || only.contains (t)) && hasMidi (*t))
                result.add (t);

        return result;
    }

    // Track 1 of the file: the tempo map, the time signatures and the markers.
    juce::MidiMessageSequence conductorTrack (te::Edit& edit, Clock& clock)
    {
        juce::MidiMessageSequence seq;
        add (seq, juce::MidiMessage::textMetaEvent (3, edit.getName()), 0.0);

        for (auto* sig : edit.tempoSequence.getTimeSigs())
        {
            add (seq, juce::MidiMessage::timeSignatureMetaEvent (sig->numerator.get(), sig->denominator.get()), clock.quarters (sig->getStartBeat()));
        }

        // The tempo every 16th note, written when it changes: steps exactly, ramps as fine steps.
        const double end = clock.quarters (te::TimePosition() + edit.getLength()) + 4.0;
        int lastMicros = -1;

        for (double q = 0.0; q <= end; q += 0.25)
        {
            const double secondsPerQuarter = (clock.seconds (q + 0.25) - clock.seconds (q)) / 0.25;
            const int micros = juce::roundToInt (secondsPerQuarter * 1.0e6);

            if (micros > 0 && micros != lastMicros)
            {
                add (seq, juce::MidiMessage::tempoMetaEvent (micros), q);
                lastMicros = micros;
            }
        }

        for (auto* marker : edit.getMarkerManager().getMarkers())
        {
            add (seq, juce::MidiMessage::textMetaEvent (6, marker->getName()), clock.quarters (marker->getPosition().getStart()));
        }

        seq.sort();
        return seq;
    }

    juce::MidiMessageSequence trackSequence (te::AudioTrack& track, Clock& clock)
    {
        juce::MidiMessageSequence seq;
        add (seq, juce::MidiMessage::textMetaEvent (3, track.getName()), 0.0);

        for (auto* c : track.getClips())
            if (auto* clip = dynamic_cast<te::MidiClip*> (c); clip != nullptr && ! clip->isMuted())
            {
                // As it plays (looped, quantized, grooved): beats from the clip's start.
                const auto clipStart = track.edit.tempoSequence.toBeats (clip->getPosition().getStart());

                for (auto* e : clip->getSequenceLooped().exportToPlaybackMidiSequence (*clip, te::MidiList::TimeBase::beats, false))
                    add (seq, e->message, clock.quarters (clipStart + te::BeatDuration::fromBeats (e->message.getTimeStamp())));
            }

        seq.sort();
        seq.updateMatchedPairs();
        return seq;
    }
}

juce::Result write (te::Edit& edit, const juce::File& file, const juce::Array<te::Track*>& only, int* tracksWritten)
{
    const auto tracks = tracksToWrite (edit, only);

    if (tracks.isEmpty())
        return juce::Result::fail ("There's no MIDI to export: no " + juce::String (only.isEmpty() ? "" : "selected ")
                                   + "track has a MIDI clip (that isn't muted).");

    Clock clock (edit);
    juce::MidiFile midiFile;
    midiFile.setTicksPerQuarterNote (ticksPerQuarter);
    midiFile.addTrack (conductorTrack (edit, clock));

    for (auto* t : tracks)
        midiFile.addTrack (trackSequence (*t, clock));

    file.deleteFile();
    juce::FileOutputStream out (file);

    if (! out.openedOk() || ! midiFile.writeTo (out, 1))
        return juce::Result::fail ("Couldn't write " + file.getFullPathName());

    if (tracksWritten != nullptr)
        *tracksWritten = tracks.size();

    return juce::Result::ok();
}

void showExportDialog (te::Edit& edit, const juce::Array<te::Track*>& selected)
{
    auto chooseFile = [&edit] (juce::Array<te::Track*> only)
    {
        auto chooser = std::make_shared<juce::FileChooser> ("Export MIDI File",
                                                            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                                .getChildFile (juce::File::createLegalFileName (edit.getName()) + ".mid"),
                                                            "*.mid");

        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [chooser, &edit, only] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult().withFileExtension (".mid");

            if (fc.getResult() == juce::File())
                return;

            int written = 0;

            if (auto result = write (edit, file, only, &written); result.failed())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export MIDI File", result.getErrorMessage());
            else
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Export MIDI File",
                                                        juce::String (written) + " MIDI track" + (written == 1 ? "" : "s")
                                                          + " (with the tempo map, time signatures and markers) written to " + file.getFullPathName() + ".");
        });
    };

    if (tracksToWrite (edit, {}).isEmpty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Export MIDI File",
                                                "There's no MIDI to export: no track has a MIDI clip (that isn't muted).");
        return;
    }

    const int selectedWithMidi = tracksToWrite (edit, selected).size();

    if (selectedWithMidi == 0 || selectedWithMidi == tracksToWrite (edit, {}).size())
    {
        chooseFile ({});
        return;
    }

    juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Export MIDI File",
                                           "Export the MIDI of every track, or only of the selected track"
                                             + juce::String (selected.size() == 1 ? "" : "s") + "?",
                                           "Every Track", "Selected Only", "Cancel", nullptr,
                                           juce::ModalCallbackFunction::create ([chooseFile, selected] (int result)
                                           {
                                               if (result == 1)       chooseFile ({});
                                               else if (result == 2)  chooseFile (selected);
                                           }));
}

juce::String runTest (te::Edit& edit, const juce::File& folder, bool& ok)
{
    juce::String report;
    ok = true;

    // 120 bpm, then 90 bpm from bar 3 (beat 8); a 3/4 bar from beat 16.
    auto& ts = edit.tempoSequence;

    while (ts.getNumTempos() > 1)
        ts.removeTempo (ts.getNumTempos() - 1, false);

    ts.getTempo (0)->setBpm (120.0);
    ts.getTempo (0)->setCurve (1.0f);   // (a step, not a ramp)
    ts.insertTempo (te::BeatPosition::fromBeats (8.0), 90.0, 1.0f);
    ts.insertTimeSig (te::BeatPosition::fromBeats (16.0))->setStringTimeSig ("3/4");
    edit.getMarkerManager().createMarker (-1, ts.toTime (te::BeatPosition::fromBeats (12.0)), {}, nullptr)->setName ("Chorus");

    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint::getEndOfTracks (edit), nullptr);
    track->setName ("MIDI Export Test");

    // Notes at beat 4 (in the 120 part) and beat 10 (in the 90 part), half a beat long.
    auto clip = track->insertMIDIClip ({ ts.toTime (te::BeatPosition::fromBeats (4.0)), ts.toTime (te::BeatPosition::fromBeats (12.0)) }, nullptr);
    clip->getSequence().addNote (60, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (0.5), 100, 0, nullptr);
    clip->getSequence().addNote (64, te::BeatPosition::fromBeats (6.0), te::BeatDuration::fromBeats (0.5), 90, 0, nullptr);

    const auto file = folder.getChildFile ("midi-export.mid");
    int written = 0;
    const auto result = write (edit, file, { track.get() }, &written);
    report << "written: " << (result.wasOk() ? "yes" : result.getErrorMessage()) << ", tracks " << written << "\n";
    ok = ok && result.wasOk() && written == 1;

    juce::MidiFile back;
    juce::FileInputStream in (file);
    const bool read = in.openedOk() && back.readFrom (in);
    report << "read back: " << (read ? "yes" : "NO") << ", " << back.getNumTracks() << " tracks, "
           << back.getTimeFormat() << " ticks a quarter\n";
    ok = ok && read && back.getNumTracks() == 2 && back.getTimeFormat() == ticksPerQuarter;

    if (read && back.getNumTracks() == 2)
    {
        juce::Array<int> tempos, sigs, notes, noteOffs;
        juce::StringArray texts;

        for (auto* e : *back.getTrack (0))
        {
            if (e->message.isTempoMetaEvent())
                tempos.add (juce::roundToInt (60.0 / e->message.getTempoSecondsPerQuarterNote())), tempos.add ((int) e->message.getTimeStamp());

            if (e->message.isTimeSignatureMetaEvent())
            {
                int num = 0, den = 0;
                e->message.getTimeSignatureInfo (num, den);
                sigs.add (num), sigs.add (den), sigs.add ((int) e->message.getTimeStamp());
            }

            if (e->message.isTextMetaEvent() && e->message.getMetaEventType() == 6)
                texts.add (e->message.getTextFromTextMetaEvent() + "@" + juce::String ((int) e->message.getTimeStamp()));
        }

        juce::String trackName;

        for (auto* e : *back.getTrack (1))
        {
            if (e->message.isTrackNameEvent())
                trackName = e->message.getTextFromTextMetaEvent();
            if (e->message.isNoteOn())
                notes.add (e->message.getNoteNumber()), notes.add ((int) e->message.getTimeStamp());
            if (e->message.isNoteOff())
                noteOffs.add ((int) e->message.getTimeStamp());
        }

        report << "tempo (bpm, tick): " << tempos.size() / 2 << " events, first " << tempos[0] << "@" << tempos[1]
               << ", then " << tempos[2] << "@" << tempos[3] << "\n";
        report << "time signatures (n/d@tick): ";

        for (int i = 0; i + 2 < sigs.size(); i += 3)
            report << sigs[i] << "/" << sigs[i + 1] << "@" << sigs[i + 2] << "  ";

        report << "\nmarkers: " << texts.joinIntoString (", ") << "\ntrack: \"" << trackName << "\", notes (number, tick): ";

        for (int i = 0; i + 1 < notes.size(); i += 2)
            report << notes[i] << "@" << notes[i + 1] << "  ";

        report << "\nnote-offs at: ";

        for (auto t : noteOffs)
            report << t << "  ";

        const bool tempoOk = tempos.size() >= 4 && tempos[0] == 120 && tempos[1] == 0 && tempos[2] == 90 && tempos[3] == 8 * ticksPerQuarter;
        bool sigOk = false;

        for (int i = 0; i + 2 < sigs.size(); i += 3)
            sigOk = sigOk || (sigs[i] == 3 && sigs[i + 1] == 4 && sigs[i + 2] == 16 * ticksPerQuarter);

        const bool notesOk = notes.size() == 4 && notes[0] == 60 && notes[1] == 4 * ticksPerQuarter && notes[2] == 64 && notes[3] == 10 * ticksPerQuarter
                             && noteOffs.size() == 2 && noteOffs[0] == 4 * ticksPerQuarter + ticksPerQuarter / 2;
        const bool namesOk = trackName == "MIDI Export Test" && texts.contains ("Chorus@" + juce::String (12 * ticksPerQuarter));

        report << "\ntempo map " << (tempoOk ? "ok" : "WRONG") << ", time signature " << (sigOk ? "ok" : "WRONG")
               << ", notes " << (notesOk ? "ok" : "WRONG") << ", names and marker " << (namesOk ? "ok" : "WRONG") << "\n";
        ok = ok && tempoOk && sigOk && notesOk && namesOk;
    }

    return report;
}
}
