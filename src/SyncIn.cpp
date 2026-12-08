#include "SyncIn.h"

namespace SyncIn
{
namespace
{
    constexpr const char* clockKey = "syncInClock";
    constexpr const char* mtcKey = "syncInMtc";
    constexpr const char* mmcKey = "syncInMmc";

    std::shared_ptr<te::MidiInputDevice> findInput (te::Engine& engine, const juce::String& name)
    {
        if (name.isEmpty())
            return {};

        for (auto& d : engine.getDeviceManager().getMidiInDevices())
            if (d->getName() == name)
            {
                if (! d->isEnabled())
                    d->setEnabled (true);

                return d;
            }

        return {};
    }
}

struct Follower::Listener : public te::PhysicalMidiInputDevice::Listener
{
    Listener (Follower& f, std::shared_ptr<te::MidiInputDevice> d) : follower (f), device (std::move (d))
    {
        if (auto* p = dynamic_cast<te::PhysicalMidiInputDevice*> (device.get()))
            p->addListener (this);
    }

    ~Listener() override
    {
        if (auto* p = dynamic_cast<te::PhysicalMidiInputDevice*> (device.get()))
            p->removeListener (this);
    }

    // MIDI thread.
    void handleIncomingMidiMessage (const juce::MidiMessage& m) override
    {
        follower.handle (m, m.getTimeStamp() > 0.0 ? m.getTimeStamp() : juce::Time::getMillisecondCounterHiRes() * 0.001);
    }

    Follower& follower;
    std::shared_ptr<te::MidiInputDevice> device;
};

Follower::Follower (te::Engine& e, std::function<te::Edit*()> ge) : engine (e), getEdit (std::move (ge))
{
    startTimerHz (20);
}

Follower::~Follower()
{
    stopTimer();
    listener.reset();
}

void Follower::applySettings()
{
    auto& settings = engine.getPropertyStorage().getPropertiesFile();
    const auto clockName = settings.getValue (clockKey);

    // (A different clock input starts the reading afresh; the same one -- or none -- keeps it.)
    if (clockName != appliedClock)
    {
        appliedClock = clockName;
        listener.reset();
        clockBpm = 0.0;
        averageInterval = 0.0;
        intervalCount = 0;

        if (auto d = findInput (engine, clockName))
            listener = std::make_unique<Listener> (*this, d);
    }

    auto* edit = getEdit ? getEdit() : nullptr;
    appliedTo = edit;

    if (edit == nullptr)
        return;

    auto mtc = findInput (engine, settings.getValue (mtcKey));
    edit->setCurrentMidiTimecodeSource (mtc);
    edit->enableTimecodeSync (mtc != nullptr);
    edit->setCurrentMidiMachineControlSource (findInput (engine, settings.getValue (mmcKey)));
}

void Follower::handle (const juce::MidiMessage& m, double seconds)
{
    if (m.isMidiClock())
    {
        if (lastTick > 0.0)
        {
            const double interval = seconds - lastTick;

            if (interval > 0.0015 && interval < 0.2)   // (300 down to 12.5 BPM; a gap means the clock stopped)
            {
                averageInterval = intervalCount == 0 ? interval : averageInterval * 0.92 + interval * 0.08;

                if (++intervalCount >= 12)
                    clockBpm = 60.0 / (averageInterval * 24.0);
            }
            else
            {
                intervalCount = 0;
            }
        }

        lastTick = seconds;

        if (running)
            ++ticksSinceStart;
    }
    else if (m.isMidiStart())
    {
        ticksSinceStart = 0;
        running = true;
        pendingStart = 1;
    }
    else if (m.isMidiContinue())
    {
        running = true;
        pendingContinue = 1;
    }
    else if (m.isMidiStop())
    {
        running = false;
        pendingStop = 1;
    }
    else if (m.isSongPositionPointer())
    {
        const int sixteenths = m.getSongPositionPointerMidiBeat();
        ticksSinceStart = (juce::int64) sixteenths * 6;
        pendingSpp = sixteenths;
    }
}

void Follower::timerCallback()
{
    auto* edit = getEdit ? getEdit() : nullptr;

    if (edit != appliedTo)
        applySettings();

    if (edit == nullptr)
        return;

    auto& transport = edit->getTransport();
    auto& ts = edit->tempoSequence;
    auto beatsToTime = [&ts] (double beats) { return ts.toTime (te::BeatPosition::fromBeats (beats)); };

    if (const int spp = pendingSpp.exchange (-1); spp >= 0)
        transport.setPosition (beatsToTime (spp / 4.0));

    if (pendingStart.exchange (0) != 0)
    {
        transport.setPosition (te::TimePosition());

        if (! transport.isPlaying())
            transport.play (false);
    }

    if (pendingContinue.exchange (0) != 0 && ! transport.isPlaying())
        transport.play (false);

    if (pendingStop.exchange (0) != 0 && transport.isPlaying())
        transport.stop (false, false);

    // The tempo, from the clock (a few times a second at most, and only a real change).
    const double bpm = clockBpm.load();
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;

    if (bpm > 0.0 && now - lastTempoSet > 0.25)
    {
        auto& tempo = ts.getTempoAt (transport.getPosition());

        if (std::abs (tempo.getBpm() - bpm) > 0.05)
        {
            tempo.setBpm (std::round (bpm * 100.0) / 100.0);
            lastTempoSet = now;
        }
    }

    // Kept in line with the clock's count (more than a 16th out: back where the clock is).
    if (running && transport.isPlaying() && bpm > 0.0)
    {
        const double expected = (double) ticksSinceStart.load() / 24.0;
        const double actual = ts.toBeats (transport.getPosition()).inBeats();

        if (std::abs (expected - actual) > 0.25)
            transport.setPosition (beatsToTime (expected));
    }
}

void showDialog (Follower& follower)
{
    auto& settings = follower.engine.getPropertyStorage().getPropertiesFile();
    juce::StringArray inputs { "Off" };

    for (auto& d : follower.engine.getDeviceManager().getMidiInDevices())
        if (dynamic_cast<te::PhysicalMidiInputDevice*> (d.get()) != nullptr)
            inputs.add (d->getName());

    auto* w = new juce::AlertWindow ("MIDI Sync In",
                                     "Follow another machine -- a drum machine, a sequencer, another DAW, a video deck."
                                     + juce::String (follower.getClockBpm() > 0.0 ? "\nClock coming in now: " + juce::String (follower.getClockBpm(), 1) + " BPM" : juce::String()),
                                     juce::MessageBoxIconType::NoIcon);

    auto addChoice = [&] (const juce::String& id, const juce::String& label, const char* key)
    {
        w->addComboBox (id, inputs, label);
        auto* box = w->getComboBoxComponent (id);
        const int index = inputs.indexOf (settings.getValue (key));
        box->setSelectedItemIndex (juce::jmax (0, index));
    };

    addChoice ("clock", "Follow MIDI Clock (tempo, start / stop) from", clockKey);
    addChoice ("mtc", "Chase MIDI Timecode (MTC) from", mtcKey);
    addChoice ("mmc", "Take MIDI Machine Control (MMC) from", mmcKey);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    auto* f = &follower;

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, f] (int r)
    {
        if (r != 1)
            return;

        auto& s = f->engine.getPropertyStorage().getPropertiesFile();

        for (auto [id, key] : { std::pair<const char*, const char*> { "clock", clockKey }, { "mtc", mtcKey }, { "mmc", mmcKey } })
        {
            auto* box = w->getComboBoxComponent (id);
            s.setValue (key, box->getSelectedItemIndex() > 0 ? box->getText() : juce::String());
        }

        f->applySettings();
    }), true);
}

