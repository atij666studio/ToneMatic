#pragma once
// Tonematic: Dexed built against Tonematic's JUCE 8, which no longer has the
// index-based MidiInput/MidiOutput::getDevices()/openDevice(int) -- the
// same thing through device names / identifiers.
#include <JuceHeader.h>

namespace tonematic_compat
{
    inline juce::StringArray names (const juce::Array<juce::MidiDeviceInfo>& devices)
    {
        juce::StringArray result;
        for (auto& d : devices)
            result.add (d.name);
        return result;
    }

    inline juce::StringArray midiInputNames()    { return names (juce::MidiInput::getAvailableDevices()); }
    inline juce::StringArray midiOutputNames()   { return names (juce::MidiOutput::getAvailableDevices()); }

    inline std::unique_ptr<juce::MidiInput> openMidiInput (int index, juce::MidiInputCallback* cb)
    {
        auto devices = juce::MidiInput::getAvailableDevices();
        return juce::isPositiveAndBelow (index, devices.size()) ? juce::MidiInput::openDevice (devices[index].identifier, cb) : nullptr;
    }

    inline std::unique_ptr<juce::MidiOutput> openMidiOutput (int index)
    {
        auto devices = juce::MidiOutput::getAvailableDevices();
        return juce::isPositiveAndBelow (index, devices.size()) ? juce::MidiOutput::openDevice (devices[index].identifier) : nullptr;
    }
}
