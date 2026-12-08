#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Track Stacks (Logic's summing stacks, Reaper's folder tracks): a stack is
// a Tracktion submix FolderTrack. The audio tracks inside it play into the
// stack, which sums them and runs the sum through its own inserts, fader
// and pan before the master -- one fader for all the drums, one reverb on
// the whole stack. In the Edit window a stack has a header row that folds
// its tracks away; in the mixer it has its own channel strip.
//
// A VCA (PT / Logic / Reaper's VCA faders) is the other kind of stack: a
// non-summing FolderTrack with Tracktion's VCA plugin. Its tracks keep their
// own outputs and inserts; its fader only scales all their levels together.
namespace TrackStacks
{
    // Folded/unfolded in the Edit window, saved with the session.
    inline const juce::Identifier collapsedProperty { "tonematicCollapsed" };

    // A VCA's VCA plugin, or nullptr for anything else.
    inline te::VCAPlugin* getVcaPlugin (const te::Track& t)
    {
        auto* ft = dynamic_cast<const te::FolderTrack*> (&t);
        return ft != nullptr && ! ft->isSubmixFolder() ? const_cast<te::FolderTrack*> (ft)->getVCAPlugin() : nullptr;
    }

    inline bool isVca (const te::Track& t)   { return getVcaPlugin (t) != nullptr; }

    inline bool isStack (const te::Track& t)
    {
        auto* ft = dynamic_cast<const te::FolderTrack*> (&t);
        return ft != nullptr && (ft->isSubmixFolder() || isVca (t));
    }

    inline te::FolderTrack* getStack (const te::Track& t)
    {
        return t.getParentFolderTrack();
    }

    // How many stacks a track is inside (0: top level).
    inline int getDepth (const te::Track& t)
    {
        int depth = 0;

        for (auto* s = getStack (t); s != nullptr; s = getStack (*s))
            ++depth;

        return depth;
    }

    // The Edit window's tree: how far a row is indented, and its guide lines --
    // for each stack it's inside (outermost first), a line in that stack's
    // colour; the innermost one ends in an elbow at the stack's last track.
    namespace Tree
    {
        // A row's controls start at 12 + indentFor (TrackListPanel). Level L's
        // rail runs down x = 15 + 22 L -- under the fold triangle of the stack
        // at depth L -- in a tinted column, so a stack and its tracks read as
        // one coloured block (Logic's stacks, Reaper's folder lines).
        constexpr int indentPerLevel = 22, maxLevels = 4, railWidth = 3;

        inline int indentFor (const te::Track& t)   { return juce::jmin (getDepth (t), maxLevels) * indentPerLevel; }
        inline int railX (int level)                 { return 15 + level * indentPerLevel; }

        // The tinted columns and rails for each stack the row is inside, the
        // innermost ending in an elbow into the row (at its last track, the rail stops there).
        template <typename ColourOf>
        void paintGuides (juce::Graphics& g, const te::Track& t, int height, ColourOf&& colourOf)
        {
            juce::Array<te::FolderTrack*> chain;   // innermost first

            for (auto* s = getStack (t); s != nullptr; s = getStack (*s))
                chain.add (s);

            const int levels = juce::jmin (chain.size(), maxLevels);
            const int mid = juce::jmin (height / 2, 22);   // (level with the name on tall rows)

            for (int level = 0; level < levels; ++level)
            {
                auto* stack = chain[chain.size() - 1 - level];   // outermost first
                const bool innermost = level == levels - 1;
                const int x = railX (level);
                const auto colour = colourOf (*stack);

                const auto children = stack->getAllSubTracks (false);
                const te::Track* branch = innermost ? &t : chain[chain.size() - 2 - level];
                const bool last = children.getLast() == branch;

                const int columnLeft = level == 0 ? 0 : x - indentPerLevel / 2;
                g.setColour (colour.withAlpha (0.30f));
                g.fillRect (columnLeft, 0, x + indentPerLevel / 2 - columnLeft, height);

                g.setColour (colour.brighter (0.5f));   // (bright enough to read on the dark theme)

                if (innermost)
                {
                    g.fillRect (x - 1, 0, railWidth, last ? mid + 2 : height);

                    // The elbow, into the row -- faint if it doesn't play into the stack (send to parent off).
                    if (t.isExcludedFromParentSubmix() && stack->isSubmixFolder())
                        g.setColour (colourOf (*stack).withAlpha (0.35f));

                    g.fillRect (x - 1, mid - 1, 12 + (level + 1) * indentPerLevel - (x - 1), railWidth);
                }
                else if (! last)
                {
                    g.fillRect (x - 1, 0, railWidth, height);
                }
            }
        }
    }

