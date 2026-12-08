#pragma once

#include <JuceHeader.h>
#include "TrackStacks.h"

namespace te = tracktion;

// PT's Options > Pre-Fader Metering: the track meters (Edit and Mix windows)
// show the level going into the fader instead of coming out of it, so a
// track pulled down still shows how hot it's recorded. It moves each track's
// meter plugin to just before its fader (after the inserts) or back after it.
// Kept in the session; MixPanel applies it to every track as it's built.
namespace PreFaderMetering
{
    inline const juce::Identifier property { "tonematicPreFaderMeters" };

    inline bool isOn (te::Edit& edit)   { return (bool) edit.state[property]; }

    inline void applyTo (te::Track& track, bool pre)
    {
        auto* meter = TrackStacks::getLevelMeterPlugin (track);
        auto* fader = TrackStacks::getVolumePlugin (track);

        if (meter == nullptr || fader == nullptr)
            return;

        auto& list = track.pluginList.state;
        const int m = list.indexOf (meter->state), f = list.indexOf (fader->state);

        if (m < 0 || f < 0)
            return;

        // Either way, moving the meter to the fader's index puts it on the
        // wanted side of it.
        if ((pre && m > f) || (! pre && m < f))
            list.moveChild (m, f, nullptr);
    }

    inline void apply (te::Edit& edit)
    {
        const bool pre = isOn (edit);

        for (auto* t : TrackStacks::getMixerTracks (edit))
            applyTo (*t, pre);
    }

    inline void set (te::Edit& edit, bool on)
    {
        edit.state.setProperty (property, on, nullptr);
        apply (edit);
    }
}
