#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Tempo and meter changes over the song (PT's Tempo/Meter rulers, Logic's
// tempo track). Every edit here keeps clips and automation on the same bar
// and beat they were on (Logic/Reaper's default "beats" timebase), using
// Tracktion's own remapper -- so speeding up the chorus moves the chorus
// clips with it instead of leaving them stranded at their old times.
namespace TempoMap
{
    struct KeepClipsOnBeats
    {
        explicit KeepClipsOnBeats (te::Edit& e) : edit (e)   { snapshot.savePreChangeState (edit); }
        ~KeepClipsOnBeats()                                  { snapshot.remapEdit (edit); }

        te::Edit& edit;
        te::EditTimecodeRemapperSnapshot snapshot;
    };

    constexpr double minBpm = 20.0, maxBpm = 400.0;

    inline juce::String formatBpm (double bpm)
    {
        auto s = juce::String (bpm, 2);
        return s.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
    }

    // "3/4" -> {3, 4}; {0, 0} if it isn't a time signature.
    inline std::pair<int, int> parseMeter (const juce::String& text)
    {
        auto parts = juce::StringArray::fromTokens (text, "/", {});
        auto num = parts[0].trim().getIntValue();
        auto den = parts[1].trim().getIntValue();

        if (parts.size() == 2 && num >= 1 && num <= 32 && (den == 2 || den == 4 || den == 8 || den == 16))
            return { num, den };

        return { 0, 0 };
    }

    inline void setBpm (te::TempoSetting& tempo, double bpm)
    {
        if (bpm >= minBpm && bpm <= maxBpm)
            tempo.set (tempo.getStartBeat(), bpm, tempo.getCurve(), true);
    }

    // A tempo change at the beat (an instant change, as in PT -- not a ramp).
    inline void addTempoChange (te::Edit& edit, te::BeatPosition beat, double bpm)
    {
        if (bpm < minBpm || bpm > maxBpm)
            return;

        auto& seq = edit.tempoSequence;
        beat = te::BeatPosition::fromBeats (std::round (beat.inBeats()));

        auto& existing = seq.getTempoAt (beat);

        if (std::abs (existing.getStartBeat().inBeats() - beat.inBeats()) < 1.0e-6)
        {
            setBpm (existing, bpm);
            return;
        }

        KeepClipsOnBeats keep (edit);
        seq.insertTempo (beat, bpm, 1.0f);
    }

    // Tempo ramps (Logic's tempo curves, PT's tempo operations): a change
    // can glide in a straight line to the next one instead of jumping.
    // Tracktion's curve: +-1 is a step, 0 a linear ramp.
    inline bool isRamp (const te::TempoSetting& tempo)   { return std::abs (tempo.getCurve()) < 0.999f; }

    inline void setRamp (te::Edit& edit, int index, bool ramp)
    {
        if (auto* tempo = edit.tempoSequence.getTempo (index))
            if (isRamp (*tempo) != ramp)
                tempo->set (tempo->getStartBeat(), tempo->getBpm(), ramp ? 0.0f : 1.0f, true);
    }

    inline void removeTempoChange (te::Edit& edit, int index)
    {
        if (index > 0) // the first tempo is the song's starting tempo
        {
            KeepClipsOnBeats keep (edit);
            edit.tempoSequence.removeTempo (index, false);
        }
    }

    inline void moveTempoChange (te::Edit& edit, int index, te::BeatPosition newBeat)
    {
        auto* tempo = edit.tempoSequence.getTempo (index);

        if (tempo == nullptr || index == 0)
            return;

        // Keep it strictly between its neighbours.
        auto lo = edit.tempoSequence.getTempo (index - 1)->getStartBeat().inBeats() + 1.0;
        auto hi = index + 1 < edit.tempoSequence.getNumTempos()
                    ? edit.tempoSequence.getTempo (index + 1)->getStartBeat().inBeats() - 1.0
                    : 1.0e9;

        auto beat = juce::jlimit (lo, juce::jmax (lo, hi), std::round (newBeat.inBeats()));

        if (std::abs (beat - tempo->getStartBeat().inBeats()) > 1.0e-6)
            tempo->set (te::BeatPosition::fromBeats (beat), tempo->getBpm(), tempo->getCurve(), true);
    }

    // A meter change at the start of a bar (zero-based bar index).
    inline void addMeterChange (te::Edit& edit, int barIndex, int numerator, int denominator)
    {
        auto& seq = edit.tempoSequence;
        auto time = seq.toTime (te::tempo::BarsAndBeats { juce::jmax (0, barIndex) });

        KeepClipsOnBeats keep (edit);

        if (auto sig = seq.insertTimeSig (time))
            sig->setStringTimeSig (juce::String (numerator) + "/" + juce::String (denominator));
    }

    inline void setMeter (te::Edit& edit, te::TimeSigSetting& sig, int numerator, int denominator)
    {
        KeepClipsOnBeats keep (edit);
        sig.setStringTimeSig (juce::String (numerator) + "/" + juce::String (denominator));
    }

    inline void removeMeterChange (te::Edit& edit, int index)
    {
        if (index > 0)
        {
            KeepClipsOnBeats keep (edit);
            edit.tempoSequence.removeTimeSig (index);
        }
    }
}
