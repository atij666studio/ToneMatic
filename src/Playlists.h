#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// PT's playlists / Logic's track alternatives: a track keeps several
// versions of its clips -- different edits of a solo, a comp and the raw
// takes -- and plays one at a time. The playing one is the track's clips;
// the others are kept in the track's state (a PLAYLISTS child holding a
// PLAYLIST of clip copies each), so they save with the session and every
// switch, new, duplicate or delete is one undo step.
namespace Playlists
{
    inline const juce::Identifier listsType { "PLAYLISTS" }, listType { "PLAYLIST" }, nameProp { "name" }, currentProp { "current" };

    inline juce::ValueTree getLists (te::AudioTrack& track, bool create)
    {
        auto lists = track.state.getChildWithName (listsType);

        if (! lists.isValid() && create)
        {
            lists = juce::ValueTree (listsType);
            lists.setProperty (currentProp, track.getName() + ".01", nullptr);
            track.state.appendChild (lists, &track.edit.getUndoManager());
        }

        return lists;
    }

    inline juce::String getCurrentName (te::AudioTrack& track)
    {
        auto lists = getLists (track, false);
        return lists.isValid() ? lists[currentProp].toString() : track.getName() + ".01";
    }

    // Every playlist's name, the playing one included, in order made.
    inline juce::StringArray getNames (te::AudioTrack& track)
    {
        juce::StringArray names { getCurrentName (track) };

        for (auto l : getLists (track, false))
            if (l.hasType (listType))
                names.addIfNotAlreadyThere (l[nameProp].toString());

        names.sort (true);
        return names;
    }

    inline juce::String nextName (te::AudioTrack& track)
    {
        auto names = getNames (track);

        for (int n = 1;; ++n)
        {
            auto name = track.getName() + "." + juce::String (n).paddedLeft ('0', 2);

            if (! names.contains (name))
                return name;
        }
    }

    // The playing clips, stored away as `name` (replacing any stored copy).
    inline void storeCurrent (te::AudioTrack& track, const juce::String& name)
    {
        auto* um = &track.edit.getUndoManager();
        auto lists = getLists (track, true);

        for (int i = lists.getNumChildren(); --i >= 0;)
            if (lists.getChild (i)[nameProp].toString() == name)
                lists.removeChild (i, um);

        juce::ValueTree list (listType);
        list.setProperty (nameProp, name, nullptr);

        for (auto* clip : track.getClips())
            list.appendChild (clip->state.createCopy(), nullptr);

        lists.appendChild (list, um);
    }

    inline void clearClips (te::AudioTrack& track)
    {
        for (auto* clip : juce::Array<te::Clip*> (track.getClips()))
            clip->removeFromParent();
    }

    // Plays `name` instead of the current playlist (which is kept).
    inline void switchTo (te::AudioTrack& track, const juce::String& name)
    {
        auto* um = &track.edit.getUndoManager();
        const auto current = getCurrentName (track);

        if (name == current)
            return;

        storeCurrent (track, current);
        clearClips (track);
        auto lists = getLists (track, true);

        for (int i = 0; i < lists.getNumChildren(); ++i)
        {
            auto list = lists.getChild (i);

            if (list[nameProp].toString() == name)
            {
                for (auto clip : list)
                    track.state.appendChild (clip.createCopy(), um);

                lists.removeChild (i, um);
                break;
            }
        }

        lists.setProperty (currentProp, name, um);
    }

    // A new, empty playlist (PT's New Playlist) -- or a copy of the playing
    // one (Duplicate Playlist) -- becomes the playing one.
    inline juce::String createNew (te::AudioTrack& track, bool duplicate)
    {
        auto* um = &track.edit.getUndoManager();
        const auto name = nextName (track);
        juce::Array<juce::ValueTree> copies;

        if (duplicate)
            for (auto* clip : track.getClips())
            {
                auto copy = clip->state.createCopy();
                te::EditItemID::remapIDs (copy, nullptr, track.edit);   // its own clips, not the same ones
                copies.add (copy);
            }

        storeCurrent (track, getCurrentName (track));
        clearClips (track);

        for (auto& c : copies)
            track.state.appendChild (c, um);

        getLists (track, true).setProperty (currentProp, name, um);
        return name;
    }

    // Deletes a stored (not playing) playlist.
    inline void remove (te::AudioTrack& track, const juce::String& name)
    {
        auto lists = getLists (track, false);

        for (int i = 0; i < lists.getNumChildren(); ++i)
            if (lists.getChild (i)[nameProp].toString() == name)
            {
                lists.removeChild (i, &track.edit.getUndoManager());
                return;
            }
    }

    inline void renameCurrent (te::AudioTrack& track, const juce::String& newName)
    {
        if (newName.isNotEmpty() && ! getNames (track).contains (newName))
            getLists (track, true).setProperty (currentProp, newName, &track.edit.getUndoManager());
    }
}
