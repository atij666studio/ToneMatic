#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Logic-style take folders with quick-swipe comping (PT calls the same idea
// playlists). A loop-recorded clip's takes become a folder on its track:
// each take shows in a lane under the track, and dragging across a lane
// ("swiping") makes that part of the take the one that plays. The comp is
// built from ordinary audio clips -- one per comp segment, cut from its
// take's file, with short crossfades at the joins -- so it plays, bounces
// and edits like anything else, and every change is undoable.
//
// Stored on the track (saved with the session):
//   <TONEMATIC_TAKEFOLDER id start end offset expanded>
//     <TAKE source name/> ...            every take, all aligned to `start`
//     <COMPSEG start end take/> ...      the comp, in time order
// and each comp clip carries tonematicTakeFolder="<folder id>".
namespace TakeFolders
{
    inline const juce::Identifier folderType  { "TONEMATIC_TAKEFOLDER" };
    inline const juce::Identifier takeType    { "TAKE" };
    inline const juce::Identifier segmentType { "COMPSEG" };
    inline const juce::Identifier clipFolderProperty { "tonematicTakeFolder" };

    inline const juce::Identifier idProp { "id" }, startProp { "start" }, endProp { "end" }, offsetProp { "offset" },
                                  expandedProp { "expanded" }, sourceProp { "source" }, nameProp { "name" }, takeProp { "take" };

    constexpr double crossfadeSeconds = 0.01;
    constexpr int laneHeight = 22;

    inline juce::Array<juce::ValueTree> getFolders (const juce::ValueTree& trackState)
    {
        juce::Array<juce::ValueTree> result;

        for (auto c : trackState)
            if (c.hasType (folderType))
                result.add (c);

        return result;
    }

    inline juce::ValueTree findFolder (const juce::ValueTree& trackState, const juce::String& id)
    {
        for (auto f : getFolders (trackState))
            if (f[idProp].toString() == id)
                return f;

        return {};
    }

    inline int getNumTakes (const juce::ValueTree& folder)
    {
        int n = 0;

        for (auto c : folder)
            if (c.hasType (takeType))
                ++n;

        return n;
    }

    inline juce::ValueTree getTake (const juce::ValueTree& folder, int index)
    {
        int n = 0;

        for (auto c : folder)
            if (c.hasType (takeType) && n++ == index)
                return c;

        return {};
    }

    struct Segment { double start, end; int take; };

    inline std::vector<Segment> getComp (const juce::ValueTree& folder)
    {
        std::vector<Segment> segs;

        for (auto c : folder)
            if (c.hasType (segmentType))
                segs.push_back ({ (double) c[startProp], (double) c[endProp], (int) c[takeProp] });

        std::sort (segs.begin(), segs.end(), [] (auto& a, auto& b) { return a.start < b.start; });
        return segs;
    }

    // Extra height the track needs for the take lanes of its open folders.
    inline int getExtraLaneHeight (const juce::ValueTree& trackState)
    {
        int lanes = 0;

        for (auto f : getFolders (trackState))
            if ((bool) f[expandedProp])
                lanes = juce::jmax (lanes, getNumTakes (f));

        return lanes * laneHeight;
    }

    inline juce::String getFolderOf (const te::Clip& clip)  { return clip.state[clipFolderProperty].toString(); }

    //==============================================================================
    // Replaces the folder's comp clips with fresh ones for its current comp.
    inline void rebuildComp (te::AudioTrack& track, const juce::ValueTree& folder)
    {
        auto id = folder[idProp].toString();
        auto& edit = track.edit;

        for (auto* clip : juce::Array<te::Clip*> (track.getClips()))
            if (getFolderOf (*clip) == id)
                clip->removeFromParent();

        auto folderStart = (double) folder[startProp];
        auto folderOffset = (double) folder[offsetProp];
        auto segs = getComp (folder);

        for (size_t i = 0; i < segs.size(); ++i)
        {
            auto take = getTake (folder, segs[i].take);
            auto file = te::SourceFileReference::findFileFromString (edit, take[sourceProp].toString());

            // Joins overlap by a short crossfade, centred on the join.
            const bool joinBefore = i > 0;
            const bool joinAfter  = i + 1 < segs.size();
            auto start = segs[i].start - (joinBefore ? crossfadeSeconds / 2 : 0.0);
            auto end   = segs[i].end   + (joinAfter  ? crossfadeSeconds / 2 : 0.0);

            te::ClipPosition pos { { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (end) },
                                   te::TimeDuration::fromSeconds (folderOffset + (start - folderStart)) };

            if (auto clip = track.insertWaveClip (take[nameProp].toString(), file, pos, false))
            {
                clip->state.setProperty (clipFolderProperty, id, &edit.getUndoManager());

                if (joinBefore) clip->setFadeIn  (te::TimeDuration::fromSeconds (crossfadeSeconds));
                if (joinAfter)  clip->setFadeOut (te::TimeDuration::fromSeconds (crossfadeSeconds));
            }
        }
    }

