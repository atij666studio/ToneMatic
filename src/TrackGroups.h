#pragma once

#include <JuceHeader.h>
#include "TrackStacks.h"

namespace te = tracktion;

// PT's Mix/Edit groups (Logic's track groups): named sets of tracks whose
// faders move together (relatively -- each keeps its offset), and whose
// mutes and solos follow each other, and (an edit group) whose clips are
// edited together: delete, cut, separate, nudge, duplicate, fades and
// dragging/trimming a clip do the same to the matching clips -- the ones
// within its time range -- on the group's other tracks, the way a
// multitrack drum recording stays in phase in PT. Each group can link any
// of volume, mute, solo and edit, and can be switched off without being
// deleted (PT's
// groups list). A track can be in several groups. Groups are lettered a,
// b, c... in the order they were made, the way PT shows them on tracks.
//
// Stored in the session:
//   <TONEMATIC_GROUPS>
//     <GROUP id name active volume mute solo edit>   (edit defaults on)
//       <MEMBER track="<track item ID>"/> ...
namespace TrackGroups
{
    inline const juce::Identifier groupsType { "TONEMATIC_GROUPS" }, groupType { "GROUP" }, memberType { "MEMBER" };
    inline const juce::Identifier idProp { "id" }, nameProp { "name" }, activeProp { "active" },
                                  volumeProp { "volume" }, muteProp { "mute" }, soloProp { "solo" }, trackProp { "track" },
                                  editProp { "edit" };

    inline juce::ValueTree getGroupsTree (te::Edit& edit)
    {
        return edit.state.getOrCreateChildWithName (groupsType, nullptr);
    }

    inline juce::Array<juce::ValueTree> getGroups (te::Edit& edit)
    {
        juce::Array<juce::ValueTree> result;

        for (auto g : getGroupsTree (edit))
            if (g.hasType (groupType))
                result.add (g);

        return result;
    }

    inline juce::String getLetter (te::Edit& edit, const juce::ValueTree& group)
    {
        auto index = getGroups (edit).indexOf (group);
        return index < 0 ? juce::String() : juce::String::charToString ((juce::juce_wchar) ('a' + index % 26));
    }

    inline bool contains (const juce::ValueTree& group, const te::Track& track)
    {
        for (auto m : group)
            if (m.hasType (memberType) && m[trackProp].toString() == track.itemID.toString())
                return true;

        return false;
    }

    // The groups a track is in (active or not).
    inline juce::Array<juce::ValueTree> getGroupsOf (te::Track& track)
    {
        juce::Array<juce::ValueTree> result;

        for (auto g : getGroups (track.edit))
            if (contains (g, track))
                result.add (g);

        return result;
    }

    // Every other track an active group links to this one for `what`
    // (volumeProp, muteProp, soloProp or editProp).
    inline juce::Array<te::Track*> getLinkedTracks (te::Track& track, const juce::Identifier& what)
    {
        juce::Array<te::Track*> result;

        for (auto g : getGroupsOf (track))
            if ((bool) g[activeProp] && (bool) g.getProperty (what, what == editProp))
                for (auto m : g)
                    if (m.hasType (memberType))
                        if (auto* t = te::findTrackForID (track.edit, te::EditItemID::fromString (m[trackProp].toString())))
                            if (t != &track)
                                result.addIfNotAlreadyThere (t);

        return result;
    }

    //==============================================================================
    inline juce::ValueTree createGroup (te::Edit& edit, const juce::String& name, const juce::Array<te::Track*>& tracks,
                                        bool linkVolume = true, bool linkMute = true, bool linkSolo = true, bool linkEdit = true)
    {
        juce::ValueTree g (groupType, { { idProp, juce::Uuid().toString() }, { nameProp, name }, { activeProp, true },
                                        { volumeProp, linkVolume }, { muteProp, linkMute }, { soloProp, linkSolo },
                                        { editProp, linkEdit } });

        for (auto* t : tracks)
            g.appendChild (juce::ValueTree (memberType, { { trackProp, t->itemID.toString() } }), nullptr);

        getGroupsTree (edit).appendChild (g, &edit.getUndoManager());
        return g;
    }

    inline void addTrack (juce::ValueTree group, te::Track& track)
    {
        if (! contains (group, track))
            group.appendChild (juce::ValueTree (memberType, { { trackProp, track.itemID.toString() } }), &track.edit.getUndoManager());
    }