    // Hidden from the Edit window and mixer (the Tracks list's dots; PT's show/hide).
    inline const juce::Identifier hiddenProperty { "tonematicHidden" };
    inline bool isHiddenTrack (const te::Track& t)            { return (bool) t.state.getProperty (hiddenProperty, false); }
    inline void setHiddenTrack (te::Track& t, bool hidden)    { t.state.setProperty (hiddenProperty, hidden, nullptr); }

    inline bool isCollapsed (const te::Track& stack)   { return (bool) stack.state.getProperty (collapsedProperty, false); }

    inline void setCollapsed (te::Track& stack, bool collapsed)
    {
        stack.state.setProperty (collapsedProperty, collapsed, nullptr);
    }

    // The fader/pan and meter of an audio track or a stack.
    inline te::VolumeAndPanPlugin* getVolumePlugin (te::Track& t)
    {
        if (auto* at = dynamic_cast<te::AudioTrack*> (&t))  return at->getVolumePlugin();
        if (auto* ft = dynamic_cast<te::FolderTrack*> (&t)) return ft->getVolumePlugin();
        return nullptr;
    }

    inline te::LevelMeterPlugin* getLevelMeterPlugin (te::Track& t)
    {
        return t.pluginList.findFirstPluginOfType<te::LevelMeterPlugin>();
    }

    // Every audio track and stack, in the order the Edit window shows them
    // (a stack comes just before its own tracks).
    inline juce::Array<te::Track*> getMixerTracks (te::Edit& edit)
    {
        juce::Array<te::Track*> result;

        for (auto* t : te::getAllTracks (edit))
            if (dynamic_cast<te::AudioTrack*> (t) != nullptr || isStack (*t))
                result.add (t);

        return result;
    }

    // Changes whenever a track or stack is added, removed, reordered, or
    // moved in or out of a stack -- for views that rebuild on that.
    inline juce::String getLayoutSignature (te::Edit& edit)
    {
        juce::String s;

        for (auto* t : getMixerTracks (edit))
            s << t->itemID.toString() << (isStack (*t) ? "s" : "") << (isHiddenTrack (*t) ? "h" : "") << ":"
              << (getStack (*t) != nullptr ? getStack (*t)->itemID.toString() : juce::String()) << ";";

        return s;
    }

    inline juce::Array<te::FolderTrack*> getStacks (te::Edit& edit)
    {
        juce::Array<te::FolderTrack*> result;

        for (auto* t : te::getAllTracks (edit))
            if (isStack (*t))
                result.add (static_cast<te::FolderTrack*> (t));

        return result;
    }

    inline juce::String nextStackName (te::Edit& edit)
    {
        juce::StringArray used;

        for (auto* s : getStacks (edit))
            used.add (s->getName());

        for (int n = 1;; ++n)
            if (! used.contains ("Stack " + juce::String (n)))
                return "Stack " + juce::String (n);
    }

    inline juce::String nextVcaName (te::Edit& edit, const juce::String& prefix = "VCA")
    {
        juce::StringArray used;

        for (auto* s : getStacks (edit))
            used.add (s->getName());

        for (int n = 1;; ++n)
            if (! used.contains (prefix + " " + juce::String (n)))
                return prefix + " " + juce::String (n);
    }

    // Puts the track at the end of the stack.
    inline void moveIntoStack (te::Track& track, te::FolderTrack& stack)
    {
        if (&track == &stack || getStack (track) == &stack)
            return;

        track.setExcludedFromParentSubmix (false);   // (joining a stack: it plays into it)

        auto children = stack.getAllSubTracks (false);
        stack.edit.moveTrack (&track, te::TrackInsertPoint (&stack, children.isEmpty() ? nullptr : children.getLast()));
    }

