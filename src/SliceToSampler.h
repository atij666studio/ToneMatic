#pragma once

#include <JuceHeader.h>
#include "ClipTools.h"
#include "DrumKit.h"

namespace te = tracktion;

// Logic's "Convert to Sampler Track" (slice at transients) / Reaper's
// dynamic split to a sampler: the clip's audio cut at its transients, each
// slice a pad of ToneMatic's sampler (C1 up) on a new track under the clip's,
// with a MIDI clip playing the slices in their original rhythm -- so it
// sounds the same, and the slices can now be rearranged, re-pitched or
// played. The original clip is muted. One undo step.
namespace SliceToSampler
{
    constexpr int firstNote = 36, maxSlices = 64;

    inline te::AudioTrack* run (te::AudioClipBase& clip, juce::String& error)
    {
        auto& edit = clip.edit;
        auto* source = dynamic_cast<te::AudioTrack*> (clip.getTrack());
        const auto file = clip.getAudioFile().getFile();

        if (source == nullptr || ! file.existsAsFile())
        {
            error = "The clip's audio file can't be found.";
            return nullptr;
        }

        const auto pos = clip.getPosition();
        const auto speed = clip.getSpeedRatio() > 0.0 ? clip.getSpeedRatio() : 1.0;
        const auto length = pos.getLength().inSeconds() * speed;   // in the file
        auto cuts = ClipTools::findTransients (ClipTools::getEnvelopeDb (clip));

        if (cuts.empty() || cuts.front() > 0.01)
            cuts.insert (cuts.begin(), 0.0);

        if (cuts.size() > (size_t) maxSlices)
            cuts.resize ((size_t) maxSlices);

        if (cuts.size() < 2)
        {
            error = "No transients found in \"" + clip.getName() + "\" -- nothing to slice.";
            return nullptr;
        }

        edit.getUndoManager().beginNewTransaction ("Slice to Sampler Track");
        auto newTrack = edit.insertNewAudioTrack (te::TrackInsertPoint (source->getParentTrack(), source), nullptr);

        if (newTrack == nullptr)
        {
            error = "Couldn't add a track.";
            return nullptr;
        }

        newTrack->setName (clip.getName() + " Slices");
        auto plugin = edit.getPluginCache().createNewPlugin (DrumKit::Plugin::xmlTypeName, {});
        auto* sampler = dynamic_cast<te::SamplerPlugin*> (plugin.get());

        if (sampler == nullptr)
        {
            error = "Couldn't make a sampler.";
            return nullptr;
        }

        for (size_t i = 0; i < cuts.size(); ++i)
        {
            const auto from = pos.getOffset().inSeconds() + cuts[i];
            const auto to = pos.getOffset().inSeconds() + (i + 1 < cuts.size() ? cuts[i + 1] : length);

            if (sampler->addSound (file.getFullPathName(), clip.getName() + " " + juce::String ((int) i + 1),
                                   from, to - from, clip.getGainDB()).isNotEmpty())
                continue;

            const auto index = sampler->getNumSounds() - 1;
            const int note = firstNote + (int) i;
            sampler->setSoundParams (index, note, note, note);
            sampler->setSoundOpenEnded (index, true);   // each slice plays out in full
        }

        newTrack->pluginList.insertPlugin (plugin, newTrack->pluginList.indexOf (newTrack->getVolumePlugin()), nullptr);

        // The slices' rhythm as MIDI, where the clip was.
        auto midi = newTrack->insertMIDIClip (clip.getName() + " Slices", clip.getEditTimeRange(), nullptr);

        if (midi != nullptr)
        {
            for (size_t i = 0; i < cuts.size(); ++i)
            {
                const auto at = pos.getStart().inSeconds() + cuts[i] / speed;
                const auto end = pos.getStart().inSeconds() + (i + 1 < cuts.size() ? cuts[i + 1] : length) / speed;
                const auto b1 = midi->getContentBeatAtTime (te::TimePosition::fromSeconds (at));
                const auto b2 = midi->getContentBeatAtTime (te::TimePosition::fromSeconds (end));
                midi->getSequence().addNote (firstNote + (int) i, b1, juce::jmax (te::BeatDuration::fromBeats (1.0 / 64.0), b2 - b1),
                                             127, 0, &edit.getUndoManager());   // full velocity: the slices at their own level
            }
        }

        clip.setMuted (true);
        return newTrack.get();
    }

