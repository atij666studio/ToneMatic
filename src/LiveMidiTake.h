#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The notes of a MIDI recording as they're played, for drawing the take as
// it forms (Tracktion keeps a MIDI recording to itself until Stop). Listens
// to every MIDI input's key state while the transport records; each note is
// stamped with the time it arrived, which the timeline turns into a position
// back from the playhead.
class LiveMidiTake : private juce::MidiKeyboardStateListener
{
public:
    struct Note
    {
        const te::InputDevice* device;   // the MIDI input it came from
        int number;
        float velocity;
        double onMs, offMs;       // Time::getMillisecondCounterHiRes; offMs < 0 while held
    };

    static LiveMidiTake& get()
    {
        static LiveMidiTake instance;
        return instance;
    }

    // Recording started: listen to the engine's MIDI inputs, from no notes.
    void begin (te::Engine& engine)
    {
        end();
        std::vector<std::shared_ptr<te::MidiInputDevice>> found;
        auto& dm = engine.getDeviceManager();

        for (int i = 0; i < dm.getNumMidiInDevices(); ++i)
            if (auto device = dm.getMidiInDevice (i))
                found.push_back (device);

        {
            const juce::ScopedLock sl (lock);
            notes.clear();
            devices = found;
        }

        // (Outside the lock: a key state calls its listeners holding its own.)
        for (auto& d : found)
            d->keyboardState.addListener (this);
    }

    // Recording stopped (the take is a real clip now).
    void end()
    {
        std::vector<std::shared_ptr<te::MidiInputDevice>> old;

        {
            const juce::ScopedLock sl (lock);
            old.swap (devices);
        }

        for (auto& d : old)
            d->keyboardState.removeListener (this);

        const juce::ScopedLock sl (lock);
        notes.clear();
    }

    // The notes from one input device, copied.
    std::vector<Note> notesFrom (const te::InputDevice& device) const
    {
        std::vector<Note> result;
        const juce::ScopedLock sl (lock);

        for (auto& n : notes)
            if (n.device == &device)
                result.push_back (n);

        return result;
    }

private:
    juce::CriticalSection lock;
    std::vector<Note> notes;
    std::vector<std::shared_ptr<te::MidiInputDevice>> devices;

    const te::InputDevice* deviceOf (juce::MidiKeyboardState* state) const   // (called holding the lock)
    {
        for (auto& d : devices)
            if (&d->keyboardState == state)
                return d.get();

        return nullptr;
    }

    // (MIDI thread)
    void handleNoteOn (juce::MidiKeyboardState* state, int, int number, float velocity) override
    {
        const juce::ScopedLock sl (lock);
        notes.push_back ({ deviceOf (state), number, velocity, juce::Time::getMillisecondCounterHiRes(), -1.0 });
    }

    void handleNoteOff (juce::MidiKeyboardState* state, int, int number, float) override
    {
        const juce::ScopedLock sl (lock);
        const auto* device = deviceOf (state);

        for (auto it = notes.rbegin(); it != notes.rend(); ++it)
            if (it->device == device && it->number == number && it->offMs < 0.0)
            {
                it->offMs = juce::Time::getMillisecondCounterHiRes();
                break;
            }
    }
};