    // A new (summing) stack where the track is, with the track inside it.
    inline te::FolderTrack* createStackFrom (juce::Array<te::Track*> tracks, bool summing);
    inline te::FolderTrack* createStackFrom (te::Track& track)   { return createStackFrom (juce::Array<te::Track*> { &track }, true); }

    // A new stack holding all these tracks, in the session's order, where the
    // first of them was (so inside its stack, if it's in one: stacks nest).
    // Summing: Logic's Summing Stack / a Reaper folder -- the tracks play into
    // the stack, which has its own inserts, fader and pan. Not summing:
    // Logic's Folder Stack -- just organised, each track keeps its own output,
    // and the stack's fader is a VCA over their levels.
    inline te::FolderTrack* createStackFrom (juce::Array<te::Track*> tracks, bool summing)
    {
        tracks.removeIf ([] (te::Track* t) { return t == nullptr || isStack (*t); });

        if (tracks.isEmpty())
            return nullptr;

        auto& edit = tracks.getFirst()->edit;
        const auto order = te::getAllTracks (edit);
        std::sort (tracks.begin(), tracks.end(), [&order] (te::Track* a, te::Track* b) { return order.indexOf (a) < order.indexOf (b); });

        if (auto stack = edit.insertNewFolderTrack (te::TrackInsertPoint (*tracks.getFirst(), true), nullptr, summing))
        {
            // (Not "Folder N": Tracktion resets such names to its own numbering on load.)
            stack->setName (summing ? nextStackName (edit) : nextVcaName (edit, "Folder Stack"));
            stack->automationMode.setValue (te::AutomationMode::read, nullptr);

            for (auto* t : tracks)
                moveIntoStack (*t, *stack);

            return stack.get();
        }

        return nullptr;
    }

    // Moves the tracks (in the session's order) to the end of the stack.
    inline void moveIntoStack (juce::Array<te::Track*> tracks, te::FolderTrack& stack)
    {
        const auto order = te::getAllTracks (stack.edit);
        std::sort (tracks.begin(), tracks.end(), [&order] (te::Track* a, te::Track* b) { return order.indexOf (a) < order.indexOf (b); });

        for (auto* t : tracks)
            if (t != nullptr && t != &stack && ! stack.isAChildOf (*t))   // (never a stack into itself)
                moveIntoStack (*t, stack);
    }

    // Tracks by ID (the Edit window's picked ones), in the session's order.
    inline juce::Array<te::Track*> getTracks (te::Edit& edit, const juce::Array<te::EditItemID>& ids)
    {
        juce::Array<te::Track*> result;

        for (auto* t : te::getAllTracks (edit))
            if (ids.contains (t->itemID))
                result.add (t);

        return result;
    }

    // A new VCA holding the track (more can be moved in like any stack).
    inline te::FolderTrack* createVcaFrom (te::Track& track)
    {
        auto& edit = track.edit;

        if (auto stack = edit.insertNewFolderTrack (te::TrackInsertPoint (track, true), nullptr, false))
        {
            stack->setName (nextVcaName (edit));
            stack->automationMode.setValue (te::AutomationMode::read, nullptr);
            moveIntoStack (track, *stack);
            return stack.get();
        }

        return nullptr;
    }

    // Takes the track out of its stack, placing it just after the stack.
    inline void removeFromStack (te::Track& track)
    {
        if (auto* stack = getStack (track))
        {
            track.setExcludedFromParentSubmix (false);
            track.edit.moveTrack (&track, te::TrackInsertPoint (*stack, false));
        }
    }

    // Deletes the stack but keeps its tracks, which take its place.
    inline void unstack (te::FolderTrack& stack)
    {
        auto& edit = stack.edit;
        te::Track* preceding = &stack;

        for (auto* t : stack.getAllSubTracks (false))
        {
            edit.moveTrack (t, te::TrackInsertPoint (stack.getParentTrack(), preceding));
            preceding = t;
        }

        edit.deleteTrack (&stack);
    }
}
