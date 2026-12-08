#pragma once

#include <JuceHeader.h>
#include "ClipTools.h"
#include "ClipTempo.h"

namespace te = tracktion;

// Logic's Smart Tempo (adapt the project tempo to a recording): for a clip
// played without a click, follows its beat -- the hits, starting from the
// first one -- and writes a tempo change at every bar so the session's bars
// and beats land where the playing does. The audio stays exactly where it
// is; the grid, MIDI, quantize, loops that follow the tempo and the click
// then follow the performance. One undo step.
namespace SmartTempo
{
    // Beat times (seconds from the first hit) through the onsets: from the
    // first, each beat is looked for about a period on; a hit near where it's
    // expected becomes the beat (and nudges the period), otherwise the beat
    // goes where it was expected.
    inline std::vector<double> trackBeats (const std::vector<double>& onsets, double period, double length)
    {
        std::vector<double> beats;

        if (onsets.empty() || period <= 0.0)
            return beats;

        double beat = onsets.front();
        beats.push_back (beat);

        while (beat + period * 0.5 < length)
        {
            const auto expected = beat + period;
            double best = -1.0, bestDistance = period * 0.22;

            for (auto t : onsets)
                if (std::abs (t - expected) < bestDistance)
                {
                    best = t;
                    bestDistance = std::abs (t - expected);
                }

            if (best > 0.0)
                period = period * 0.6 + (best - beat) * 0.4;

            beat = best > 0.0 ? best : expected;

            if (beat < length)
                beats.push_back (beat);
        }

        return beats;
    }

    // A starting beat length: the clip's detected tempo, else the commonest
    // gap between hits (folded into 60-180 BPM).
    inline double startingPeriod (te::WaveAudioClip& clip, const std::vector<double>& onsets)
    {
        auto bpm = ClipTempo::detectBpm (clip.edit.engine, clip.getAudioFile().getFile());

        if (bpm <= 0.0 && onsets.size() > 2)
        {
            std::vector<double> gaps;

            for (size_t i = 1; i < onsets.size(); ++i)
                gaps.push_back (onsets[i] - onsets[i - 1]);

            std::nth_element (gaps.begin(), gaps.begin() + (long) gaps.size() / 2, gaps.end());
            bpm = 60.0 / gaps[gaps.size() / 2];
        }

        while (bpm > 0.0 && bpm < 60.0)  bpm *= 2.0;
        while (bpm > 180.0)              bpm /= 2.0;
        return bpm > 0.0 ? 60.0 / bpm : 0.0;
    }

    // Returns a report, or an error starting with "!".
    inline juce::String apply (te::WaveAudioClip& clip)
    {
        auto& edit = clip.edit;
        auto& seq = edit.tempoSequence;
        const auto speed = clip.getSpeedRatio() > 0.0 ? clip.getSpeedRatio() : 1.0;
        const auto clipStart = clip.getPosition().getStart().inSeconds();
        const auto length = clip.getPosition().getLength().inSeconds();

        const auto env = ClipTools::getEnvelopeDb (clip);
        std::vector<double> onsets;

        for (auto t : ClipTools::findTransients (env))
            onsets.push_back ((t + env.window * 0.5) / speed);

        if (onsets.size() < 8)
            return "!Too few hits in \"" + clip.getName() + "\" to follow its tempo.";

        const auto period = startingPeriod (clip, onsets);
        const auto beats = trackBeats (onsets, period, length);
        const int perBar = juce::jmax (1, seq.getTimeSigAt (clip.getPosition().getStart()).numerator.get());

        if ((int) beats.size() < perBar * 2)
            return "!The clip is too short to follow its tempo (it needs two bars or more).";

        // The bar line nearest the first hit becomes that bar's downbeat: the
        // bar before it is stretched or squeezed so it ends right there.
        const auto firstHit = clipStart + beats.front();
        const auto firstBeatNow = seq.toBeats (te::TimePosition::fromSeconds (firstHit)).inBeats();
        const int bar = juce::jmax (1, juce::roundToInt (firstBeatNow / perBar));
        const auto barBeforeStart = seq.toTime (te::BeatPosition::fromBeats ((bar - 1) * perBar)).inSeconds();
        const auto leadIn = 60.0 * perBar / juce::jmax (0.001, firstHit - barBeforeStart);

        if (leadIn < 30.0 || leadIn > 300.0)
            return "!The first hit is too far from a bar line to start the tempo map there -- move the clip so it starts near a bar.";

        edit.getUndoManager().beginNewTransaction ("Smart Tempo");
        seq.removeTemposBetween ({ te::TimePosition::fromSeconds (barBeforeStart + 0.001), te::TimePosition() + edit.getLength() + te::TimeDuration::fromSeconds (3600.0) }, false);
        // A change at a beat (or the one already there, e.g. the song's first tempo).
        auto setAt = [&seq] (double beat, double bpm)
        {
            auto& existing = seq.getTempoAt (te::BeatPosition::fromBeats (beat));

            if (std::abs (existing.getStartBeat().inBeats() - beat) < 1.0e-6)
                existing.set (existing.getStartBeat(), bpm, 1.0f, true);
            else
                seq.insertTempo (te::BeatPosition::fromBeats (beat), bpm, 1.0f);
        };

        setAt ((bar - 1) * perBar, leadIn);

        juce::String report;
        int bars = 0;
        double lo = 1000.0, hi = 0.0;

        for (size_t k = 0; (k + 1) * (size_t) perBar < beats.size(); ++k)
        {
            const auto bpm = 60.0 * perBar / (beats[(k + 1) * (size_t) perBar] - beats[k * (size_t) perBar]);
            setAt ((bar + (int) k) * perBar, juce::jlimit (30.0, 300.0, bpm));
            lo = juce::jmin (lo, bpm);
            hi = juce::jmax (hi, bpm);
            ++bars;
        }

        report << bars << " bars from bar " << bar + 1 << ", " << juce::String (lo, 1) << " - " << juce::String (hi, 1) << " BPM";
        return report;
    }
}
