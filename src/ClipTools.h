#pragma once

#include <JuceHeader.h>
#include "EditState.h"

namespace te = tracktion;

// PT's audio-aware editing: Strip Silence, Tab to Transient and a light
// Beat Detective (split at transients, then quantize clip starts to the
// grid). All of it reads the clip's audio file directly -- what the clip
// plays: its stretch of the source, at the clip's gain -- in short windows.
namespace ClipTools
{
    constexpr double windowSeconds = 0.005; // 5 ms analysis windows

    // The clip's level, window by window, in dBFS (the loudest channel's
    // peak in each window), from its own start to its end, and the exact
    // window length (a whole number of samples, so not quite 5 ms -- times
    // must use this, or they drift late over a long clip). Empty if the
    // clip isn't audio or its file can't be read.
    struct Envelope
    {
        std::vector<float> db;
        double window = windowSeconds;

        size_t size() const                     { return db.size(); }
        float operator[] (size_t i) const       { return db[i]; }
        double timeOf (size_t i) const          { return (double) i * window; }
    };

    inline Envelope getEnvelopeDb (te::AudioClipBase& clip)
    {
        Envelope env;
        auto& fm = clip.edit.engine.getAudioFileFormatManager().readFormatManager;
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (clip.getAudioFile().getFile()));

        if (reader == nullptr)
            return env;

        const auto pos = clip.getPosition();
        const double sr = reader->sampleRate;
        const auto window = juce::jmax (1, (int) std::round (windowSeconds * sr));
        env.window = window / sr;
        const auto start = (juce::int64) std::llround (pos.getOffset().inSeconds() * sr);
        const auto total = (juce::int64) std::llround (pos.getLength().inSeconds() * sr);
        const float gain = clip.getGain();

        juce::AudioBuffer<float> buffer ((int) reader->numChannels, window);

        for (juce::int64 done = 0; done < total; done += window)
        {
            const auto n = (int) juce::jmin ((juce::int64) window, total - done);
            buffer.clear();
            reader->read (&buffer, 0, n, start + done, true, true);

            float peak = 0.0f;

            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                peak = juce::jmax (peak, buffer.getMagnitude (ch, 0, n));

            env.db.push_back (juce::Decibels::gainToDecibels (peak * gain, -150.0f));
        }

