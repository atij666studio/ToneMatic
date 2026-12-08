#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Logic Remote, the simple way: Options > Phone / Tablet Remote starts a
// small web server on this computer, and any phone or tablet on the same
// network opens the address it shows in its browser -- nothing to install.
// The page has the transport (play, stop, record, back to the start, loop,
// click), the counter, every track's mute / solo / record-arm and volume,
// and the markers to jump to. Off until switched on; the page reads the
// session a few times a second and every touch is sent straight back.
namespace RemoteControl
{
    class Server : private juce::Thread,
                   private juce::Timer
    {
    public:
        // getEdit: the session shown now (message thread). runAction: an
        // action id, as the menus run them.
        Server (std::function<te::Edit*()> getEdit, std::function<void (const juce::String&)> runAction);
        ~Server() override;

        // Listens on `port` (loopbackOnly: this computer alone -- for tests). "" or the error.
        juce::String start (int port, bool loopbackOnly = false);
        void stop();
        bool isRunning() const   { return listener != nullptr; }

        // What to type on the phone: http://<this computer's address>:<port>
        juce::String getAddress() const;
        int getPort() const      { return port; }

        // One request, as the server answers it (for tests): path with its query.
        juce::String handle (const juce::String& pathAndQuery, juce::String& contentType);

    private:
        std::function<te::Edit*()> getEdit;
        std::function<void (const juce::String&)> runAction;
        std::unique_ptr<juce::StreamingSocket> listener;
        int port = 0;
        bool loopback = false;
        juce::CriticalSection lock;
        juce::String snapshot { "{}" };
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);

        void run() override;
        void timerCallback() override;      // the session's state, as JSON for the page
        void serve (juce::StreamingSocket&);
        void command (const juce::StringPairArray& query);   // (message thread)
    };

    // Options > Phone / Tablet Remote: on / off, and the address to open.
    void showDialog (Server&);
}
