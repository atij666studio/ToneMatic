#pragma once

#include <JuceHeader.h>
#include <optional>

namespace te = tracktion;

// Logic's Varispeed: the whole session plays slower or faster (50-150%) --
// for learning a part, practising along, or checking a mix at another pace.
// "Speed only" keeps the pitch: every audio clip plays through the
// time-stretcher (Signalsmith) while it's on; "speed and pitch" is tape-style
// (the clips are resampled). MIDI and the click follow either way. Playback
// only -- bouncing and exporting stay at the real speed. Saved with the
// session; nothing to undo (it doesn't change the music).
namespace Varispeed
{
    inline const juce::Identifier percentProp { "tonematicVarispeed" }, keepPitchProp { "tonematicVarispeedKeepPitch" };

    // What a clip was before Varispeed changed it (put back when it's off).
    inline const juce::Identifier savedProxyProp { "tonematicVsProxy" }, savedModeProp { "tonematicVsMode" };

    inline const double presets[] = { 50, 60, 70, 75, 80, 85, 90, 95, 100, 105, 110, 120, 125, 150 };

    inline double getPercent (te::Edit& e)   { return juce::jlimit (50.0, 150.0, (double) e.state.getProperty (percentProp, 100.0)); }
    inline bool keepsPitch (te::Edit& e)     { return (bool) e.state.getProperty (keepPitchProp, true); }
    inline bool isActive (te::Edit& e)       { return std::abs (getPercent (e) - 100.0) > 0.01; }

    inline juce::String describe (te::Edit& e)
    {
        return isActive (e) ? juce::String (juce::roundToInt (getPercent (e))) + "%" : juce::String ("100%");
    }

    // Audio clips through the time-stretcher (no pre-rendered proxy, a stretch
    // mode set) -- or back as they were.
    inline void prepareClips (te::Edit& edit, bool stretch)
    {
        for (auto* track : te::getAudioTracks (edit))
            for (auto* c : track->getClips())
                if (auto* clip = dynamic_cast<te::WaveAudioClip*> (c))
                {
                    auto& s = clip->state;

                    if (stretch && ! s.hasProperty (savedProxyProp))
                    {
                        s.setProperty (savedProxyProp, s.getProperty (te::IDs::proxyAllowed, true), nullptr);
                        s.setProperty (savedModeProp, s.getProperty (te::IDs::elastiqueMode, 0), nullptr);
                        s.setProperty (te::IDs::proxyAllowed, false, nullptr);

                        if ((int) s.getProperty (te::IDs::elastiqueMode, 0) == (int) te::TimeStretcher::disabled)
                            s.setProperty (te::IDs::elastiqueMode, (int) te::TimeStretcher::defaultMode, nullptr);
                    }
                    else if (! stretch && s.hasProperty (savedProxyProp))
                    {
                        s.setProperty (te::IDs::proxyAllowed, s.getProperty (savedProxyProp), nullptr);
                        s.setProperty (te::IDs::elastiqueMode, s.getProperty (savedModeProp), nullptr);
                        s.removeProperty (savedProxyProp, nullptr);
                        s.removeProperty (savedModeProp, nullptr);
                    }
                }
    }

    // Makes playback match the session's setting. Cheap when nothing changed;
    // call it often (new clips get prepared, a new playback context gets the speed).
    inline void apply (te::Edit& edit)
    {
        const bool active = isActive (edit);
        prepareClips (edit, active && keepsPitch (edit));

        if (auto* context = edit.getCurrentPlaybackContext())
            context->setTempoAdjustment (active ? getPercent (edit) / 100.0 - 1.0 : 0.0);
    }

    inline void set (te::Edit& edit, double percent, bool keepPitch)
    {
        edit.state.setProperty (percentProp, juce::jlimit (50.0, 150.0, percent), nullptr);
        edit.state.setProperty (keepPitchProp, keepPitch, nullptr);
        apply (edit);
    }

    // The next preset up or down (Slower / Faster commands).
    inline void step (te::Edit& edit, int direction)
    {
        const double now = getPercent (edit);
        double next = now;

        if (direction > 0)
        {
            for (auto p : presets) if (p > now + 0.01) { next = p; break; }
        }
        else
        {
            for (int i = (int) std::size (presets); --i >= 0;) if (presets[i] < now - 0.01) { next = presets[i]; break; }
        }

        set (edit, next, keepsPitch (edit));
    }

    // The menu behind the transport's Speed button.
    inline void addToMenu (juce::PopupMenu& menu, te::Edit& edit, std::function<void()> changed)
    {
        const double now = getPercent (edit);
        const bool keep = keepsPitch (edit);
        te::Edit::WeakRef ref (&edit);

        menu.addSectionHeader ("Varispeed (playback speed)");

        // The session may be closed before an item is picked.
        auto choose = [ref, changed] (std::optional<double> percent, std::optional<bool> keep)
        {
            if (auto* e = dynamic_cast<te::Edit*> (ref.get()))
            {
                set (*e, percent.value_or (getPercent (*e)), keep.value_or (keepsPitch (*e)));
                if (changed) changed();
            }
        };

        for (auto p : presets)
            menu.addItem (juce::String (juce::roundToInt (p)) + "%" + (p == 100 ? "  (normal)" : ""), true, std::abs (p - now) < 0.01,
                          [choose, p] { choose (p, {}); });

        menu.addSeparator();
        menu.addItem ("Keep pitch (speed only) -- for learning and practice", true, keep, [choose] { choose ({}, true); });
        menu.addItem ("Speed and pitch (like tape)", true, ! keep, [choose] { choose ({}, false); });
    }
}