    inline void removeTrack (juce::ValueTree group, te::Track& track)
    {
        for (int i = group.getNumChildren(); --i >= 0;)
            if (group.getChild (i)[trackProp].toString() == track.itemID.toString())
                group.removeChild (i, &track.edit.getUndoManager());
    }

    inline void deleteGroup (te::Edit& edit, juce::ValueTree group)
    {
        getGroupsTree (edit).removeChild (group, &edit.getUndoManager());
    }

    inline juce::String nextGroupName (te::Edit& edit)
    {
        return "Group " + juce::String (getGroups (edit).size() + 1);
    }

    //==============================================================================
    // A fader move on `track` by `deltaDb`: the same move on every track
    // linked to it (relative, as in PT -- each keeps its own offset).
    inline void followVolume (te::Track& track, float deltaDb)
    {
        if (std::abs (deltaDb) < 1.0e-4f)
            return;

        for (auto* t : getLinkedTracks (track, volumeProp))
            if (auto vp = TrackStacks::getVolumePlugin (*t))
                vp->setVolumeDb (juce::jlimit (-60.0f, 6.0f, vp->getVolumeDb() + deltaDb));
    }

    inline void followMute (te::Track& track)
    {
        for (auto* t : getLinkedTracks (track, muteProp))
            t->setMute (track.isMuted (false));
    }

    inline void followSolo (te::Track& track)
    {
        for (auto* t : getLinkedTracks (track, soloProp))
            t->setSolo (track.isSolo (false));
    }

    // Sets the track's fader and moves its group with it.
    inline void setVolumeDb (te::Track& track, float newDb)
    {
        if (auto vp = TrackStacks::getVolumePlugin (track))
        {
            auto delta = newDb - vp->getVolumeDb();
            vp->setVolumeDb (newDb);
            followVolume (track, delta);
        }
        else if (auto vca = TrackStacks::getVcaPlugin (track))
        {
            vca->setVolumeDb (newDb);
        }
    }

    // Edit groups: the clips on the edit-linked tracks that lie within this
    // clip's time range (10 ms either side), which edits to it carry along.
    // Clip groups (PT's region groups): clips sharing this id move, delete,
    // mute, nudge and split together. Made with Edit > Group Clips.
    inline const juce::Identifier clipGroupProp { "tonematicClipGroup" };

    inline juce::String getClipGroup (const te::Clip& clip)   { return clip.state[clipGroupProp].toString(); }

    inline juce::Array<te::Clip*> getClipGroupMembers (te::Clip& clip)
    {
        juce::Array<te::Clip*> result;
        auto id = getClipGroup (clip);

        if (id.isEmpty())
            return result;

        for (auto* t : te::getClipTracks (clip.edit))
            for (auto* c : t->getClips())
                if (c != &clip && getClipGroup (*c) == id)
                    result.add (c);

        return result;
    }

    inline juce::Array<te::Clip*> getEditPartners (te::Clip& clip)
    {
        auto result = getClipGroupMembers (clip);
        auto* track = clip.getTrack();

        if (track == nullptr)
            return result;

        auto range = clip.getEditTimeRange();
        const double tolerance = 0.01;

        for (auto* t : getLinkedTracks (*track, editProp))
            if (auto* ct = dynamic_cast<te::ClipTrack*> (t))
                for (auto* c : ct->getClips())
                {
                    auto r = c->getEditTimeRange();

                    if (r.getStart().inSeconds() >= range.getStart().inSeconds() - tolerance
                         && r.getEnd().inSeconds() <= range.getEnd().inSeconds() + tolerance)
                        result.addIfNotAlreadyThere (c);
                }

        return result;
    }

    // The track and every track edit-linked to it.
    inline juce::Array<te::Track*> withEditGroup (te::Track& track)
    {
        auto all = getLinkedTracks (track, editProp);
        all.insert (0, &track);
        return all;
    }

    // Gesture begin/end (Touch/Latch automation) on the whole group.
    inline void volumeGesture (te::Track& track, bool begin)
    {
        if (begin)
            track.edit.getUndoManager().beginNewTransaction ("Volume");

        auto all = getLinkedTracks (track, volumeProp);
        all.add (&track);

        for (auto* t : all)
        {
            te::AutomatableParameter* param = nullptr;

            if (auto vp = TrackStacks::getVolumePlugin (*t))       param = vp->volParam.get();
            else if (auto vca = TrackStacks::getVcaPlugin (*t))    param = vca->volParam.get();

            if (param != nullptr)
            {
                if (begin) param->parameterChangeGestureBegin();
                else       param->parameterChangeGestureEnd();
            }
        }
    }
}
