#include "OscControl.h"
#include "EngineHelpers.h"
#include "MarkersWindow.h"

namespace OscControl
{
namespace
{
    constexpr const char* enabledKey = "oscEnabled";
    constexpr const char* receivePortKey = "oscReceivePort";
    constexpr const char* sendHostKey = "oscSendHost";
    constexpr const char* sendPortKey = "oscSendPort";

    float numberOf (const juce::OSCArgument& a)
    {
        if (a.isFloat32()) return a.getFloat32();
        if (a.isInt32())   return (float) a.getInt32();
        if (a.isString())  return a.getString().getFloatValue();
        return 0.0f;
    }

    // A button: 1 (or no argument) presses it, 0 is its release.
    bool pressed (const juce::OSCMessage& m)   { return m.isEmpty() || numberOf (m[0]) > 0.5f; }

    // A switch: the argument sets it, none toggles it.
    bool switched (const juce::OSCMessage& m, bool now)   { return m.isEmpty() ? ! now : numberOf (m[0]) > 0.5f; }
}

Controller::Controller (te::Engine& e, std::function<te::Edit*()> ge, std::function<void (const juce::String&)> ra)
    : engine (e), getEdit (std::move (ge)), runAction (std::move (ra))
{
    receiver.addListener (this);
}

Controller::~Controller()
{
    stop();
    receiver.removeListener (this);
}

juce::String Controller::start (int port, const juce::String& host, int outPort)
{
    stop();

    if (! receiver.connect (port))
        return "Couldn't listen on port " + juce::String (port) + " (another app may be using it).";

    receivePort = port;
    running = true;
    sendHost = host.trim();
    sendPort = outPort;
    sending = sendHost.isNotEmpty() && sendPort > 0 && sender.connect (sendHost, sendPort);
    lastSent.clear();
    startTimerHz (15);
    return sending || sendHost.isEmpty() ? juce::String() : "Listening, but couldn't send to " + sendHost + ":" + juce::String (sendPort) + ".";
}

void Controller::stop()
{
    stopTimer();

    if (running)
        receiver.disconnect();

    if (sending)
        sender.disconnect();

    running = sending = false;
}

void Controller::startFromSettings()
{
    auto& settings = engine.getPropertyStorage().getPropertiesFile();

    if (settings.getBoolValue (enabledKey, false))
        (void) start (settings.getIntValue (receivePortKey, 8000), settings.getValue (sendHostKey, "127.0.0.1"), settings.getIntValue (sendPortKey, 9000));
}

void Controller::oscMessageReceived (const juce::OSCMessage& m)   { handle (m); }

void Controller::oscBundleReceived (const juce::OSCBundle& b)
{
    for (auto& e : b)
    {
        if (e.isMessage())
            handle (e.getMessage());
        else if (e.isBundle())
            oscBundleReceived (e.getBundle());
    }
}

void Controller::handle (const juce::OSCMessage& m)
{
    auto* edit = getEdit ? getEdit() : nullptr;
    const auto address = m.getAddressPattern().toString();
    auto parts = juce::StringArray::fromTokens (address.substring (1), "/", {});

    // Any action, by its id (/action "saveVersion" or /action/saveVersion).
    if (parts[0] == "action")
    {
        const auto id = parts.size() > 1 ? parts[1] : (! m.isEmpty() && m[0].isString() ? m[0].getString() : juce::String());

        if (id.isNotEmpty() && runAction && (parts.size() == 1 || pressed (m)))
            runAction (id);

        return;
    }

    if (edit == nullptr)
        return;

    auto& transport = edit->getTransport();
    const auto what = parts[0];

    if (what == "play")         { if (pressed (m) && ! transport.isPlaying()) transport.play (false); }
    else if (what == "stop")    { if (pressed (m)) transport.stop (false, false); }
    else if (what == "record")  { if (pressed (m)) AtijEngine::toggleRecording (*edit); }
    else if (what == "start")   { if (pressed (m)) transport.setPosition (te::TimePosition()); }
    else if (what == "loop")    { transport.looping = switched (m, transport.looping.get()); }
    else if (what == "click")   { edit->clickTrackEnabled = switched (m, edit->clickTrackEnabled.get()); }
    else if (what == "time" && ! m.isEmpty())   { transport.setPosition (te::TimePosition::fromSeconds (juce::jmax (0.0f, numberOf (m[0])))); }
    else if (what == "tempo" && ! m.isEmpty())
    {
        edit->tempoSequence.getTempoAt (transport.getPosition()).setBpm (juce::jlimit (20.0, 300.0, (double) numberOf (m[0])));   // (the tempo in force there)
    }
    else if (what == "marker" && ! m.isEmpty())
    {
        if (auto* marker = MarkersWindow::getSortedMarkers (*edit)[(int) numberOf (m[0]) - 1])
            transport.setPosition (marker->getPosition().getStart());
    }
    else if (what == "master" && parts[1] == "volume" && ! m.isEmpty())
    {
        if (auto vp = edit->getMasterVolumePlugin())
            vp->setVolumeDb (parts[2] == "db" ? juce::jlimit (-100.0f, 6.0f, numberOf (m[0]))
                                              : te::volumeFaderPositionToDB (juce::jlimit (0.0f, 1.0f, numberOf (m[0]))));
    }
    else if (what == "track")
    {
        auto tracks = te::getAudioTracks (*edit);
        auto* t = tracks[parts[1].getIntValue() - 1];
        const auto param = parts[2];

        if (t == nullptr)
            return;

        if (param == "volume" && ! m.isEmpty())
        {
            if (auto vp = t->getVolumePlugin())
                vp->setVolumeDb (parts[3] == "db" ? juce::jlimit (-100.0f, 6.0f, numberOf (m[0]))
                                                  : te::volumeFaderPositionToDB (juce::jlimit (0.0f, 1.0f, numberOf (m[0]))));
        }
        else if (param == "pan" && ! m.isEmpty())
        {
            if (auto vp = t->getVolumePlugin())
                vp->setPan (juce::jlimit (-1.0f, 1.0f, numberOf (m[0])));
        }
        else if (param == "mute")    { t->setMute (switched (m, t->isMuted (false))); }
        else if (param == "solo")    { t->setSolo (switched (m, t->isSolo (false))); }
        else if (param == "recarm")  { AtijEngine::setTrackArmed (*t, switched (m, AtijEngine::isTrackArmed (*t))); }
        else if (param == "select" && pressed (m))
        {
            if (auto* sm = edit->engine.getUIBehaviour().getCurrentlyFocusedSelectionManager())
                sm->selectOnly (t);
        }
    }

    timerCallback();   // (feedback at once)
}

void Controller::send (const juce::String& address, const juce::OSCArgument& value, const juce::String& asText)
{
    feedback.set (address, asText);

    if (auto it = lastSent.find (address); it != lastSent.end() && it->second == asText)
        return;

    lastSent[address] = asText;

    if (sending)
        sender.send (juce::OSCMessage (juce::OSCAddressPattern (address), value));
}

void Controller::timerCallback()
{
    auto* edit = getEdit ? getEdit() : nullptr;

    if (edit == nullptr)
        return;

    auto& transport = edit->getTransport();
    auto& ts = edit->tempoSequence;
    const auto pos = transport.getPosition();
    const auto bb = ts.toBarsAndBeats (pos);
    const auto beat = juce::String (bb.bars + 1) + "." + juce::String (bb.getWholeBeats() + 1);
    const float seconds = (float) (std::round (pos.inSeconds() * 10.0) / 10.0);

    send ("/time", seconds, juce::String (seconds, 1));
    send ("/beat", beat, beat);
    send ("/playing", transport.isPlaying() ? 1 : 0, transport.isPlaying() ? "1" : "0");
    send ("/recording", transport.isRecording() ? 1 : 0, transport.isRecording() ? "1" : "0");
    send ("/loop", transport.looping.get() ? 1 : 0, transport.looping.get() ? "1" : "0");
    send ("/tempo", (float) ts.getTempoAt (pos).getBpm(), juce::String (ts.getTempoAt (pos).getBpm(), 2));

    if (auto vp = edit->getMasterVolumePlugin())
        send ("/master/volume/db", vp->getVolumeDb(), juce::String (vp->getVolumeDb(), 1));

    auto tracks = te::getAudioTracks (*edit);

    for (int i = 0; i < tracks.size(); ++i)
    {
        auto* t = tracks[i];
        const auto base = "/track/" + juce::String (i + 1) + "/";
        send (base + "name", t->getName(), t->getName());
        send (base + "mute", t->isMuted (false) ? 1 : 0, t->isMuted (false) ? "1" : "0");
        send (base + "solo", t->isSolo (false) ? 1 : 0, t->isSolo (false) ? "1" : "0");
        const bool armed = AtijEngine::isTrackArmed (*t);
        send (base + "recarm", armed ? 1 : 0, armed ? "1" : "0");

        if (auto vp = t->getVolumePlugin())
        {
            const float db = vp->getVolumeDb();
            send (base + "volume", te::decibelsToVolumeFaderPosition (db), juce::String (te::decibelsToVolumeFaderPosition (db), 3));
            send (base + "volume/db", db, juce::String (db, 1));
            send (base + "pan", vp->getPan(), juce::String (vp->getPan(), 2));
        }
    }
}

void showDialog (Controller& c)
{
    auto& settings = c.engine.getPropertyStorage().getPropertiesFile();
    auto* w = new juce::AlertWindow ("OSC Control",
                                     "TouchOSC, Open Stage Control and other OSC apps run the transport, the tracks and any action.\n"
                                     "This computer's address: " + juce::IPAddress::getLocalAddress().toString()
                                     + (c.isRunning() ? "\nOn now, listening on port " + juce::String (c.getReceivePort()) + "." : "\nOff now."),
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("in", juce::String (settings.getIntValue (receivePortKey, 8000)), "Listen on port");
    w->addTextEditor ("host", settings.getValue (sendHostKey, "127.0.0.1"), "Send feedback to (the app's address)");
    w->addTextEditor ("out", juce::String (settings.getIntValue (sendPortKey, 9000)), "...on port");
    w->addButton ("Turn On", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Turn Off", 2);
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    auto* controller = &c;

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, controller] (int r)
    {
        if (r == 2)
        {
            controller->stop();
            controller->engine.getPropertyStorage().getPropertiesFile().setValue (enabledKey, false);
        }
        else if (r == 1)
        {
            const int in = w->getTextEditorContents ("in").getIntValue(), out = w->getTextEditorContents ("out").getIntValue();
            const auto host = w->getTextEditorContents ("host").trim();
            const auto error = controller->start (in, host, out);

            // Kept on for next time.
            auto& settings = controller->engine.getPropertyStorage().getPropertiesFile();
            settings.setValue (enabledKey, controller->isRunning());
            settings.setValue (receivePortKey, in);
            settings.setValue (sendHostKey, host);
            settings.setValue (sendPortKey, out);

            if (error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "OSC Control", error);
        }
    }), true);
}

