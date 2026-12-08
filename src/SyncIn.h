#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Following another machine (every DAW's sync in: a drum machine, a hardware
// sequencer, another DAW, a video deck). Options > MIDI Sync In:
//  - MIDI Clock from an input: ToneMatic's tempo follows the clock (24
//    ticks a beat, averaged), Start / Continue / Stop run the transport,
//    Song Position Pointer moves it; the playhead is nudged back into line
//    if it drifts more than a 16th from the clock's count.
//  - MIDI Timecode (MTC) from an input: the transport chases it (Tracktion's
//    own reader, with the session's timecode start as the offset).
//  - MMC from an input: play / stop / record / locate from the other machine.
// Kept across sessions and applied to every session opened.
namespace SyncIn
{
    class Follower : private juce::Timer
    {
    public:
        Follower (te::Engine&, std::function<te::Edit*()> getEdit);
        ~Follower() override;

        // As set in Options (on start, and when the session changes).
        void applySettings();

        // A MIDI message as it comes in (any thread); `seconds` its arrival time.
        void handle (const juce::MidiMessage&, double seconds);

        double getClockBpm() const   { return clockBpm.load(); }   // 0: no clock coming in
        te::Engine& engine;

        // (Tests: what the message thread would do now.)
        void update()   { timerCallback(); }

    private:
        struct Listener;
        std::function<te::Edit*()> getEdit;
        std::unique_ptr<Listener> listener;
        te::Edit* appliedTo = nullptr;
        juce::String appliedClock;

        std::atomic<double> clockBpm { 0.0 };
        std::atomic<int> pendingStart { 0 }, pendingContinue { 0 }, pendingStop { 0 }, pendingSpp { -1 };
        std::atomic<juce::int64> ticksSinceStart { 0 };
        std::atomic<bool> running { false };
        double lastTick = 0.0, averageInterval = 0.0;
        int intervalCount = 0;
        double lastTempoSet = 0.0;

        void timerCallback() override;
    };

    void showDialog (Follower&);

    // --batch sync-in: clock at 120 then 90 BPM with Start, Song Position, Stop, fed in.
    juce::String test (te::Edit&);
}
