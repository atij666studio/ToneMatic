#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The Edit window's editing state -- which edit mode and tool are active,
// the grid size, the selected clip and the time selection -- shared by
// reference between EditToolbar (which sets the mode/tool/grid), the track
// rows (which act on all of it), RulerBar and MainComponent (keyboard
// commands), the same way TimelineMetrics::TimelineView is shared.
namespace AtijEdit
{
    enum class Mode { shuffle, spot, slip, grid };
    enum class Tool { zoom, trim, select, grab, scrub };

    struct GridOption
    {
        const char* name;
        double beats;   // in quarter-note beats; 0 means "one bar"
    };

    inline constexpr GridOption gridOptions[] =
    {
        { "1 Bar",       0.0 },
        { "1/2 Note",    2.0 },
        { "1/4 Note",    1.0 },
        { "1/8 Note",    0.5 },
        { "1/16 Note",   0.25 },
        { "1/32 Note",   0.125 },
    };

    // The length of gridOptions[index] in beats at a given time -- "1 Bar"
    // follows the Edit's real time signature there.
    inline double stepInBeats (te::Edit& edit, int index, double atSeconds)
    {
        auto step = gridOptions[index].beats;

        if (step <= 0.0)
        {
            auto& sig = edit.tempoSequence.getTimeSigAt (te::TimePosition::fromSeconds (atSeconds));
            step = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
        }

        return step;
    }

    // Moves a time by a whole number of grid steps, via the tempo map.
    inline double offsetBySteps (te::Edit& edit, int index, double seconds, int steps)
    {
        auto& ts = edit.tempoSequence;
        auto beat = ts.toBeats (te::TimePosition::fromSeconds (seconds)).inBeats();
        beat += steps * stepInBeats (edit, index, seconds);
        return ts.toTime (te::BeatPosition::fromBeats (juce::jmax (0.0, beat))).inSeconds();
    }

    struct State
    {
        Mode mode = Mode::slip;
        Tool tool = Tool::grab;

        // PT's Smart Tool: Trim, Select and Grab at once, by where the mouse
        // is on a clip (edges trim, top corners fade, the upper half selects
        // a range, the lower half moves the clip; empty space selects).
        bool smartTool = false;
        int gridIndex = 4;  // 1/16 note
        int nudgeIndex = 0; // 1 bar

        // Click a track's header/lane to select it (PT highlights it).
        te::EditItemID selectedTrackID;
        te::EditItemID selectedClipID;

        // More tracks picked with it (Ctrl+click a name adds or removes one,
        // Shift+click a run, as in Logic and Reaper) -- for stacking, moving and
        // the track menu. It counts only while it holds selectedTrackID: anything
        // that selects a track on its own (the mixer, keys) leaves it stale and
        // so ignored.
        juce::Array<te::EditItemID> selectedTracks;

        juce::Array<te::EditItemID> getSelectedTrackIDs() const
        {
            if (selectedTracks.contains (selectedTrackID))
                return selectedTracks;

            if (selectedTrackID.isValid())
                return { selectedTrackID };

            return {};
        }

        bool isTrackSelected (te::EditItemID id) const   { return id.isValid() && getSelectedTrackIDs().contains (id); }
        int numSelectedTracks() const                    { return getSelectedTrackIDs().size(); }

        // A plain click: just this track.
        void selectOnlyTrack (te::EditItemID id)
        {
            selectedTrackID = id;
            selectedTracks.clearQuick();
        }

        // PT's clip gain lines drawn (and editable) on audio clips.
        bool showClipGainLines = false;

        // Made with the Select tool; empty when there's no selection.
        te::TimeRange timeSelection;

        // The tracks it covers (drag the Select tool down across tracks, PT's
        // way / Reaper's razor edits); empty means every track.
        juce::Array<te::EditItemID> selectionTracks;

        bool selectionCovers (te::EditItemID id) const
        {
            return selectionTracks.isEmpty() || selectionTracks.contains (id);
        }

        // While a pre/post-roll pass plays: when to stop (PrePostRoll.h); -1 otherwise.
        double playStopAt = -1.0;

        // Which lane each track shows (PT's track view selector): "" for its
        // clips, "vol" / "pan" for the fader's automation, or
        // "<plugin item ID>/<parameter ID>" for any plugin parameter's.
        std::map<juce::String, juce::String> laneKeys;

        juce::String getLaneKey (te::EditItemID id) const
        {
            auto it = laneKeys.find (id.toString());
            return it == laneKeys.end() ? juce::String() : it->second;
        }

        void setLaneKey (te::EditItemID id, const juce::String& key)
        {
            if (key.isEmpty()) laneKeys.erase (id.toString());
            else               laneKeys[id.toString()] = key;
        }