juce::String test (te::Edit& edit)
{
    juce::String report;
    Follower follower (edit.engine, [&edit] { return &edit; });
    auto& transport = edit.getTransport();
    double t = 1000.0;

    auto ticks = [&] (int n, double bpm)
    {
        for (int i = 0; i < n; ++i)
        {
            follower.handle (juce::MidiMessage::midiClock(), t);
            t += 60.0 / (bpm * 24.0) * (1.0 + 0.02 * ((i % 3) - 1));   // (a little jitter, as USB MIDI has)
        }
    };

    report << "tempo before: " << juce::String (edit.tempoSequence.getTempoAt (te::TimePosition()).getBpm(), 2) << " BPM" << juce::newLine;

    follower.handle (juce::MidiMessage::midiStart(), t);
    ticks (96, 120.0);   // 4 beats
    follower.update();
    report << "Start + 4 beats of clock at 120: clock " << juce::String (follower.getClockBpm(), 2) << " BPM, session "
           << juce::String (edit.tempoSequence.getTempoAt (transport.getPosition()).getBpm(), 2) << " BPM, playing " << (transport.isPlaying() ? "yes" : "no") << juce::newLine;

    follower.handle (juce::MidiMessage::songPositionPointer (32), t);   // bar 3 (32 16ths)
    follower.update();
    report << "Song Position bar 3: playhead at beat " << juce::String (edit.tempoSequence.toBeats (transport.getPosition()).inBeats(), 2) << juce::newLine;

    ticks (240, 90.0);
    juce::Thread::sleep (300);   // (tempo changes are taken a few times a second)
    follower.update();
    report << "then 90: clock " << juce::String (follower.getClockBpm(), 2) << " BPM, session " << juce::String (edit.tempoSequence.getTempoAt (transport.getPosition()).getBpm(), 2)
           << " BPM" << juce::newLine;

    follower.handle (juce::MidiMessage::midiStop(), t);
    follower.update();
    report << "Stop: playing " << (transport.isPlaying() ? "yes" : "no") << juce::newLine;

    follower.handle (juce::MidiMessage::midiContinue(), t);
    follower.update();
    report << "Continue: playing " << (transport.isPlaying() ? "yes" : "no") << juce::newLine;
    transport.stop (false, false);

    // MTC / MMC: Tracktion's own; set from the settings on the session.
    report << "timecode sync on the session: " << (edit.isTimecodeSyncEnabled() ? "on" : "off (no MTC input set)") << juce::newLine;
    return report;
}
}
