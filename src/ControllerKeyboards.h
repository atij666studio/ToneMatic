#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The transport buttons on MIDI controller keyboards. A Novation Launchkey
// (Mini MK3 checked: its buttons send CCs on channel 16 even outside its DAW
// mode) drives ToneMatic directly: Play = play / stop, Record = record,
// Stop-Solo-Mute = stop, the scene button = the next Live Loops scene.
// Its keys, pads and knobs are ordinary MIDI already (play and record on
// armed tracks; knobs via MIDI Learn). Watches for the keyboard being
// plugged in later, too.
class ControllerKeyboards : private juce::Timer
{
public:
    enum class Button { play, record, stop, scene };
    std::function<void (Button)> onButton;   // message thread

    explicit ControllerKeyboards (te::Engine& e) : engine (e)
    {
        startTimer (2000);
        timerCallback();
    }

    ~ControllerKeyboards() override
    {
        stopTimer();

        for (auto& l : listeners)
            if (auto* d = dynamic_cast<te::PhysicalMidiInputDevice*> (l->device.get()))
                d->removeListener (l.get());
    }

    juce::StringArray getConnected() const
    {
        juce::StringArray names;

        for (auto& l : listeners)
            names.add (l->device->getName());

        return names;
    }

private:
    struct Listener : public te::PhysicalMidiInputDevice::Listener
    {
        std::shared_ptr<te::MidiInputDevice> device;
        std::function<void (Button)>* callback = nullptr;

        // MIDI thread.
        void handleIncomingMidiMessage (const juce::MidiMessage& m) override
        {
            if (! m.isController() || m.getChannel() != 16 || m.getControllerValue() == 0)
                return;

            std::optional<Button> button;

            switch (m.getControllerNumber())
            {
                case 115: button = Button::play;   break;
                case 117: button = Button::record; break;
                case 105: button = Button::stop;   break;
                case 104: button = Button::scene;  break;
                default:  break;
            }

            if (button)
                juce::MessageManager::callAsync ([cb = callback, b = *button] { if (cb != nullptr && *cb) (*cb) (b); });
        }
    };

    te::Engine& engine;
    std::vector<std::unique_ptr<Listener>> listeners;

    static bool isLaunchkey (const juce::String& name)
    {
        // Its keys port, not the separate DAW port ("MIDIIN2 (...)").
        return name.containsIgnoreCase ("Launchkey") && ! name.containsIgnoreCase ("MIDIIN2") && ! name.containsIgnoreCase ("DAW");
    }

    void timerCallback() override
    {
        for (auto& d : engine.getDeviceManager().getMidiInDevices())
        {
            auto* physical = dynamic_cast<te::PhysicalMidiInputDevice*> (d.get());

            if (physical == nullptr || ! isLaunchkey (d->getName()))
                continue;

            if (std::any_of (listeners.begin(), listeners.end(), [&d] (auto& l) { return l->device == d; }))
                continue;

            auto l = std::make_unique<Listener>();
            l->device = d;
            l->callback = &onButton;
            physical->addListener (l.get());
            listeners.push_back (std::move (l));
        }
    }
};