void test (te::Edit& edit, std::function<void (juce::String)> done)
{
    // Its own feedback comes back to a listener here.
    struct Listener : juce::OSCReceiver::Listener<juce::OSCReceiver::RealtimeCallback>
    {
        juce::CriticalSection lock;
        juce::StringArray heard;
        void oscMessageReceived (const juce::OSCMessage& m) override   { const juce::ScopedLock sl (lock); heard.add (m.getAddressPattern().toString()); }
    };

    struct State
    {
        State (te::Edit& e) : edit (e), controller (e.engine, [&e] { return &e; }, [this] (const juce::String& id) { ran.add (id); }) {}

        te::Edit& edit;
        juce::StringArray ran;
        Controller controller;
        Listener listener;
        juce::OSCReceiver feedbackIn;
        juce::OSCSender out;
        juce::String report;
        bool listening = false;
    };

    auto s = std::make_shared<State> (edit);
    s->feedbackIn.addListener (&s->listener);
    s->listening = s->feedbackIn.connect (39051);
    const auto error = s->controller.start (39050, "127.0.0.1", 39051);
    s->report << "start: " << (error.isEmpty() ? juce::String ("listening on 39050, feedback to 39051") : error) << juce::newLine;

    s->out.connect ("127.0.0.1", 39050);
    s->out.send ("/time", 12.5f);
    s->out.send ("/track/1/volume/db", -12.0f);
    s->out.send ("/track/1/mute", 1);
    s->out.send ("/loop", 1);
    s->out.send ("/action", juce::String ("saveVersion"));
    s->out.send ("/action/tapTempo", 0);   // (a release: not run)

    // (UDP: the messages arrive through the message loop.)
    juce::Timer::callAfterDelay (1000, [s, done]
    {
        auto& edit = s->edit;
        auto& transport = edit.getTransport();
        auto* first = te::getAudioTracks (edit)[0];
        auto& report = s->report;
        auto& c = s->controller;

        report << "over UDP: playhead " << juce::String (transport.getPosition().inSeconds(), 2) << " s; " << first->getName() << " "
               << juce::String (first->getVolumePlugin()->getVolumeDb(), 1) << " dB, muted " << (first->isMuted (false) ? "yes" : "no")
               << "; loop " << (transport.looping.get() ? "on" : "off") << "; actions run: " << s->ran.joinIntoString (", ") << juce::newLine;

        // Directly: the fader's travel, pan, a toggle, a marker and a track that aren't there.
        c.handle (juce::OSCMessage ("/track/1/volume", 0.5f));
        c.handle (juce::OSCMessage ("/track/1/pan", -0.5f));
        c.handle (juce::OSCMessage ("/track/1/mute"));
        c.handle (juce::OSCMessage ("/marker", 99));
        c.handle (juce::OSCMessage ("/track/99/mute", 1));
        report << "fader at half travel: " << juce::String (first->getVolumePlugin()->getVolumeDb(), 1) << " dB, pan " << juce::String (first->getVolumePlugin()->getPan(), 2)
               << ", mute toggled to " << (first->isMuted (false) ? "on" : "off") << juce::newLine;
        report << "feedback: /time " << c.feedback["/time"] << ", /loop " << c.feedback["/loop"] << ", /track/1/name " << c.feedback["/track/1/name"]
               << ", /track/1/volume/db " << c.feedback["/track/1/volume/db"] << "; " << c.feedback.size() << " addresses" << juce::newLine;

        juce::Timer::callAfterDelay (500, [s, done]
        {
            {
                const juce::ScopedLock sl (s->listener.lock);
                s->report << "the feedback listener (" << (s->listening ? "on 39051" : "couldn't listen") << ") heard " << s->listener.heard.size()
                          << " messages, e.g. " << s->listener.heard.joinIntoString (" ").substring (0, 140) << juce::newLine;
            }

            s->controller.stop();
            s->feedbackIn.removeListener (&s->listener);
            s->feedbackIn.disconnect();
            done (s->report);
        });
    });
}
}