    // Swipe: the take plays from `from` to `to` (clamped to the folder);
    // the rest of the comp is untouched.
    inline void swipe (te::AudioTrack& track, juce::ValueTree folder, int takeIndex, double from, double to)
    {
        auto* um = &track.edit.getUndoManager();
        from = juce::jmax (from, (double) folder[startProp]);
        to   = juce::jmin (to,   (double) folder[endProp]);

        if (to - from < 0.005 || takeIndex < 0 || takeIndex >= getNumTakes (folder))
            return;

        std::vector<Segment> result;

        for (auto& s : getComp (folder))
        {
            if (s.end <= from || s.start >= to)       { result.push_back (s); continue; }
            if (s.start < from)                        result.push_back ({ s.start, from, s.take });
            if (s.end > to)                            result.push_back ({ to, s.end, s.take });
        }

        result.push_back ({ from, to, takeIndex });
        std::sort (result.begin(), result.end(), [] (auto& a, auto& b) { return a.start < b.start; });

        // Merge neighbours playing the same take.
        std::vector<Segment> merged;

        for (auto& s : result)
        {
            if (! merged.empty() && merged.back().take == s.take && std::abs (merged.back().end - s.start) < 1.0e-6)
                merged.back().end = s.end;
            else
                merged.push_back (s);
        }

        for (int i = folder.getNumChildren(); --i >= 0;)
            if (folder.getChild (i).hasType (segmentType))
                folder.removeChild (i, um);

        for (auto& s : merged)
            folder.appendChild (juce::ValueTree (segmentType, { { startProp, s.start }, { endProp, s.end }, { takeProp, s.take } }), um);

        rebuildComp (track, folder);
    }

    // A loop-recorded clip (two or more takes) becomes an open take folder
    // whose comp starts as the take that was playing. Returns the folder,
    // or an invalid tree if the clip has no alternate takes.
    inline juce::ValueTree createFromClip (te::WaveAudioClip& clip)
    {
        auto* track = dynamic_cast<te::AudioTrack*> (clip.getTrack());

        if (track == nullptr)
            return {};

        juce::StringArray sources;

        for (auto take : clip.state.getChildWithName (te::IDs::TAKES))
            sources.addIfNotAlreadyThere (take.getProperty (te::IDs::source).toString());

        sources.removeEmptyStrings();

        if (sources.size() < 2)
            return {};

        auto& edit = clip.edit;
        auto* um = &edit.getUndoManager();
        auto pos = clip.getPosition();
        auto current = clip.getSourceFileReference().source.get();

        juce::ValueTree folder (folderType, { { idProp, juce::Uuid().toString() },
                                              { startProp, pos.getStart().inSeconds() },
                                              { endProp, pos.getEnd().inSeconds() },
                                              { offsetProp, pos.getOffset().inSeconds() },
                                              { expandedProp, true } });

        for (int i = 0; i < sources.size(); ++i)
            folder.appendChild (juce::ValueTree (takeType, { { sourceProp, sources[i] },
                                                             { nameProp, clip.getName() + " take " + juce::String (i + 1) } }), nullptr);

        auto playing = juce::jmax (0, sources.indexOf (current));
        folder.appendChild (juce::ValueTree (segmentType, { { startProp, pos.getStart().inSeconds() },
                                                            { endProp, pos.getEnd().inSeconds() },
                                                            { takeProp, playing } }), nullptr);

        track->state.appendChild (folder, um);
        clip.removeFromParent();
        rebuildComp (*track, folder);
        return folder;
    }

    // Keeps the comp clips, forgets the folder (Logic's Flatten).
    inline void flatten (te::AudioTrack& track, juce::ValueTree folder)
    {
        auto* um = &track.edit.getUndoManager();
        auto id = folder[idProp].toString();

        for (auto* clip : track.getClips())
            if (getFolderOf (*clip) == id)
                clip->state.removeProperty (clipFolderProperty, um);

        track.state.removeChild (folder, um);
    }
}
