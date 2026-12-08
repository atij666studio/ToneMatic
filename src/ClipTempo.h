#pragma once

#include <JuceHeader.h>
// Tracktion builds its tempo detector (SoundTouch's BPMDetect) but doesn't export the header.
#include "../third_party/tracktion_engine/modules/tracktion_engine/timestretch/tracktion_TempoDetect.h"

namespace te = tracktion;

// Audio clips and tempo (Logic's Flex Time / Smart Tempo, PT's Elastic Audio
// and TCE trim, Reaper's item stretch), all through the Signalsmith stretcher
// so the pitch stays put:
//   - Follow Session Tempo: a loop or recording plays at the session's tempo
//     (its own tempo found by detection, or typed in);
//   - Set Session Tempo from Clip: the session takes the clip's tempo;
//   - Stretch to Time Selection: the clip squeezed or stretched to fill it.
namespace ClipTempo
{
    // The clip's file's tempo, or 0 when no steady beat is found.
    inline double detectBpm (te::Engine& engine, const juce::File& file)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (engine.getAudioFileFormatManager().readFormatManager.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples < (juce::int64) (reader->sampleRate * 2.0))
            return 0.0;

        te::TempoDetect detect ((int) reader->numChannels, reader->sampleRate);
        const float bpm = detect.processReader (*reader);
        return detect.isBpmSensible() ? (double) bpm : 0.0;
    }

    inline double getBpm (te::WaveAudioClip& clip)   { return clip.getLoopInfo().getBpm (clip.getAudioFile().getInfo()); }

    inline void setBpm (te::WaveAudioClip& clip, double bpm)
    {
        clip.getLoopInfo().setBpm (bpm, clip.getAudioFile().getInfo());
    }

    // Stretch mode on when it's off (it's what keeps the pitch), stretched live
    // rather than from a pre-rendered proxy file: the proxy is made by a
    // background job that Tracktion starts from the message thread, so a bounce
    // (which runs on the message thread) would wait for it forever.
    inline void ensureStretcher (te::WaveAudioClip& clip)
    {
        if (clip.getTimeStretchMode() == te::TimeStretcher::disabled)
            clip.setTimeStretchMode (te::TimeStretcher::defaultMode);

        clip.setUsesProxy (false);
    }

    // Returns an error, or {}. Detects the clip's tempo first if it has none.
    inline juce::String setFollowsTempo (te::WaveAudioClip& clip, bool follow)
    {
        if (! follow)
        {
            clip.setAutoTempo (false);
            return {};
        }

        // No tempo yet, or one that can't be right (stale loop info): find it.
        if (const auto known = getBpm (clip); known < 40.0 || known > 300.0)
        {
            const auto bpm = detectBpm (clip.edit.engine, clip.getAudioFile().getFile());

            if (bpm <= 0.0)
                return "No steady tempo found in \"" + clip.getName() + "\" -- set its tempo by hand (Clip Tempo...), then try again.";

            setBpm (clip, bpm);
        }

        ensureStretcher (clip);
        clip.setAutoTempo (true);
        return {};
    }

    // The session's first tempo becomes the clip's. Returns an error, or {}.
    inline juce::String setSessionTempoFromClip (te::WaveAudioClip& clip)
    {
        auto bpm = getBpm (clip);

        if (bpm <= 0.0)
            bpm = detectBpm (clip.edit.engine, clip.getAudioFile().getFile());

        if (bpm <= 0.0)
            return "No steady tempo found in \"" + clip.getName() + "\".";

        if (auto* tempo = clip.edit.tempoSequence.getTempo (0))
            tempo->setBpm (bpm);

        return {};
    }

    // PT's TCE trim: the clip's audio fills `range`, pitch unchanged.
    inline juce::String stretchTo (te::WaveAudioClip& clip, te::TimeRange range)
    {
        if (range.getLength().inSeconds() < 0.01)
            return "Make a time selection to stretch the clip into.";

        clip.setAutoTempo (false);
        ensureStretcher (clip);

        const auto pos = clip.getPosition();
        const double factor = pos.getLength().inSeconds() / range.getLength().inSeconds();   // > 1 = faster
        const double speed = clip.getSpeedRatio() * factor;

        if (speed < 0.25 || speed > 4.0)
            return "That's more than 4x -- the stretcher would make a mess of it.";

        // The offset is in timeline time, so it scales with the stretch too.
        const auto offset = te::TimeDuration::fromSeconds (pos.getOffset().inSeconds() / factor);
        clip.setSpeedRatio (speed);
        clip.setPosition ({ range, offset });
        return {};
    }
}
