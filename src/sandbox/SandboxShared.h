#pragma once

#include <JuceHeader.h>

// Shared between ToneMatic and TonematicPluginHost (the separate process a
// "Safe Mode" plugin runs in, so a crash or hang in it can't take ToneMatic
// down). Commands (load, prepare, state, editor) go over JUCE's child-process
// pipe as ValueTrees; audio goes through shared memory, one block at a time:
// ToneMatic fills in the input, signals "request", and waits for "done".
namespace Sandbox
{
    constexpr const char* workerId = "tonematic-plugin-host";
    constexpr int maxChannels = 16, maxBlock = 4096, maxMidi = 2048, maxParams = 4096;

    struct MidiEvent
    {
        juce::int32 sample;
        juce::int32 size;          // 1..3 (longer messages aren't passed)
        juce::uint8 bytes[4];
    };

    struct Layout
    {
        juce::int32 numSamples, numIn, numOut, numMidi;

        // ToneMatic -> plugin: a parameter's value and a counter bumped on each change.
        float paramIn[maxParams];
        juce::uint32 paramInSeq[maxParams];

        // Plugin -> ToneMatic: changes made in the plugin's own window.
        float paramOut[maxParams];
        juce::uint32 paramOutSeq[maxParams];

        MidiEvent midi[maxMidi];
        float audio[maxChannels][maxBlock];
    };

    // The shared block and its two events (Windows: a named file mapping and
    // named auto-reset events, "Local\TonematicSB_<name>_...").
    class Channel
    {
    public:
        Channel();
        ~Channel();

        bool create (const juce::String& name);   // ToneMatic
        bool open (const juce::String& name);     // the host
        Layout* get() const noexcept               { return layout; }

        void signalRequest();
        bool waitRequest (int ms);
        void signalDone();
        bool waitDone (int ms);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
        Layout* layout = nullptr;
    };

    // Commands and replies: a ValueTree with "cmd" (or "reply") and "id".
    inline juce::MemoryBlock pack (const juce::ValueTree& v)
    {
        juce::MemoryOutputStream out;
        v.writeToStream (out);
        return out.getMemoryBlock();
    }

    inline juce::ValueTree unpack (const juce::MemoryBlock& mb)
    {
        return juce::ValueTree::readFromData (mb.getData(), mb.getSize());
    }
}