        bool isShowingAutomation (te::EditItemID id) const   { return getLaneKey (id).isNotEmpty(); }

        // Snaps a time to the current grid, using the Edit's real tempo
        // map and time signature. Only meant for Grid mode -- see
        // maybeSnap().
        double snap (te::Edit& edit, double seconds) const
        {
            auto& ts = edit.tempoSequence;
            auto beat = ts.toBeats (te::TimePosition::fromSeconds (seconds)).inBeats();
            auto step = stepInBeats (edit, gridIndex, seconds);
            auto snapped = std::round (beat / step) * step;
            return ts.toTime (te::BeatPosition::fromBeats (snapped)).inSeconds();
        }

        bool shouldSnap() const noexcept  { return mode == Mode::grid; }

        // Magnetic snapping (Logic, Cubase, Studio One, Reaper): edits also land
        // on clip edges and markers near the mouse, in any edit mode, before the grid.
        bool snapToEdges = false;
        const double* pixelsPerSecond = nullptr;   // the Edit window's zoom, for "near" (a few pixels)
        static constexpr double edgeSnapPixels = 8.0;

        // The clip edge or marker nearest `seconds` within reach, or -1 if none
        // (never the selected clip's own edges, nor those of `except`).
        double findEdge (te::Edit& edit, double seconds, const juce::Array<te::EditItemID>& except = {}) const
        {
            if (! snapToEdges)
                return -1.0;

            const double reach = edgeSnapPixels / juce::jmax (1.0, pixelsPerSecond != nullptr ? *pixelsPerSecond : 40.0);
            double best = -1.0, bestDistance = reach;

            auto consider = [&] (double t)
            {
                const auto d = std::abs (t - seconds);

                if (d <= bestDistance)
                {
                    bestDistance = d;
                    best = t;
                }
            };

            for (auto* track : te::getAudioTracks (edit))
                for (auto* clip : track->getClips())
                    if (clip->itemID != selectedClipID && ! except.contains (clip->itemID))
                    {
                        consider (clip->getPosition().getStart().inSeconds());
                        consider (clip->getPosition().getEnd().inSeconds());
                    }

            for (auto* marker : edit.getMarkerManager().getMarkers())
                consider (marker->getPosition().getStart().inSeconds());

            consider (0.0);
            return best;
        }

        double maybeSnap (te::Edit& edit, double seconds) const
        {
            if (auto edge = findEdge (edit, seconds); edge >= 0.0)
                return edge;

            return shouldSnap() ? snap (edit, seconds) : seconds;
        }
    };

    inline te::Clip* findSelectedClip (te::Edit& edit, const State& state)
    {
        if (! state.selectedClipID.isValid())
            return nullptr;

        for (auto* track : te::getAudioTracks (edit))
            for (auto* clip : track->getClips())
                if (clip->itemID == state.selectedClipID)
                    return clip;

        return nullptr;
    }

    // Shuffle mode's ripple: moves every clip on the track that starts at or
    // after `from` by `delta` (negative = earlier), except `except`. Each
    // move is an ordinary undoable edit.
    inline void rippleClips (te::ClipTrack& track, te::TimePosition from, te::TimeDuration delta,
                             const te::Clip* except = nullptr)
    {
        if (std::abs (delta.inSeconds()) < 1.0e-9)
            return;

        juce::Array<te::Clip*> clips (track.getClips()); // copy -- moving can reorder the list

        for (auto* clip : clips)
        {
            auto start = clip->getPosition().getStart();

            if (clip != except && start.inSeconds() >= from.inSeconds() - 1.0e-6)
                clip->setStart (te::TimePosition::fromSeconds (juce::jmax (0.0, (start + delta).inSeconds())), false, true);
        }
    }

    // PT's Repeat: `times` copies of the clip, butted end to end after it
    // (in Shuffle, the clips after it move out of the way first). Returns
    // the last copy.
    inline te::Clip* repeatClip (te::Clip& clip, int times, Mode mode)
    {
        auto length = clip.getPosition().getLength();
        auto end = clip.getPosition().getEnd();
        te::Clip* last = nullptr;

        if (mode == Mode::shuffle)
            if (auto* track = clip.getClipTrack())
                rippleClips (*track, end, te::TimeDuration::fromSeconds (length.inSeconds() * times), &clip);

        for (int i = 0; i < times; ++i)
        {
            if (auto copy = te::duplicateClip (clip))
            {
                copy->setStart (end + te::TimeDuration::fromSeconds (length.inSeconds() * i), false, true);
                last = copy.get();
            }
        }

        return last;
    }
}
