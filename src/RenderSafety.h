#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// What every ToneMatic render (Bounce to Disk, export, Bounce in Place,
// the Mastering Assistant) sets on Tracktion's Renderer::Parameters so it
// can't hang:
//  - the audio device's rate and block size, or 48 kHz / 512 with no
//    device open (the interface unplugged);
//  - clips whose audio file is missing are left out (they render as
//    silence, as offline clips do in Pro Tools). Tracktion's offline render
//    waits for every clip's file reader to be ready -- for a missing file
//    that's forever, so a session with one moved file hung the app.
namespace RenderSafety
{
    inline bool isMissingAudio (te::Clip& clip)
    {
        if (auto* audio = dynamic_cast<te::AudioClipBase*> (&clip))
            return ! audio->getSourceFileReference().getFile().existsAsFile();

        return false;
    }

    inline void prepare (te::Renderer::Parameters& p, te::Edit& edit)
    {
        const auto rate = edit.engine.getDeviceManager().getSampleRate();
        const auto block = edit.engine.getDeviceManager().getBlockSize();
        p.sampleRateForAudio = rate >= 8000.0 ? rate : 48000.0;
        p.blockSizeForAudio = block >= 16 ? block : 512;

        juce::Array<te::Clip*> playable;
        bool anyMissing = false;

        for (auto* track : te::getClipTracks (edit))
            for (auto* clip : track->getClips())
            {
                if (isMissingAudio (*clip))
                    anyMissing = true;
                else
                    playable.add (clip);
            }

        // (An empty list means "every clip" to the Renderer, so only when needed.)
        if (anyMissing && p.allowedClips.isEmpty())
            p.allowedClips = playable;
    }
}
