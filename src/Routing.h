#pragma once

#include <JuceHeader.h>
#include <set>
#include "TrackStacks.h"

namespace te = tracktion;

// Reaper-style flexible routing on top of Tracktion's aux busses and track
// outputs:
//  - Send to any track: the destination gets a receive (an aux return at
//    the top of its chain, on a bus of its own, named after it), the
//    source an aux send on that bus, pre- or post-fader. Any number of
//    tracks can send to the same destination, and one track can send to
//    many.
//  - Output to a track: a track's main output can go to another track
//    instead of the master (Reaper's "parent send" pointed anywhere).
// Busses 1-8 stay the hand-picked PT-style busses; receives use 9 and up.
namespace Routing
{
    constexpr int firstReceiveBus = 8;  // zero-based: "Bus 9"
    constexpr int maxBusses = 32;

    // A send or return's bus, or -1.
    inline int getBus (te::Plugin& p)
    {
        if (auto* s = dynamic_cast<te::AuxSendPlugin*> (&p))   return s->busNumber;
        if (auto* r = dynamic_cast<te::AuxReturnPlugin*> (&p)) return r->busNumber;
        return -1;
    }

    // The bus a track receives on (its first aux return), or -1.
    inline int getReceiveBus (te::Track& t)
    {
        for (auto* p : t.pluginList)
            if (auto* r = dynamic_cast<te::AuxReturnPlugin*> (p))
                return r->busNumber;

        return -1;
    }

    // True if audio leaving `from` can reach `to` -- through track outputs,
    // sends or stacks. Routing `to` back into `from` would then loop.
    inline bool feeds (te::Track& from, te::Track& to)
    {
        auto& edit = from.edit;
        auto tracks = TrackStacks::getMixerTracks (edit);
        std::set<te::Track*> seen;
        juce::Array<te::Track*> todo { &from };

        while (! todo.isEmpty())
        {
            auto* t = todo.removeAndReturn (todo.size() - 1);

            if (t == &to)
                return true;

            if (! seen.insert (t).second)
                continue;

            // Into its stack, unless it's set not to (send to parent off).
            if (auto* stack = TrackStacks::getStack (*t); stack != nullptr && ! t->isExcludedFromParentSubmix())
                todo.add (stack);

            if (auto* at = dynamic_cast<te::AudioTrack*> (t))
                if (auto* dest = at->getOutput().getDestinationTrack())
                    todo.add (dest);

            // A summing stack's own output.
            if (auto* ft = dynamic_cast<te::FolderTrack*> (t))
                if (auto* out = ft->getOutput())
                    if (auto* dest = out->getDestinationTrack())
                        todo.add (dest);

            for (auto* p : t->pluginList)
                if (auto* send = dynamic_cast<te::AuxSendPlugin*> (p))
                    for (auto* other : tracks)
                        if (getReceiveBus (*other) == send->busNumber)
                            todo.add (other);
        }

        return false;
    }

    // The tracks `source` could send or output to without a feedback loop.
    inline juce::Array<te::Track*> getPossibleDestinations (te::Track& source, bool audioTracksOnly)
    {
        juce::Array<te::Track*> result;

        for (auto* t : TrackStacks::getMixerTracks (source.edit))
            if (t != &source && (! audioTracksOnly || dynamic_cast<te::AudioTrack*> (t) != nullptr)
                 && ! feeds (*t, source))
                result.add (t);

        return result;
    }

    // The destination's receive bus, creating its aux return (first in its
    // chain, so the track's own inserts process what it receives) if it
    // has none yet. -1 if every bus is taken.
    inline int getOrCreateReceiveBus (te::Track& dest)
    {
        auto& edit = dest.edit;
        int bus = getReceiveBus (dest);

        if (bus < 0)
        {
            std::set<int> used;

            for (auto* t : te::getAllTracks (edit))
                for (auto* p : t->pluginList)
                    if (auto b = getBus (*p); b >= 0)
                        used.insert (b);

            for (int b = firstReceiveBus; b < maxBusses && bus < 0; ++b)
                if (used.count (b) == 0)
                    bus = b;

            if (bus < 0)
                return -1;

            if (auto ret = edit.getPluginCache().createNewPlugin (te::AuxReturnPlugin::xmlTypeName, {}))
            {
                static_cast<te::AuxReturnPlugin*> (ret.get())->busNumber = bus;
                dest.pluginList.insertPlugin (ret, 0, nullptr);
            }
        }

        edit.setAuxBusName (bus, dest.getName());
        return bus;
    }

