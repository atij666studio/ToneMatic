#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// PT's Create Fades (Ctrl+F): fades from the time selection, on a track.
//  - Across the join of two clips: both clips are stretched into the
//    selection (as far as their audio files allow) and crossfaded over it,
//    equal-power, so a cut between takes is smoothed without a dip.
//  - Over a clip's start: a fade-in to the selection's end.
//  - Over a clip's end: a fade-out from the selection's start.
namespace Fades
{
    // How much earlier the clip could start / later it could end, given
    // its audio file (the clip plays its file at normal speed).
    inline double roomBefore (te::AudioClipBase& c)   { return c.getPosition().getOffset().inSeconds(); }

    inline double roomAfter (te::AudioClipBase& c)
    {
        auto pos = c.getPosition();
        return c.getSourceLength().inSeconds() - pos.getOffset().inSeconds() - pos.getLength().inSeconds();
    }

    // Returns how many fades were made.
    inline int createFades (te::ClipTrack& track, te::TimeRange selection)
    {
        if (selection.isEmpty())
            return 0;

        const auto from = selection.getStart().inSeconds(), to = selection.getEnd().inSeconds();
        const double eps = 1.0e-4;
        int made = 0;

        juce::Array<te::AudioClipBase*> clips;

        for (auto* c : track.getClips())
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (c))
                clips.add (ac);

        std::sort (clips.begin(), clips.end(), [] (auto* a, auto* b)
                   { return a->getPosition().getStart() < b->getPosition().getStart(); });

        juce::Array<te::AudioClipBase*> crossfaded;

        // Joins: a clip ending inside the selection and the next one
        // starting inside it (butted, or already overlapping).
        for (int i = 0; i + 1 < clips.size(); ++i)
        {
            auto* left = clips[i];
            auto* right = clips[i + 1];
            auto leftEnd = left->getPosition().getEnd().inSeconds();
            auto rightStart = right->getPosition().getStart().inSeconds();

            if (leftEnd < from - eps || leftEnd > to + eps || rightStart < from - eps || rightStart > to + eps)
                continue;

            auto newLeftEnd = juce::jmin (to, leftEnd + roomAfter (*left));
            auto newRightStart = juce::jmax (from, rightStart - roomBefore (*right));

            if (newLeftEnd - newRightStart < 0.001)
                continue; // no audio to overlap with

            left->setEnd (te::TimePosition::fromSeconds (newLeftEnd), true);
            right->setStart (te::TimePosition::fromSeconds (newRightStart), true, false);

            // Equal power suits different material (two takes). But a cut
            // inside one continuous recording -- same file, still lined up
            // -- would bump up 3 dB in the middle; equal gain keeps that flat
            // (PT's Equal Gain / Equal Power choice, made for you).
            auto sourceStart = [] (te::AudioClipBase& c)
            {
                return c.getPosition().getStart().inSeconds() - c.getPosition().getOffset().inSeconds();
            };

            const bool sameTake = left->getAudioFile().getFile() == right->getAudioFile().getFile()
                                   && std::abs (sourceStart (*left) - sourceStart (*right)) < 0.0005;
            const auto curve = sameTake ? te::AudioFadeCurve::linear : te::AudioFadeCurve::convex;

            auto length = te::TimeDuration::fromSeconds (newLeftEnd - newRightStart);
            left->setFadeOutType (curve);
            right->setFadeInType (curve);
            left->setFadeOut (length);
            right->setFadeIn (length);

            crossfaded.add (left);
            crossfaded.add (right);
            ++made;
        }

        // Plain fade-ins and fade-outs on clips the selection only partly covers.
        for (auto* c : clips)
        {
            auto pos = c->getPosition();
            auto start = pos.getStart().inSeconds(), end = pos.getEnd().inSeconds();
            const bool alreadyIn = crossfaded.contains (c) && c->getFadeIn() > te::TimeDuration();
            const bool alreadyOut = crossfaded.contains (c) && c->getFadeOut() > te::TimeDuration();

            if (! alreadyIn && start >= from - eps && start < to && to < end)
            {
                c->setFadeIn (te::TimeDuration::fromSeconds (to - start));
                ++made;
            }

            if (! alreadyOut && end <= to + eps && end > from && from > start)
            {
                c->setFadeOut (te::TimeDuration::fromSeconds (end - from));
                ++made;
            }
        }

        return made;
    }
}