    //==============================================================================
    // Logic's Drum Replacement / PT's audio-to-MIDI trigger: each hit in a drum
    // clip as a MIDI note (velocity from how hard it hits, the loudest 127) on
    // a new track playing ToneMatic's Drum Kit -- to double or replace the
    // recorded drum. The note comes from the clip's name (kick 36, snare 38,
    // hat 42, tom 45, clap 39, rim 37, crash 49, ride 51; otherwise kick).
    // The original stays as it is. One undo step.
    inline int guessDrumNote (const juce::String& name)
    {
        const std::pair<const char*, int> hints[] = { { "kick", 36 }, { "kik", 36 }, { "bd", 36 }, { "snare", 38 }, { "snr", 38 }, { "sd", 38 },
                                                      { "hat", 42 }, { "hh", 42 }, { "tom", 45 }, { "clap", 39 }, { "rim", 37 },
                                                      { "crash", 49 }, { "ride", 51 }, { "cow", 56 } };

        for (auto& [word, note] : hints)
            if (name.containsIgnoreCase (word))
                return note;

        return 36;
    }

    inline te::AudioTrack* drumReplace (te::AudioClipBase& clip, juce::String& error)
    {
        auto& edit = clip.edit;
        auto* source = dynamic_cast<te::AudioTrack*> (clip.getTrack());
        auto env = ClipTools::getEnvelopeDb (clip);
        auto hits = ClipTools::findTransients (env);

        if (source == nullptr || hits.empty())
        {
            error = "No hits found in \"" + clip.getName() + "\".";
            return nullptr;
        }

        // Each hit's peak: the loudest window in the 30 ms after it.
        std::vector<float> peaks;
        float loudest = -150.0f;

        for (auto t : hits)
        {
            float peak = -150.0f;
            const auto first = (size_t) (t / env.window);

            for (size_t i = first; i < env.size() && i < first + (size_t) (0.03 / env.window) + 1; ++i)
                peak = juce::jmax (peak, env[i]);

            peaks.push_back (peak);
            loudest = juce::jmax (loudest, peak);
        }

        edit.getUndoManager().beginNewTransaction ("Drum Replacement");
        auto newTrack = edit.insertNewAudioTrack (te::TrackInsertPoint (source->getParentTrack(), source), nullptr);

        if (newTrack == nullptr)
        {
            error = "Couldn't add a track.";
            return nullptr;
        }

        const int note = guessDrumNote (clip.getName() + " " + source->getName());
        newTrack->setName (clip.getName() + " (MIDI)");

        if (auto kit = DrumKit::createSampler (edit))
            newTrack->pluginList.insertPlugin (kit, newTrack->pluginList.indexOf (newTrack->getVolumePlugin()), nullptr);

        auto midi = newTrack->insertMIDIClip (clip.getName() + " (MIDI)", clip.getEditTimeRange(), nullptr);

        if (midi == nullptr)
            return newTrack.get();

        const auto start = clip.getPosition().getStart().inSeconds();
        const auto speed = clip.getSpeedRatio() > 0.0 ? clip.getSpeedRatio() : 1.0;

        for (size_t i = 0; i < hits.size(); ++i)
        {
            // 0 dB below the loudest -> 127, 30 dB below -> 1.
            const int velocity = juce::jlimit (1, 127, juce::roundToInt (127.0f * (1.0f - (loudest - peaks[i]) / 30.0f)));
            const auto at = start + (hits[i] + env.window * 0.5) / speed;
            const auto b = midi->getContentBeatAtTime (te::TimePosition::fromSeconds (at));
            midi->getSequence().addNote (note, b, te::BeatDuration::fromBeats (0.25), velocity, 0, &edit.getUndoManager());
        }

        return newTrack.get();
    }
}