    // Reaper's send: source -> dest at unity, pre- or post-fader.
    inline te::Plugin* addSend (te::Track& source, te::Track& dest, bool preFader)
    {
        auto bus = getOrCreateReceiveBus (dest);

        if (bus < 0)
            return nullptr;

        auto& edit = source.edit;
        auto plugin = edit.getPluginCache().createNewPlugin (te::AuxSendPlugin::xmlTypeName, {});

        if (plugin == nullptr)
            return nullptr;

        auto* send = static_cast<te::AuxSendPlugin*> (plugin.get());
        send->busNumber = bus;
        send->setGainDb (0.0f);

        auto volumeIndex = source.pluginList.indexOf (TrackStacks::getVolumePlugin (source));
        source.pluginList.insertPlugin (plugin, preFader ? volumeIndex : volumeIndex + 1, nullptr);
        return plugin.get();
    }

    inline bool isPreFader (te::Plugin& p)
    {
        if (auto* t = p.getOwnerTrack())
            return t->pluginList.indexOf (&p) < t->pluginList.indexOf (TrackStacks::getVolumePlugin (*t));

        return false;
    }

    // Receive busses follow their track's name (rename a track and the
    // sends to it say the new name).
    inline void syncReceiveBusNames (te::Edit& edit)
    {
        for (auto* t : TrackStacks::getMixerTracks (edit))
            if (auto bus = getReceiveBus (*t); bus >= firstReceiveBus)
                if (edit.getAuxBusName (bus) != t->getName())
                    edit.setAuxBusName (bus, t->getName());
    }

    //==============================================================================
    // The summing stack a track (or stack) plays into when "send to parent" is on, if any.
    inline te::FolderTrack* getSummingParent (te::Track& t)
    {
        for (auto* p = TrackStacks::getStack (t); p != nullptr; p = TrackStacks::getStack (*p))
            if (p->isSubmixFolder())
                return p;

        return nullptr;
    }

    // Where a track's or summing stack's own output goes (ignoring a stack it plays into).
    inline te::TrackOutput* getOwnOutput (te::Track& t)
    {
        if (auto* at = dynamic_cast<te::AudioTrack*> (&t))  return &at->getOutput();
        if (auto* ft = dynamic_cast<te::FolderTrack*> (&t)) return ft->getOutput();   // (summing stacks only)
        return nullptr;
    }

    // The track's (or summing stack's) main output to `dest`, or the master
    // (nullptr), or nowhere -- taking it out of a summing stack's sum if it's in
    // one; or back into that sum (`intoStack`). One undo step; the graph follows.
    inline void setOutput (te::Track& t, te::AudioTrack* dest, bool none, bool intoStack = false)
    {
        auto& edit = t.edit;
        edit.getUndoManager().beginNewTransaction ("Output");

        if (intoStack)
        {
            t.setExcludedFromParentSubmix (false);
        }
        else
        {
            if (getSummingParent (t) != nullptr)
                t.setExcludedFromParentSubmix (true);

            auto* audio = dynamic_cast<te::AudioTrack*> (&t);
            auto* folder = dynamic_cast<te::FolderTrack*> (&t);

            if (audio == nullptr && (folder == nullptr || ! folder->isSubmixFolder()))
                return;

            auto& o = audio != nullptr ? audio->getOutput() : folder->getOrCreateOwnOutput();

            if (dest != nullptr) o.setOutputToTrack (dest);
            else if (none)       o.setOutputToNone();
            else                 o.setOutputToDefaultDevice (false);
        }

        edit.restartPlayback();
    }

    // The sends from `source` to `dest`'s receive bus.
    inline juce::Array<te::AuxSendPlugin*> getSends (te::Track& source, te::Track& dest)
    {
        juce::Array<te::AuxSendPlugin*> sends;

        if (auto bus = getReceiveBus (dest); bus >= 0)
            for (auto* p : source.pluginList)
                if (auto* send = dynamic_cast<te::AuxSendPlugin*> (p); send != nullptr && send->busNumber == bus)
                    sends.add (send);

        return sends;
    }

    inline void removeSends (te::Track& source, te::Track& dest)
    {
        for (auto* send : getSends (source, dest))
            send->deleteFromParent();
    }

    // Where a track's main output goes, for the mixer's I/O section.
    inline juce::String getOutputName (te::Track& t)
    {
        if (t.isPartOfSubmix())
            if (auto* stack = TrackStacks::getStack (t))
                return "> " + stack->getName();

        if (auto* ft = dynamic_cast<te::FolderTrack*> (&t); ft != nullptr && ! ft->isSubmixFolder())
            return TrackStacks::getStack (t) != nullptr ? "> " + TrackStacks::getStack (t)->getName() : juce::String ("Master");

        if (auto* out = getOwnOutput (t))
        {
            if (auto* dest = out->getDestinationTrack())
                return "> " + dest->getName();

            if (out->outputsToNone())
                return "No Output";

            if (auto* dev = out->getOutputDevice (false); dev != nullptr && dev->isMidi())
                return "MIDI: " + dev->getName();
        }

        return "Master";
    }

