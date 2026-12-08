#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Small wrappers around common Tracktion Engine operations so the UI code
// doesn't need to know the low-level engine API. Kept intentionally minimal
// -- this grows only as new UI actually needs something.
namespace AtijEngine
{
    // A track with no stored name reports "Track <its position>", so its
    // name silently changed whenever an earlier track was deleted or the
    // tracks were reordered (and so did the names of files recorded on
    // it). Storing a name makes it stick -- but Tracktion deliberately
    // erases stored names of the form "Track N" (AudioTrack::
    // sanityCheckName), so unnamed tracks get PT's own default instead:
    // "Audio 1", "Audio 2", ...
    // Numbered from the track's position, but never reusing a name another
    // track already has (delete "Audio 1" then add a track, and position 2
    // would otherwise give a second "Audio 2").
    inline void freezeTrackNames (te::Edit& edit)
    {
        juce::StringArray used;

        for (auto* t : te::getAudioTracks (edit))
            if (t->state[te::IDs::name].toString().isNotEmpty())
                used.add (t->getName());

        for (auto* t : te::getAudioTracks (edit))
        {
            if (t->state[te::IDs::name].toString().isEmpty())
            {
                auto n = t->getAudioTrackNumber();

                while (used.contains ("Audio " + juce::String (n)))
                    ++n;

                t->setName ("Audio " + juce::String (n));
                used.add (t->getName());
            }
        }
    }

    // Tracks start in automation Read (Tracktion's default is Latch, which
    // would record any fader move during playback without being asked).
    // Only tracks that have never had a mode set are changed.
    inline void defaultAutomationModesToRead (te::Edit& edit)
    {
        for (auto* t : te::getAudioTracks (edit))
            if (! t->state.hasProperty (te::IDs::automationMode))
                t->automationMode.setValue (te::AutomationMode::read, nullptr);
    }

    inline te::AudioTrack* getOrAddAudioTrack (te::Edit& edit, int index)
    {
        edit.ensureNumberOfAudioTracks (index + 1);
        freezeTrackNames (edit);
        return te::getAudioTracks (edit)[index];
    }

    // A stable per-track number for picking a display colour (see
    // PT::getTrackColour) -- the track's own ID, not its position in the
    // list, so a track's colour survives an earlier track being deleted.
    inline uint64_t trackColourSeed (const te::Track& track)
    {
        return track.itemID.getRawID();
    }

    inline void togglePlayback (te::Edit& edit)
    {
        auto& transport = edit.getTransport();

        if (transport.isPlaying())
            transport.stop (false, false);
        else
            transport.play (false);
    }

    inline void toggleRecording (te::Edit& edit)
    {
        auto& transport = edit.getTransport();

        if (transport.isRecording())
            // discardRecordings=false -- stopping a recording must keep the
            // take. (TransportControl::stop's first argument is easy to get
            // backwards: true here silently throws away everything just
            // recorded, which is what happened here until an actual
            // record-and-play-back test caught it.)
            transport.stop (false, false);
        else
            transport.record (false);
    }

    inline void setTrackArmed (te::AudioTrack& track, bool armed)
    {
        // Record Safe (RecordingOptions.h): a track that can't be armed.
        if (armed && (bool) track.state.getProperty ("tonematicRecordSafe", false))
            return;

        for (auto instance : track.edit.getAllInputDevices())
            if (te::isOnTargetTrack (*instance, track, 0))
                instance->setRecordingEnabled (track.itemID, armed);
    }

    inline bool isTrackArmed (te::AudioTrack& track)
    {
        for (auto instance : track.edit.getAllInputDevices())
            if (te::isOnTargetTrack (*instance, track, 0))
                return instance->isRecordingEnabled (track.itemID);

        return false;
    }

    inline void toggleMute (te::Track& track)
    {
        track.edit.getUndoManager().beginNewTransaction (track.isMuted (false) ? "Unmute" : "Mute");
        track.setMute (! track.isMuted (false));
    }

    inline void toggleSolo (te::Track& track)
    {
        track.edit.getUndoManager().beginNewTransaction (track.isSolo (false) ? "Unsolo" : "Solo");
        track.setSolo (! track.isSolo (false));
    }

