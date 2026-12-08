#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Per-track input selection -- PT's input selector in the I/O section.
// Before this, only "Auto-Route Inputs" ever assigned an input, so a track
// made with "+ Add Track" had none and its record-arm button did nothing.
namespace TrackInputs
{
    // The input device feeding this track, or nullptr.
    inline te::InputDevice* getInput (te::AudioTrack& track)
    {
        for (auto* instance : track.edit.getAllInputDevices())
            if (instance->getTargets().contains (track.itemID))
                return &instance->getInputDevice();

        return nullptr;
    }

    inline juce::String getInputName (te::AudioTrack& track)
    {
        if (auto* in = getInput (track))
            return in->getName();

        return "No Input";
    }

    // Routes device to the track (several tracks may share an input, as in
    // PT); nullptr clears the track's input. Enables the device first if
    // needed -- disabled devices have no instance in the Edit to route.
    inline juce::String setInput (te::AudioTrack& track, te::InputDevice* device)
    {
        auto& edit = track.edit;
        auto* um = &edit.getUndoManager();

        for (auto* instance : edit.getAllInputDevices())
            if (instance->getTargets().contains (track.itemID))
                (void) instance->removeTarget (track.itemID, um);

        if (device == nullptr)
            return {};

        if (! device->isEnabled())
        {
            device->setMonitorMode (te::InputDevice::MonitorMode::automatic);
            device->setEnabled (true);
        }

        edit.getTransport().ensureContextAllocated();

        // Another track's output (resampling): its device has no instance in
        // the playback until something records from it.
        if (device->isTrackDevice())
            if (auto* context = edit.getCurrentPlaybackContext(); context != nullptr && context->getInputFor (device) == nullptr)
                context->addWaveInputDeviceInstance (*device);

        for (auto* instance : edit.getAllInputDevices())
        {
            if (&instance->getInputDevice() == device)
            {
                auto result = instance->setTarget (track.itemID, false, um, 0);
                edit.restartPlayback();
                return result ? juce::String() : result.error();
            }
        }

        return "The input \"" + device->getName() + "\" isn't available to this session.";
    }

    // A new track's input, as Pro Tools does it: the first audio input no
    // other track is using (In 1, then In 2...; all taken: the first one),
    // so record-arm + record just works. Leaves the track alone if it has
    // an input already or there are no audio inputs (yet -- at launch the
    // device opens after the window; MainComponent calls this again then).
    inline void assignDefaultInput (te::AudioTrack& track)
    {
        auto& dm = track.edit.engine.getDeviceManager();

        if (dm.getNumWaveInDevices() == 0 || getInput (track) != nullptr)
            return;

        juce::Array<te::InputDevice*> used;

        for (auto* t : te::getAudioTracks (track.edit))
            if (t != &track)
                if (auto* in = getInput (*t))
                    used.add (in);

        te::InputDevice* choice = nullptr;

        for (int i = 0; i < dm.getNumWaveInDevices() && choice == nullptr; ++i)
            if (auto* d = dm.getWaveInDevice (i); d != nullptr && ! used.contains (d))
                choice = d;

        if (choice == nullptr)
            choice = dm.getWaveInDevice (0);

        if (choice != nullptr)
            (void) setInput (track, choice);
    }

    // Pops up "No Input" + every audio input of the current device; the
    // current one is ticked. onChanged runs after a choice is applied.
    inline void showMenu (te::AudioTrack& track, juce::Component& target, std::function<void()> onChanged)
    {
        auto& dm = track.edit.engine.getDeviceManager();
        auto* current = getInput (track);

        juce::PopupMenu menu;
        menu.addSectionHeader ("Input for " + track.getName());
        menu.addItem (1, "No Input", true, current == nullptr);
        menu.addSeparator();

        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* d = dm.getWaveInDevice (i))
                menu.addItem (100 + i, d->getName(), true, d == current);

        if (dm.getNumWaveInDevices() == 0)
            menu.addItem (2, "(No audio inputs -- check Window > Audio Settings)", false);

        // MIDI inputs, for recording MIDI into the track (put an instrument
        // on it to hear it).
        if (dm.getNumMidiInDevices() > 0)
        {
            menu.addSectionHeader ("MIDI");

            for (int i = 0; i < dm.getNumMidiInDevices(); ++i)
                if (auto d = dm.getMidiInDevice (i))
                    menu.addItem (1000 + i, d->getName(), true, d.get() == current);
        }

        // Other tracks' outputs (Reaper's "record output", Logic's bus
        // inputs): record what a track plays, its plugins and all.
        auto tracks = te::getAudioTracks (track.edit);
        bool anyOther = false;

        for (int i = 0; i < tracks.size(); ++i)
        {
            if (tracks[i] == &track)
                continue;

            if (! anyOther)
                menu.addSectionHeader ("Track Outputs (resample)");

            anyOther = true;
            auto* d = &tracks[i]->getWaveInputDevice();
            menu.addItem (5000 + i, tracks[i]->getName(), true, d == current);
        }

        te::AudioTrack::Ptr trackPtr (&track);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                            [trackPtr, onChanged, &dm, tracks] (int result)
        {
            if (result == 0)
                return;

            juce::String error;

            if (result == 1)
                error = setInput (*trackPtr, nullptr);
            else if (result >= 5000)
                error = juce::isPositiveAndBelow (result - 5000, tracks.size())
                          ? setInput (*trackPtr, &tracks[result - 5000]->getWaveInputDevice()) : juce::String();
            else if (result >= 1000)
                error = setInput (*trackPtr, dm.getMidiInDevice (result - 1000).get());
            else if (result >= 100)
                error = setInput (*trackPtr, dm.getWaveInDevice (result - 100));

            if (error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Input", error);

            if (onChanged)
                onChanged();
        });
    }
}
