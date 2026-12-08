#pragma once

#include <JuceHeader.h>
#include "ClipTools.h"

namespace te = tracktion;

// Groove templates from audio (Logic's "Make Groove Template", PT's Beat
// Detective groove): an audio clip's hits measured against the 1/16 grid --
// how early or late each of a bar's sixteen 16ths is played, on average --
// kept with the session; the MIDI editor's Quantize > To Groove then puts
// notes on the grid *plus* that feel, so a programmed part sits with a
// played one.
namespace Groove
{
    constexpr int slots = 16;   // 16ths in a 4/4 bar
    inline const juce::Identifier grooveProp { "tonematicGroove" };

    struct Template
    {
        juce::String name;
        std::array<double, slots> offsets {};   // beats, + = late
        std::array<int, slots> hits {};
    };

    inline std::optional<Template> get (te::Edit& edit)
    {
        auto text = edit.state[grooveProp].toString();

        if (text.isEmpty())
            return {};

        Template t;
        t.name = text.upToFirstOccurrenceOf ("|", false, false);
        auto values = juce::StringArray::fromTokens (text.fromFirstOccurrenceOf ("|", false, false), ",", {});

        for (int i = 0; i < slots && i < values.size(); ++i)
            t.offsets[(size_t) i] = values[i].getDoubleValue();

        return t;
    }

    // Measures the clip; returns the template (also kept in the session,
    // as one undo step), or nothing if it has too few hits.
    inline std::optional<Template> makeFromClip (te::AudioClipBase& clip)
    {
        auto& tempo = clip.edit.tempoSequence;
        const auto start = clip.getPosition().getStart().inSeconds();
        const auto speed = clip.getSpeedRatio() > 0.0 ? clip.getSpeedRatio() : 1.0;
        Template t;
        t.name = clip.getName();
        std::array<double, slots> sum {};
        int total = 0;

        const auto env = ClipTools::getEnvelopeDb (clip);

        for (auto hit : ClipTools::findTransients (env))
        {
            hit += env.window * 0.5;   // the detector gives its window's start; the attack is within it
            const auto beat = tempo.toBeats (te::TimePosition::fromSeconds (start + hit / speed)).inBeats();
            const auto sixteenth = std::round (beat * 4.0);
            const auto slot = (int) (((juce::int64) sixteenth % slots + slots) % slots);
            sum[(size_t) slot] += beat - sixteenth / 4.0;
            ++t.hits[(size_t) slot];
            ++total;
        }

        if (total < 4)
            return {};

        juce::StringArray values;

        for (int i = 0; i < slots; ++i)
        {
            t.offsets[(size_t) i] = t.hits[(size_t) i] > 0 ? sum[(size_t) i] / t.hits[(size_t) i] : 0.0;
            values.add (juce::String (t.offsets[(size_t) i], 5));
        }

        clip.edit.getUndoManager().beginNewTransaction ("Make Groove");
        clip.edit.state.setProperty (grooveProp, t.name + "|" + values.joinIntoString (","), &clip.edit.getUndoManager());
        return t;
    }

    // A session beat on the 1/16 grid plus the groove's feel for that 16th,
    // `strength` of the way.
    inline double apply (const Template& t, double sessionBeat, double strength = 1.0)
    {
        const auto sixteenth = std::round (sessionBeat * 4.0);
        const auto slot = (int) (((juce::int64) sixteenth % slots + slots) % slots);
        const auto target = sixteenth / 4.0 + t.offsets[(size_t) slot];
        return sessionBeat + (target - sessionBeat) * strength;
    }

    // "16ths 1-4: +3 ms -1 ms ..." -- what the template does, in ms at a tempo.
    inline juce::String describe (const Template& t, double bpm)
    {
        juce::String s;

        for (int i = 0; i < slots; ++i)
        {
            const auto ms = juce::roundToInt (t.offsets[(size_t) i] * 60000.0 / bpm);
            s << (ms >= 0 ? "+" : "") << ms << (i % 4 == 3 ? " | " : " ");
        }

        return s.trimEnd();
    }
}