    // The output menu of a track or summing stack (the mixer's I/O, a tall
    // track's output button, a stack header's Output...). Inside a summing
    // stack it offers "Into <stack>" -- summed, the default -- and anywhere
    // else, which takes it out of the stack's sum (Reaper's "send to parent"
    // off) while it stays in the stack.
    inline void showOutputMenu (te::Track& track, juce::Component& target, std::function<void()> onChanged)
    {
        auto* at = dynamic_cast<te::AudioTrack*> (&track);
        auto* ft = dynamic_cast<te::FolderTrack*> (&track);
        auto* sumInto = getSummingParent (track);

        if ((at == nullptr && ft == nullptr) || (ft != nullptr && ! ft->isSubmixFolder()))
        {
            juce::PopupMenu menu;
            menu.addItem (-1, "A folder stack only organises: its tracks keep their own outputs", false);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target));
            return;
        }

        enum { masterId = 1, noneId, intoId, trackBase = 100, midiBase = 1000 };
        const bool summed = sumInto != nullptr && track.isPartOfSubmix();
        auto* out = getOwnOutput (track);
        auto* current = ! summed && out != nullptr ? out->getDestinationTrack() : nullptr;
        const bool none = ! summed && out != nullptr && out->outputsToNone();
        auto* currentDevice = ! summed && out != nullptr ? out->getOutputDevice (false) : nullptr;
        const bool toMidi = currentDevice != nullptr && currentDevice->isMidi();

        juce::Array<te::AudioTrack*> dests;
        juce::PopupMenu tracks;

        for (auto* t : getPossibleDestinations (track, true))
            if (auto* d = dynamic_cast<te::AudioTrack*> (t); d != nullptr && ! d->isPartOfSubmix() && ! d->isAChildOf (track))
            {
                tracks.addItem (trackBase + dests.size(), d->getName(), true, d == current);
                dests.add (d);
            }

        juce::PopupMenu menu;
        menu.addSectionHeader ("Output");

        if (sumInto != nullptr)
            menu.addItem (intoId, "Into " + sumInto->getName() + " (summed)", true, summed);

        menu.addItem (masterId, "Master", true, ! summed && current == nullptr && ! none && ! toMidi);
        menu.addSubMenu ("To Track", tracks, ! dests.isEmpty());
        menu.addItem (noneId, "No Output", true, none);

        // An external synth / drum machine: the track's MIDI to a MIDI output.
        auto& dm = track.edit.engine.getDeviceManager();
        juce::StringArray midiIds;

        if (at != nullptr)
        {
            juce::PopupMenu midiOuts;

            for (int i = 0; i < dm.getNumMidiOutDevices(); ++i)
                if (auto* d = dm.getMidiOutDevice (i))
                {
                    midiOuts.addItem (midiBase + midiIds.size(), d->getName(), true, d == currentDevice);
                    midiIds.add (d->getDeviceID());
                }

            if (midiIds.isEmpty())
                midiOuts.addItem (-1, "No MIDI outputs", false);

            menu.addSubMenu ("MIDI Out (external synth)", midiOuts);
        }

        if (sumInto != nullptr)
        {
            menu.addSeparator();
            menu.addItem (-1, "(Anything but Into " + sumInto->getName() + " leaves its sum; the track stays in the stack)", false);
        }

        te::Track::Ptr trackPtr (&track);
        juce::Array<te::AudioTrack::Ptr> destPtrs;

        for (auto* d : dests)
            destPtrs.add (d);

        const bool inSummingStack = sumInto != nullptr;

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                            [trackPtr, destPtrs, onChanged, midiIds, inSummingStack] (int result)
        {
            if (result <= 0)
                return;

            auto& edit = trackPtr->edit;

            if (result == intoId)
                setOutput (*trackPtr, nullptr, false, true);
            else if (result == masterId)
                setOutput (*trackPtr, nullptr, false);
            else if (result == noneId)
                setOutput (*trackPtr, nullptr, true);
            else if (result >= trackBase && result < trackBase + destPtrs.size())
                setOutput (*trackPtr, destPtrs[result - trackBase].get(), false);
            else if (result >= midiBase && result < midiBase + midiIds.size())
            {
                edit.getUndoManager().beginNewTransaction ("Output");

                if (inSummingStack)
                    trackPtr->setExcludedFromParentSubmix (true);

                auto& devices = edit.engine.getDeviceManager();

                for (int i = 0; i < devices.getNumMidiOutDevices(); ++i)
                    if (auto* d = devices.getMidiOutDevice (i); d != nullptr && d->getDeviceID() == midiIds[result - midiBase])
                        d->setEnabled (true);   // switched on so it can play

                if (auto* audio = dynamic_cast<te::AudioTrack*> (trackPtr.get()))
                    audio->getOutput().setOutputToDeviceID (midiIds[result - midiBase]);

                edit.restartPlayback();
            }

            if (onChanged) onChanged();
        });
    }
}