    // A Solo button's click: Ctrl/Cmd+click toggles Solo Safe (PT's solo
    // safe, Logic's / Reaper's too -- the track keeps playing when others are
    // soloed); otherwise solo. True if it soloed (so groups follow).
    inline bool soloButtonClicked (te::Track& track)
    {
        if (juce::ModifierKeys::currentModifiers.isCommandDown())
        {
            track.edit.getUndoManager().beginNewTransaction ("Solo Safe");
            track.setSoloIsolate (! track.isSoloIsolate (false));
            return false;
        }

        toggleSolo (track);
        return true;
    }

    // Colours a Solo button: lit when soloed, outlined and dim when solo safe.
    inline void styleSoloButton (juce::TextButton& b, te::Track& track, juce::Colour lit, juce::Colour dim)
    {
        const bool safe = track.isSoloIsolate (false);
        b.setColour (juce::TextButton::buttonColourId, track.isSolo (false) ? lit : safe ? dim.darker (0.6f) : dim);
        b.setColour (juce::TextButton::textColourOffId, safe ? juce::Colours::white.withAlpha (0.35f) : juce::Colours::white);
        b.setTooltip (safe ? "Solo Safe: keeps playing when other tracks are soloed (Ctrl+click to undo)"
                           : "Solo (Ctrl+click: Solo Safe)");
    }

    inline bool isInputMonitoringEnabled (te::AudioTrack& track)
    {
        for (auto instance : track.edit.getAllInputDevices())
            if (te::isOnTargetTrack (*instance, track, 0))
                return instance->getInputDevice().getMonitorMode() == te::InputDevice::MonitorMode::on;

        return false;
    }

    inline void toggleInputMonitoring (te::AudioTrack& track)
    {
        for (auto instance : track.edit.getAllInputDevices())
        {
            if (te::isOnTargetTrack (*instance, track, 0))
            {
                auto& device = instance->getInputDevice();
                auto mode = device.getMonitorMode();

                // Only toggle the simple on/off modes -- leave "automatic" alone
                // since that's a deliberate user choice made elsewhere.
                if (mode == te::InputDevice::MonitorMode::on || mode == te::InputDevice::MonitorMode::off)
                    device.setMonitorMode (mode == te::InputDevice::MonitorMode::on
                                                ? te::InputDevice::MonitorMode::off
                                                : te::InputDevice::MonitorMode::on);
            }
        }
    }

    // Enables every wave input device and routes each one to its own new
    // audio track, armed and ready to record -- an instant "plug in and go"
    // setup rather than making the user wire up inputs by hand.
    // Gives every audio input that isn't already going to a track a new
    // track of its own, armed. Returns the inputs that couldn't be routed
    // (with why) -- their tracks are removed again rather than left empty.
    inline juce::StringArray routeAllInputsToNewTracks (te::Edit& edit)
    {
        juce::StringArray failures;
        auto& dm = edit.engine.getDeviceManager();

        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto wip = dm.getWaveInDevice (i))
            {
                wip->setMonitorMode (te::InputDevice::MonitorMode::automatic);
                wip->setEnabled (true);
            }

        edit.getTransport().ensureContextAllocated();

        int trackIndex = (int) te::getAudioTracks (edit).size();

        for (auto instance : edit.getAllInputDevices())
        {
            auto& device = instance->getInputDevice();

            // Only audio inputs that are switched on and not already routed
            // (running Auto-Route twice mustn't make a second set of tracks).
            if (device.getDeviceType() != te::InputDevice::waveDevice || ! device.isEnabled()
                 || ! instance->getTargets().isEmpty())
                continue;

            if (auto track = getOrAddAudioTrack (edit, trackIndex))
            {
                if (auto result = instance->setTarget (track->itemID, true, &edit.getUndoManager(), 0))
                {
                    instance->setRecordingEnabled (track->itemID, true);
                    ++trackIndex;
                }
                else
                {
                    // Don't leave an empty, input-less track behind (this
                    // was the "extra track" Auto-Route sometimes made).
                    failures.add (device.getName() + ": " + result.error());
                    edit.deleteTrack (track);
                }
            }
        }

        edit.restartPlayback();
        return failures;
    }
}
