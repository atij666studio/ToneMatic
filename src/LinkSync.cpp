#include "LinkSync.h"

namespace LinkSync
{
namespace
{
    constexpr const char* enabledKey = "abletonLinkEnabled";
    constexpr const char* startStopKey = "abletonLinkStartStop";
    constexpr double quantum = 4.0;   // a bar of 4/4
}

Controller::Controller (te::Engine& e, std::function<te::Edit*()> ge) : session (120.0), engine (e), getEdit (std::move (ge))
{
    auto& settings = engine.getPropertyStorage().getPropertiesFile();
    startStopSync = settings.getBoolValue (startStopKey, true);
    session.enableStartStopSync (startStopSync);

    if (settings.getBoolValue (enabledKey, false))
        setEnabled (true);
}

Controller::~Controller()
{
    stopTimer();
    session.enable (false);
}

void Controller::setEnabled (bool on)
{
    engine.getPropertyStorage().getPropertiesFile().setValue (enabledKey, on);

    if (on == session.isEnabled())
        return;

    if (on)
    {
        // Alone, ToneMatic's tempo starts the session; joining others, theirs wins (the first update takes it).
        if (auto* edit = getEdit ? getEdit() : nullptr)
            session.setTempo (edit->tempoSequence.getTempoAt (edit->getTransport().getPosition()).getBpm());

        lastTempo = 0.0;
        session.enable (true);
        startTimerHz (30);
    }
    else
    {
        stopTimer();
        session.enable (false);
    }
}

void Controller::setStartStopSync (bool on)
{
    startStopSync = on;
    session.enableStartStopSync (on);
    engine.getPropertyStorage().getPropertiesFile().setValue (startStopKey, on);
}

juce::String Controller::describe() const
{
    if (! session.isEnabled())
        return "Link off";

    const auto n = session.peers();
    return "Link: " + (n == 0 ? juce::String ("no other apps yet") : juce::String ((int) n) + (n == 1 ? " other app" : " other apps"))
           + ", " + juce::String (session.tempo(), 1) + " BPM";
}

void Controller::timerCallback()
{
    auto* edit = getEdit ? getEdit() : nullptr;

    if (edit == nullptr || ! session.isEnabled())
        return;

    auto& transport = edit->getTransport();
    auto& ts = edit->tempoSequence;
    auto& tempo = ts.getTempoAt (transport.getPosition());
    const double editBpm = tempo.getBpm(), linkBpm = session.tempo();

    // The tempo: whoever changed it last leads.
    if (lastTempo <= 0.0)
    {
        if (session.peers() > 0 && std::abs (linkBpm - editBpm) > 0.005)
            tempo.setBpm (linkBpm);

        lastTempo = tempo.getBpm();
    }
    else if (std::abs (editBpm - lastTempo) > 0.005)
    {
        session.setTempo (editBpm);   // (changed here)
        lastTempo = editBpm;
    }
    else if (std::abs (linkBpm - editBpm) > 0.005)
    {
        tempo.setBpm (linkBpm);       // (changed in another app)
        lastTempo = linkBpm;
    }

    auto beatsNow = [&] { return ts.toBeats (transport.getPosition()).inBeats(); };

    // Start / stop.
    if (startStopSync)
    {
        const bool linkPlaying = session.isPlaying(), playing = transport.isPlaying();

        if (linkPlaying != linkWasPlaying)
        {
            if (linkPlaying && ! playing)
            {
                // In on the shared bar: from this bar's start, as far in as the others are.
                const double barStart = std::floor (beatsNow() / quantum) * quantum;
                transport.setPosition (ts.toTime (te::BeatPosition::fromBeats (barStart + session.phase (quantum))));
                transport.play (false);
            }
            else if (! linkPlaying && playing)
            {
                transport.stop (false, false);
            }
        }
        else if (playing != wasPlaying)
        {
            session.setPlaying (playing);
        }

        wasPlaying = transport.isPlaying();
        linkWasPlaying = session.isPlaying();
    }

    // On the shared beat (more than ~1/30 of a beat out: put back, at most once a second).
    static double lastNudge = 0.0;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;

    if (transport.isPlaying() && session.peers() > 0 && now - lastNudge > 1.0)
    {
        const double beats = beatsNow();
        double diff = session.phase (quantum) - std::fmod (beats, quantum);

        if (diff > quantum / 2.0)   diff -= quantum;
        if (diff < -quantum / 2.0)  diff += quantum;

        if (std::abs (diff) > 0.03)
        {
            transport.setPosition (ts.toTime (te::BeatPosition::fromBeats (juce::jmax (0.0, beats + diff))));
            lastNudge = now;
        }
    }
}

void showMenu (Controller& c, juce::Component* target)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (c.describe());
    menu.addItem ("Ableton Link", true, c.isEnabled(), [&c] { c.setEnabled (! c.isEnabled()); });
    menu.addItem ("Start / Stop Sync (play in one app starts them all)", c.isEnabled(), c.isStartStopSync(), [&c] { c.setStartStopSync (! c.isStartStopSync()); });
    menu.showMenuAsync (target != nullptr ? juce::PopupMenu::Options().withTargetComponent (target) : juce::PopupMenu::Options());
}

juce::String test (te::Edit& edit)
{
    juce::String report;
    auto& settings = edit.engine.getPropertyStorage().getPropertiesFile();
    const bool wasOn = settings.getBoolValue (enabledKey, false);

    Controller ours (edit.engine, [&edit] { return &edit; });
    LinkSession other (97.0);   // another app on the network (here, in this one)
    ours.setEnabled (true);
    other.enable (true);

    // Link sessions find each other over the network (here, this computer's own).
    for (int i = 0; i < 100 && (ours.peers() == 0 || other.peers() == 0); ++i)
        juce::Thread::sleep (50);

    report << "found each other: ours sees " << (int) ours.peers() << ", the other app " << (int) other.peers() << juce::newLine;

    ours.update();
    juce::Thread::sleep (200);
    ours.update();
    auto bpm = [&] { return edit.tempoSequence.getTempoAt (edit.getTransport().getPosition()).getBpm(); };
    report << "joined: session " << juce::String (bpm(), 2) << " BPM, link " << juce::String (ours.session.tempo(), 2) << ", the other app " << juce::String (other.tempo(), 2) << juce::newLine;

    other.setTempo (128.0);

    for (int i = 0; i < 40 && std::abs (bpm() - 128.0) > 0.01; ++i)
    {
        juce::Thread::sleep (50);
        ours.update();
    }

    report << "the other app to 128: session " << juce::String (bpm(), 2) << " BPM" << juce::newLine;

    edit.tempoSequence.getTempoAt (edit.getTransport().getPosition()).setBpm (100.0);
    ours.update();

    for (int i = 0; i < 40 && std::abs (other.tempo() - 100.0) > 0.01; ++i)
        juce::Thread::sleep (50);

    report << "the session to 100: the other app " << juce::String (other.tempo(), 2) << " BPM; " << ours.describe() << juce::newLine;

    other.enable (false);
    ours.setEnabled (false);
    settings.setValue (enabledKey, wasOn);
    return report;
}
}
