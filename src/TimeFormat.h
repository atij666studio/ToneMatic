#pragma once

#include <JuceHeader.h>
#include "Timecode.h"

namespace te = tracktion;

// Positions and lengths as text, in the main counter's format (TransportBar's
// CounterFormat: bars|beats|ticks, min:sec, samples, timecode) -- and back,
// for fields you type into (the Inspector's Start / End / Length).
namespace TimeFormat
{
    enum Format { barsBeats = 0, minSecs, samples, timecode };

    constexpr double ticksPerBeat = 960.0;

    inline double sampleRate (const te::Edit& edit)
    {
        auto sr = edit.engine.getDeviceManager().getSampleRate();
        return sr > 0.0 ? sr : 44100.0;
    }

    inline juce::String minSecsText (double seconds)
    {
        const bool negative = seconds < 0.0;
        seconds = std::abs (seconds);
        auto mins = (int) (seconds / 60.0);
        return (negative ? "-" : "") + juce::String (mins) + ":" + juce::String (seconds - mins * 60.0, 3).paddedLeft ('0', 6);
    }

    // "1|1|000" is the session's start (1-based, as on the counter).
    inline juce::String position (const te::Edit& edit, double seconds, int format)
    {
        const auto pos = te::TimePosition::fromSeconds (juce::jmax (0.0, seconds));

        switch (format)
        {
            case minSecs:  return minSecsText (seconds);
            case samples:  return juce::String ((juce::int64) std::llround (seconds * sampleRate (edit)));
            case timecode: return Timecode::format (edit, pos);
            default:
            {
                auto bb = edit.tempoSequence.toBarsAndBeats (pos);
                auto ticks = juce::roundToInt (bb.getFractionalBeats().inBeats() * ticksPerBeat);
                int beat = bb.getWholeBeats(), bar = bb.bars;

                // A hair before a beat (or bar) rounds up to it: 9|1|000, not 8|4|960.
                if (ticks >= (int) ticksPerBeat)
                {
                    ticks = 0;

                    if (++beat >= juce::jmax (1, edit.tempoSequence.getTimeSigAt (pos).numerator.get()))
                    {
                        beat = 0;
                        ++bar;
                    }
                }

                return juce::String (bar + 1) + "|" + juce::String (beat + 1) + "|" + juce::String (ticks).paddedLeft ('0', 3);
            }
        }
    }

    // A length starting at `fromSeconds`: bars|beats|ticks counted from 0 there
    // ("0|2|000" is two beats), or plain time.
    inline juce::String length (const te::Edit& edit, double fromSeconds, double lengthSeconds, int format)
    {
        switch (format)
        {
            case minSecs:  return minSecsText (lengthSeconds);
            case samples:  return juce::String ((juce::int64) std::llround (lengthSeconds * sampleRate (edit)));
            case timecode:
            {
                // hh:mm:ss:ff of the length itself (no session start offset).
                const auto& rate = Timecode::getRate (edit);
                auto frames = (juce::int64) std::floor (std::abs (lengthSeconds) * rate.fps + 1.0e-6);
                const int nominal = juce::roundToInt (rate.fps);
                auto two = [] (juce::int64 v) { return juce::String (v).paddedLeft ('0', 2); };
                const auto secs = frames / nominal;
                return two (secs / 3600) + ":" + two ((secs / 60) % 60) + ":" + two (secs % 60) + ":" + two (frames % nominal);
            }
            default:
            {
                auto& ts = edit.tempoSequence;
                const auto start = te::TimePosition::fromSeconds (juce::jmax (0.0, fromSeconds));
                const auto beats = ts.toBeats (start + te::TimeDuration::fromSeconds (juce::jmax (0.0, lengthSeconds))).inBeats()
                                   - ts.toBeats (start).inBeats();
                const int perBar = juce::jmax (1, ts.getTimeSigAt (start).numerator.get());
                auto totalTicks = (juce::int64) std::llround (beats * ticksPerBeat);
                const auto ticksPerBar = (juce::int64) perBar * (juce::int64) ticksPerBeat;
                const auto bars = totalTicks / ticksPerBar;
                totalTicks -= bars * ticksPerBar;
                return juce::String (bars) + "|" + juce::String (totalTicks / (juce::int64) ticksPerBeat) + "|"
                       + juce::String (totalTicks % (juce::int64) ticksPerBeat).paddedLeft ('0', 3);
            }
        }
    }

