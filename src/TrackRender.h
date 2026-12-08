#pragma once

#include <JuceHeader.h>
#include "RenderSafety.h"
#include "SessionFiles.h"

namespace te = tracktion;

// Logic's Bounce in Place / PT's Commit / Reaper's Render Track: a track's
// clips through its inserts (pre-fader: the fader, pan and master bus aren't
// in it) rendered to a new audio file, on a new track right under it; the
// original is muted and kept, so it can be gone back to. Covers the track's
// clips plus a tail for reverbs and delays. One undo step.
namespace TrackRender
{
    inline juce::String bounceInPlace (te::AudioTrack& track, double tailSeconds = 2.0)
    {
        auto& edit = track.edit;
        auto sessionFile = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();

        if (sessionFile == juce::File())
            return "Save the session first -- the bounced file goes in its Audio folder.";

        auto clips = track.getClips();

        if (clips.isEmpty())
            return "\"" + track.getName() + "\" has no clips to bounce.";

        auto start = clips.getFirst()->getPosition().getStart(), end = clips.getFirst()->getPosition().getEnd();

        for (auto* c : clips)
        {
            start = juce::jmin (start, c->getPosition().getStart());
            end = juce::jmax (end, c->getPosition().getEnd());
        }

        end = end + te::TimeDuration::fromSeconds (tailSeconds);

        auto folder = SessionFiles::getAudioFolder (sessionFile);
        folder.createDirectory();
        auto dest = folder.getNonexistentChildFile (juce::File::createLegalFileName (track.getName()) + "_bip", ".wav", false);

        // Pre-fader: the fader at 0 dB and the pan centred just for the render.
        auto* volume = track.getVolumePlugin();
        const float oldDb = volume != nullptr ? volume->getVolumeDb() : 0.0f;
        const float oldPan = volume != nullptr ? volume->getPan() : 0.0f;
        const bool wasMuted = track.isMuted (false);

        if (volume != nullptr)
        {
            volume->setVolumeDb (0.0f);
            volume->setPan (0.0f);
        }

        track.setMute (false);

        juce::BigInteger which;
        which.setBit (track.getIndexInEditTrackList());

        const te::Edit::ScopedRenderStatus renderStatus (edit, true);
        te::Renderer::Parameters p (edit);
        p.destFile = dest;
        p.audioFormat = edit.engine.getAudioFileFormatManager().getWavFormat();
        p.bitDepth = 24;
        RenderSafety::prepare (p, edit);
        p.time = { start, end };
        p.usePlugins = true;
        p.useMasterPlugins = false;
        p.tracksToDo = which;
        p.canRenderInMono = false;
        p.channelConfig = te::ChannelConfiguration::stereo();
        dest.deleteFile();
        const bool ok = te::Renderer::renderToFile ("Bounce in Place", p).existsAsFile();

        if (volume != nullptr)
        {
            volume->setVolumeDb (oldDb);
            volume->setPan (oldPan);
        }

        track.setMute (wasMuted);

        if (! ok)
            return "Nothing was rendered (is the track silent?).";

        // The new track, with the original's fader and pan, then the original muted.
        edit.getUndoManager().beginNewTransaction ("Bounce in Place");
        auto newTrack = edit.insertNewAudioTrack (te::TrackInsertPoint (track.getParentTrack(), &track), nullptr);

        if (newTrack == nullptr)
            return "Couldn't add a track for the bounce.";

        newTrack->setName (track.getName() + " (bounced)");

        if (auto* newVolume = newTrack->getVolumePlugin())
        {
            newVolume->setVolumeDb (oldDb);
            newVolume->setPan (oldPan);
        }

        newTrack->insertWaveClip (track.getName() + " (bounced)", dest, { { start, end }, te::TimeDuration() }, false);
        track.setMute (true);
        return {};
    }
}
