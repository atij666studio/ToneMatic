#pragma once

#include <JuceHeader.h>
#include <juce_osc/juce_osc.h>

namespace te = tracktion;

// OSC control (Reaper's, Bitwig's, Ableton's via TouchOSC / Open Stage
// Control / Lemur): any OSC app or controller on the network runs the
// transport, the tracks and every ToneMatic action, and is told what changed.
// Options > OSC Control: the port ToneMatic listens on (8000), and where it
// sends feedback (an address and port, 9000). Kept on across sessions.
//
// ToneMatic listens to (tracks numbered from 1, as on screen):
//   /play  /stop  /record  /start  /loop [0|1]  /click [0|1]
//   /time <seconds>         /marker <n>          /tempo <bpm>
//   /track/<n>/volume <0..1, the fader's travel>  /track/<n>/volume/db <dB>
//   /track/<n>/pan <-1..1>  /track/<n>/mute|solo|recarm|select [0|1]
//   /master/volume <0..1>   /master/volume/db <dB>
//   /action <id>  or  /action/<id>   (any action, as Window > Actions lists them)
// A button's press (1) runs it, its release (0) doesn't; with no argument, toggles.
// Feedback: /time /beat /playing /recording /loop /tempo, and per track
// /track/<n>/name volume volume/db pan mute solo recarm -- when they change.
namespace OscControl
{
    class Controller : private juce::OSCReceiver::Listener<juce::OSCReceiver::MessageLoopCallback>,
                       private juce::Timer
    {
    public:
        Controller (te::Engine&, std::function<te::Edit*()> getEdit, std::function<void (const juce::String&)> runAction);
        ~Controller() override;

        // "" or why not.
        juce::String start (int receivePort, const juce::String& sendHost, int sendPort);
        void stop();
        bool isRunning() const   { return running; }
        int getReceivePort() const   { return receivePort; }

        // Starts as last set in Options (if it was on). (start() itself doesn't change the settings.)
        void startFromSettings();

        // One message, as if it came in (tests; message thread).
        void handle (const juce::OSCMessage&);

        // The feedback that would go out now (tests): address -> value, as text.
        juce::StringPairArray feedback;

        te::Engine& engine;
        juce::String getSendHost() const   { return sendHost; }
        int getSendPort() const            { return sendPort; }

    private:
        juce::String sendHost;
        int sendPort = 0;
        std::function<te::Edit*()> getEdit;
        std::function<void (const juce::String&)> runAction;
        juce::OSCReceiver receiver;
        juce::OSCSender sender;
        bool running = false, sending = false;
        int receivePort = 0;
        std::map<juce::String, juce::String> lastSent;

        void oscMessageReceived (const juce::OSCMessage&) override;
        void oscBundleReceived (const juce::OSCBundle&) override;
        void timerCallback() override;
        void send (const juce::String& address, const juce::OSCArgument&, const juce::String& asText);
    };

    void showDialog (Controller&);

    // --batch osc: messages sent over UDP to this computer move the transport and a fader; the feedback.
    // (Asynchronous: UDP arrives through the message loop.)
    void test (te::Edit&, std::function<void (juce::String)> done);
}