        return env;
    }

    struct StripSettings
    {
        float thresholdDb = -48.0f;     // quieter than this counts as silence
        double minSilenceSeconds = 0.1; // shorter gaps are kept
        double padBefore = 0.005;       // keep a little before each sound...
        double padAfter = 0.05;         // ...and after it (its decay)
    };

    // The parts of the clip (clip-relative seconds) that are sound.
    inline std::vector<juce::Range<double>> findSoundRegions (const Envelope& env, const StripSettings& s,
                                                              double clipLength)
    {
        std::vector<juce::Range<double>> regions;

        for (size_t i = 0; i < env.size();)
        {
            if (env[i] < s.thresholdDb) { ++i; continue; }

            auto first = i;

            while (i < env.size() && env[i] >= s.thresholdDb)
                ++i;

            regions.push_back ({ env.timeOf (first), juce::jmin (clipLength, env.timeOf (i)) });
        }

        // Pad, then merge whatever overlaps or is closer than the minimum gap.
        std::vector<juce::Range<double>> merged;

        for (auto r : regions)
        {
            r = { juce::jmax (0.0, r.getStart() - s.padBefore), juce::jmin (clipLength, r.getEnd() + s.padAfter) };

            if (! merged.empty() && r.getStart() - merged.back().getEnd() < s.minSilenceSeconds)
                merged.back() = merged.back().getUnionWith (r);
            else
                merged.push_back (r);
        }

        return merged;
    }

    // Onsets (clip-relative seconds): a window that jumps well above the
    // recent level (by `riseDb` over the previous ~20 ms) and is above
    // `floorDb`, at least `minGap` after the last one.
    inline std::vector<double> findTransients (const Envelope& env, float riseDb = 12.0f,
                                               float floorDb = -45.0f, double minGap = 0.05)
    {
        std::vector<double> times;
        const int history = 4; // 4 x 5 ms
        double last = -1.0e9;

        for (size_t i = 0; i < env.size(); ++i)
        {
            float before = -150.0f;

            for (int k = 1; k <= history; ++k)
                if (i >= (size_t) k)
                    before = juce::jmax (before, env[i - (size_t) k]);

            const double t = env.timeOf (i);

            if (env[i] >= floorDb && env[i] - before >= riseDb && t - last >= minGap)
            {
                times.push_back (t);
                last = t;
            }
        }

        return times;
    }

    //==============================================================================
    // Edit times of the transients in every audio clip on the track.
    inline std::vector<double> getTrackTransients (te::AudioTrack& track)
    {
        std::vector<double> times;

        for (auto* clip : track.getClips())
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip))
            {
                auto start = clip->getPosition().getStart().inSeconds();

                for (auto t : findTransients (getEnvelopeDb (*ac)))
                    times.push_back (start + t);
            }

        std::sort (times.begin(), times.end());
        return times;
    }

    // Splits the clip at each of `times` (clip-relative seconds); returns
    // the pieces, in time order.
    inline juce::Array<te::Clip*> splitAt (te::Clip& clip, std::vector<double> times)
    {
        juce::Array<te::Clip*> pieces;
        auto* track = clip.getClipTrack();
        const auto start = clip.getPosition().getStart().inSeconds();
        const auto length = clip.getPosition().getLength().inSeconds();

        if (track == nullptr)
            return pieces;

        std::sort (times.begin(), times.end());
        times.erase (std::remove_if (times.begin(), times.end(), [length] (double t) { return t <= 0.001 || t >= length - 0.001; }),
                     times.end());

        // Latest first: the original clip stays the leftmost piece.
        for (auto it = times.rbegin(); it != times.rend(); ++it)
            if (auto* right = track->splitClip (clip, te::TimePosition::fromSeconds (start + *it)))
                pieces.insert (0, right);

        pieces.insert (0, &clip);
        return pieces;
    }

    // PT's Strip Silence: removes the clip's silent stretches, leaving one
    // clip per stretch of sound. Returns how many clips are left.
    inline int stripSilence (te::AudioClipBase& clip, const StripSettings& s)
    {
        auto length = clip.getPosition().getLength().inSeconds();
        auto regions = findSoundRegions (getEnvelopeDb (clip), s, length);

        std::vector<double> cuts;

        for (auto& r : regions)
        {
            cuts.push_back (r.getStart());
            cuts.push_back (r.getEnd());
        }

        const auto start = clip.getPosition().getStart().inSeconds();
        int kept = 0;

        for (auto* piece : splitAt (clip, cuts))
        {
            auto mid = piece->getPosition().getStart().inSeconds() - start + piece->getPosition().getLength().inSeconds() / 2;
            bool isSound = false;

            for (auto& r : regions)
                isSound = isSound || r.contains (mid);

            if (isSound) ++kept;
            else         piece->removeFromParent();
        }

        return kept;
    }

    // Logic's "split at transients" / Beat Detective's separation step.
    inline int splitAtTransients (te::AudioClipBase& clip)
    {
        return splitAt (clip, findTransients (getEnvelopeDb (clip))).size();
    }

    // Beat Detective-lite's conform step: every clip on the track that
    // starts inside the range moves to the nearest grid line.
    inline int quantizeClipStarts (te::ClipTrack& track, te::TimeRange range, const AtijEdit::State& state)
    {
        int moved = 0;

        for (auto* clip : juce::Array<te::Clip*> (track.getClips()))
        {
            auto start = clip->getPosition().getStart();

            if (! range.isEmpty() && ! range.containsInclusive (start))
                continue;

            auto snapped = state.snap (track.edit, start.inSeconds());

            if (std::abs (snapped - start.inSeconds()) > 1.0e-6)
            {
                clip->setStart (te::TimePosition::fromSeconds (juce::jmax (0.0, snapped)), false, true);
                ++moved;
            }
        }

        return moved;
    }

    //==============================================================================
    // PT's Strip Silence window, cut down to a dialog: threshold, minimum
    // gap, and how much to keep before/after each sound. Remembers the last
    // settings. One undo step.
    inline void showStripSilenceDialog (te::AudioClipBase& clip)
    {
        static StripSettings last;

        auto* w = new juce::AlertWindow ("Strip Silence", "Removes the quiet parts of \"" + clip.getName()
                                           + "\", leaving a clip for each stretch of sound.", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("threshold", juce::String (last.thresholdDb, 1), "Threshold (dB):");
        w->addTextEditor ("gap", juce::String (juce::roundToInt (last.minSilenceSeconds * 1000)), "Shortest gap to remove (ms):");
        w->addTextEditor ("before", juce::String (juce::roundToInt (last.padBefore * 1000)), "Keep before each sound (ms):");
        w->addTextEditor ("after", juce::String (juce::roundToInt (last.padAfter * 1000)), "Keep after each sound (ms):");
        w->addButton ("Strip", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

        te::Clip::Ptr clipPtr (&clip);

        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, clipPtr] (int r)
        {
            auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get());

            if (r != 1 || ac == nullptr || ac->getClipTrack() == nullptr)
                return;

            last.thresholdDb = juce::jlimit (-120.0f, 0.0f, w->getTextEditorContents ("threshold").getFloatValue());
            last.minSilenceSeconds = juce::jmax (0.0, w->getTextEditorContents ("gap").getDoubleValue() / 1000.0);
            last.padBefore = juce::jmax (0.0, w->getTextEditorContents ("before").getDoubleValue() / 1000.0);
            last.padAfter = juce::jmax (0.0, w->getTextEditorContents ("after").getDoubleValue() / 1000.0);

            ac->edit.getUndoManager().beginNewTransaction ("Strip Silence");
            stripSilence (*ac, last);
        }), true);
    }
}