    // Splits "1|2|480", "1.2.480", "1 2" or "1:23.5" into numbers.
    inline juce::Array<double> fields (const juce::String& text, const char* separators)
    {
        juce::StringArray parts;
        parts.addTokens (text.trim(), separators, {});
        parts.removeEmptyStrings();
        juce::Array<double> values;

        for (auto& p : parts)
        {
            if (! p.containsOnly ("-0123456789."))
                return {};

            values.add (p.getDoubleValue());
        }

        return values;
    }

    inline bool parseMinSecs (const juce::String& text, double& seconds)
    {
        auto v = fields (text, ":");

        if (v.isEmpty() || v.size() > 3)
            return false;

        seconds = 0.0;

        for (auto x : v)
            seconds = seconds * 60.0 + x;

        return true;
    }

    inline bool parsePosition (const te::Edit& edit, const juce::String& text, int format, double& seconds)
    {
        switch (format)
        {
            case minSecs:  return parseMinSecs (text, seconds);
            case samples:
                if (! text.trim().containsOnly ("0123456789") || text.trim().isEmpty()) return false;
                seconds = text.trim().getLargeIntValue() / sampleRate (edit);
                return true;
            case timecode:
            {
                double tc = 0.0;

                if (! Timecode::parse (text, Timecode::getRate (edit), tc))
                    return false;

                seconds = juce::jmax (0.0, tc - Timecode::getStartSeconds (edit));
                return true;
            }
            default:
            {
                auto v = fields (text, "|.: ");

                if (v.isEmpty() || v.size() > 3 || v[0] < 1.0)
                    return false;

                te::tempo::BarsAndBeats bb;
                bb.bars = (int) v[0] - 1;
                bb.beats = te::BeatDuration::fromBeats (juce::jmax (0.0, (v.size() > 1 ? v[1] : 1.0) - 1.0)
                                                        + (v.size() > 2 ? v[2] / ticksPerBeat : 0.0));
                seconds = edit.tempoSequence.toTime (bb).inSeconds();
                return true;
            }
        }
    }

    inline bool parseLength (const te::Edit& edit, double fromSeconds, const juce::String& text, int format, double& lengthSeconds)
    {
        switch (format)
        {
            case minSecs:  return parseMinSecs (text, lengthSeconds);
            case samples:
                if (! text.trim().containsOnly ("0123456789") || text.trim().isEmpty()) return false;
                lengthSeconds = text.trim().getLargeIntValue() / sampleRate (edit);
                return true;
            case timecode:
            {
                auto v = fields (text, ":;. ");

                if (v.isEmpty() || v.size() > 4)
                    return false;

                while (v.size() < 4)
                    v.insert (0, 0.0);

                lengthSeconds = v[0] * 3600.0 + v[1] * 60.0 + v[2] + v[3] / Timecode::getRate (edit).fps;
                return true;
            }
            default:
            {
                auto v = fields (text, "|.: ");

                if (v.isEmpty() || v.size() > 3)
                    return false;

                auto& ts = edit.tempoSequence;
                const auto start = te::TimePosition::fromSeconds (juce::jmax (0.0, fromSeconds));
                const int perBar = juce::jmax (1, ts.getTimeSigAt (start).numerator.get());
                const double beats = v[0] * perBar + (v.size() > 1 ? v[1] : 0.0) + (v.size() > 2 ? v[2] / ticksPerBeat : 0.0);
                const auto startBeat = ts.toBeats (start).inBeats();
                lengthSeconds = ts.toTime (te::BeatPosition::fromBeats (startBeat + beats)).inSeconds() - start.inSeconds();
                return true;
            }
        }
    }
}
