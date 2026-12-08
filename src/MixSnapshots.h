#pragma once

#include <JuceHeader.h>
#include "TrackStacks.h"

namespace te = tracktion;

// Mix snapshots (Reaper's SWS snapshots, Logic's and PT's mixer recall):
// five slots, A-E, each holding every track's fader, pan, mute and solo,
// which of its plugins are switched on, and the master fader. Kept in the
// session. Recalling one first keeps the mix as it was in a hidden slot, so
// "Back to Mix Before Recall" takes it back (fader moves aren't in the undo
// history). Tracks with automation follow it again as soon as playback reads it.
namespace MixSnapshots
{
    inline const juce::Identifier rootType { "TONEMATIC_MIX_SNAPSHOTS" }, snapshotType { "SNAPSHOT" },
                                  trackType { "TRACK" }, pluginType { "PLUGIN" };
    inline const char* const slotNames[] = { "A", "B", "C", "D", "E", "Before" };
    constexpr int numSlots = 5, beforeRecallSlot = 5;

    inline juce::ValueTree getRoot (te::Edit& edit, bool create)
    {
        auto root = edit.state.getChildWithName (rootType);

        if (! root.isValid() && create)
        {
            root = juce::ValueTree (rootType);
            edit.state.appendChild (root, nullptr);
        }

        return root;
    }

    inline juce::ValueTree find (te::Edit& edit, int slot)
    {
        return getRoot (edit, false).getChildWithProperty ("slot", slotNames[slot]);
    }

    inline bool has (te::Edit& edit, int slot)   { return find (edit, slot).isValid(); }

    inline void save (te::Edit& edit, int slot)
    {
        juce::ValueTree snap (snapshotType);
        snap.setProperty ("slot", slotNames[slot], nullptr);

        if (auto master = edit.getMasterVolumePlugin())
            snap.setProperty ("masterDb", master->getVolumeDb(), nullptr);

        for (auto* t : TrackStacks::getMixerTracks (edit))
        {
            juce::ValueTree tv (trackType);
            tv.setProperty ("id", t->itemID.toString(), nullptr);
            tv.setProperty ("mute", t->isMuted (false), nullptr);
            tv.setProperty ("solo", t->isSolo (false), nullptr);

            if (auto* vp = TrackStacks::getVolumePlugin (*t))
            {
                tv.setProperty ("db", vp->getVolumeDb(), nullptr);
                tv.setProperty ("pan", vp->getPan(), nullptr);
            }

            if (auto* vca = TrackStacks::getVcaPlugin (*t))
                tv.setProperty ("vcaDb", vca->getVolumeDb(), nullptr);

            for (auto* p : t->pluginList)
            {
                if (p == TrackStacks::getVolumePlugin (*t) || dynamic_cast<te::LevelMeterPlugin*> (p) != nullptr)
                    continue;

                juce::ValueTree pv (pluginType);
                pv.setProperty ("id", p->itemID.toString(), nullptr);
                pv.setProperty ("on", p->isEnabled(), nullptr);
                tv.appendChild (pv, nullptr);
            }

            snap.appendChild (tv, nullptr);
        }

        auto& um = edit.getUndoManager();
        um.beginNewTransaction ("Save Mix Snapshot " + juce::String (slotNames[slot]));
        auto root = getRoot (edit, true);

        if (auto old = find (edit, slot); old.isValid())
            root.removeChild (old, &um);

        root.appendChild (snap, &um);
    }

    // Returns how many tracks it set (tracks deleted since are skipped; ones
    // added since are left alone).
    inline int recall (te::Edit& edit, int slot)
    {
        auto snap = find (edit, slot);

        if (! snap.isValid())
            return 0;

        if (slot != beforeRecallSlot)
            save (edit, beforeRecallSlot);

        edit.getUndoManager().beginNewTransaction ("Recall Mix Snapshot " + juce::String (slotNames[slot]));

        if (auto master = edit.getMasterVolumePlugin(); master != nullptr && snap.hasProperty ("masterDb"))
            master->setVolumeDb ((float) snap["masterDb"]);

        int count = 0;

        for (auto tv : snap)
        {
            auto* t = te::findTrackForID (edit, te::EditItemID::fromVar (tv["id"]));

            if (t == nullptr)
                continue;

            ++count;
            t->setMute ((bool) tv["mute"]);
            t->setSolo ((bool) tv["solo"]);

            if (auto* vp = TrackStacks::getVolumePlugin (*t); vp != nullptr && tv.hasProperty ("db"))
            {
                vp->setVolumeDb ((float) tv["db"]);
                vp->setPan ((float) tv["pan"]);
            }

            if (auto* vca = TrackStacks::getVcaPlugin (*t); vca != nullptr && tv.hasProperty ("vcaDb"))
                vca->setVolumeDb ((float) tv["vcaDb"]);

            for (auto pv : tv)
                for (auto* p : t->pluginList)
                    if (p->itemID.toString() == pv["id"].toString())
                        p->setEnabled ((bool) pv["on"]);
        }

        return count;
    }

    inline void clear (te::Edit& edit, int slot)
    {
        if (auto snap = find (edit, slot); snap.isValid())
        {
            edit.getUndoManager().beginNewTransaction ("Clear Mix Snapshot " + juce::String (slotNames[slot]));
            getRoot (edit, false).removeChild (snap, &edit.getUndoManager());
        }
    }
}
