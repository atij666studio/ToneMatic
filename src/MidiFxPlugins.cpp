#include "MidiFxPlugins.h"
#include "ui/HardwareStyle.h"
#include "ParamKnob.h"
#include "TrackStacks.h"

const char* ArpeggiatorPlugin::xmlTypeName = "tonematicArpeggiator";
const char* CrashTestPlugin::xmlTypeName = "tonematicCrashTest";
const char* RealTimePropsPlugin::xmlTypeName = "tonematicRealTimeProps";

namespace
{
    const juce::Colour arpAccent (0xff8f7ae0);

    // Step lengths in beats, matching rateNames().
    constexpr double rateBeats[] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
}

const juce::StringArray& ArpeggiatorPlugin::modeNames()
{
    static const juce::StringArray names { "Up", "Down", "Up / Down", "Random", "As Played", "Chord" };
    return names;
}

const juce::StringArray& ArpeggiatorPlugin::rateNames()
{
    static const juce::StringArray names { "1/4", "1/8", "1/8 T", "1/16", "1/16 T", "1/32" };
    return names;
}

ArpeggiatorPlugin::ArpeggiatorPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto make = [this] (const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range, float def,
                        std::function<juce::String (float)> text)
    {
        auto* value = values.add (new juce::CachedValue<float>());
        value->referTo (state, id, getUndoManager(), def);
        auto p = addParam (id, name, range, std::move (text), [] (const juce::String& s) { return s.getFloatValue(); });
        p->attachToCurrentValue (*value);
        return p;
    };

    mode     = make ("mode", "Mode", { 0.0f, (float) modeNames().size() - 1, 1.0f }, 0.0f,
                     [] (float v) { return modeNames()[juce::jlimit (0, modeNames().size() - 1, juce::roundToInt (v))]; });
    rate     = make ("rate", "Rate", { 0.0f, (float) rateNames().size() - 1, 1.0f }, 3.0f,
                     [] (float v) { return rateNames()[juce::jlimit (0, rateNames().size() - 1, juce::roundToInt (v))]; });
    octaves  = make ("octaves", "Octaves", { 1.0f, 4.0f, 1.0f }, 1.0f, [] (float v) { return juce::String (juce::roundToInt (v)); });
    gate     = make ("gate", "Gate", { 5.0f, 100.0f }, 80.0f, [] (float v) { return juce::String (juce::roundToInt (v)) + "%"; });
    swing    = make ("swing", "Swing", { 0.0f, 60.0f }, 0.0f, [] (float v) { return juce::String (juce::roundToInt (v)) + "%"; });
    velocity = make ("velocity", "Velocity", { 0.0f, 127.0f, 1.0f }, 0.0f,
                     [] (float v) { return v < 0.5f ? juce::String ("As played") : juce::String (juce::roundToInt (v)); });
    latch    = make ("latch", "Latch", { 0.0f, 1.0f, 1.0f }, 0.0f, [] (float v) { return v >= 0.5f ? juce::String ("On") : juce::String ("Off"); });
}

ArpeggiatorPlugin::~ArpeggiatorPlugin()
{
    notifyListenersOfDeletion();

    for (auto* p : getAutomatableParameters())
        p->detachFromCurrentValue();
}

void ArpeggiatorPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (auto* p : getAutomatableParameters())
        if (v.hasProperty (p->paramID))
            p->setParameter ((float) v[p->paramID], juce::dontSendNotification);
}

void ArpeggiatorPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    held.reserve (128);
    sounding.reserve (128);
    out.reserve (512);
    reset();
}

void ArpeggiatorPlugin::reset()
{
    held.clear();
    sounding.clear();
    keysDown = 0;
    offBeat = -1.0;
    step = 0;
}

std::vector<int> ArpeggiatorPlugin::pattern() const
{
    const int mo = juce::roundToInt (mode->getCurrentValue());
    std::vector<int> base (held);

    if (mo != 4)   // all but As Played go low to high
        std::sort (base.begin(), base.end());

    std::vector<int> notes;
    const int octs = juce::jlimit (1, 4, juce::roundToInt (octaves->getCurrentValue()));

    for (int o = 0; o < octs; ++o)
        for (auto n : base)
            if (n + 12 * o <= 127)
                notes.push_back (n + 12 * o);

    if (mo == 1)
        std::reverse (notes.begin(), notes.end());

    if (mo == 2 && notes.size() > 2)   // up, then back down without repeating the ends
        for (int i = (int) notes.size() - 2; i > 0; --i)
            notes.push_back (notes[(size_t) i]);

    return notes;
}

void ArpeggiatorPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.bufferForMidiMessages == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& midi = *fc.bufferForMidiMessages;
    out.clear();

    const double blockSeconds = fc.bufferNumSamples / sampleRate;
    auto& ts = edit.tempoSequence;

    // The beats this block covers: the session's while playing, a free clock otherwise.
    double b0, b1;

    if (fc.isPlaying)
    {
        b0 = ts.toBeats (fc.editTime.getStart()).inBeats();
        b1 = ts.toBeats (fc.editTime.getEnd()).inBeats();

        if (! wasPlaying)
            offBeat = sounding.empty() ? -1.0 : b0;   // the clock jumped
    }
    else
    {
        const double bpm = ts.getTempoAt (fc.editTime.getStart()).getBpm();
        b0 = freeBeat;
        b1 = freeBeat + blockSeconds * bpm / 60.0;
        freeBeat = b1;

        if (wasPlaying)
            offBeat = sounding.empty() ? -1.0 : b0;
    }

    wasPlaying = fc.isPlaying;
    const double span = juce::jmax (1.0e-9, b1 - b0);
    auto timeOf = [&] (double beat) { return juce::jlimit (0.0, blockSeconds, (beat - b0) / span * blockSeconds); };
    auto allOff = [this] (double t)
    {
        for (auto n : sounding)
            out.addMidiMessage (juce::MidiMessage::noteOff (1, n), t, {});

        sounding.clear();
        offBeat = -1.0;
    };

    // The keys: notes are taken in (the arp plays them), everything else passes on.
    const bool latched = latch->getCurrentValue() >= 0.5f;

    if (midi.isAllNotesOff)
    {
        allOff (0.0);
        held.clear();
        keysDown = 0;
    }

    for (auto& m : midi)
    {
        if (m.isNoteOn())
        {
            if (latched && keysDown == 0)
                held.clear();   // a new chord replaces the latched one

            ++keysDown;
            const int n = m.getNoteNumber();
            heldVelocity[n] = m.getVelocity();

            if (std::find (held.begin(), held.end(), n) == held.end())
                held.push_back (n);

            if (held.size() == 1)
                step = 0;
        }
        else if (m.isNoteOff())
        {
            keysDown = juce::jmax (0, keysDown - 1);

            if (! latched)
                held.erase (std::remove (held.begin(), held.end(), m.getNoteNumber()), held.end());
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            allOff (m.getTimeStamp());
            held.clear();
            keysDown = 0;
            out.add (m);
        }
        else
        {
            out.add (m);
        }
    }

    // A note's gate ending inside this block.
    if (offBeat >= 0.0 && offBeat < b1)
        allOff (timeOf (offBeat));

    // The steps that fall in this block.
    const double stepBeats = rateBeats[juce::jlimit (0, (int) std::size (rateBeats) - 1, juce::roundToInt (rate->getCurrentValue()))];
    const double swingBeats = stepBeats * swing->getCurrentValue() / 100.0 * 0.5;

    for (auto k = (long long) std::ceil (b0 / stepBeats - 1.0e-9); ; ++k)
    {
        const double beat = (double) k * stepBeats + ((k & 1) != 0 ? swingBeats : 0.0);

        if (beat >= b1)
            break;

        if (beat < b0)
            continue;

        if (held.empty())
        {
            if (! sounding.empty())
                allOff (timeOf (beat));

            continue;
        }

        const double t = timeOf (beat);
        allOff (t);

        const auto notes = pattern();
        const int mo = juce::roundToInt (mode->getCurrentValue());
        const int fixedVel = juce::roundToInt (velocity->getCurrentValue());

        auto play = [&] (int n)
        {
            // Fixed, or the velocity the key (an octave or more below, for the upper octaves) was played with.
            int v = fixedVel;

            for (int b = n; v <= 0 && b >= 0; b -= 12)
                if (std::find (held.begin(), held.end(), b) != held.end())
                    v = heldVelocity[b];

            if (v <= 0) v = 100;
            out.addMidiMessage (juce::MidiMessage::noteOn (1, n, (juce::uint8) juce::jlimit (1, 127, v)), t, {});
            sounding.push_back (n);
        };

        if (mo == 5)
        {
            for (auto n : held)
                play (n);
        }
        else if (! notes.empty())
        {
            const int index = mo == 3 ? random.nextInt ((int) notes.size()) : (int) (step % (long long) notes.size());
            play (notes[(size_t) index]);
        }

        ++step;
        offBeat = beat + stepBeats * gate->getCurrentValue() / 100.0;

        if (offBeat < b1)
            allOff (timeOf (offBeat));
    }

    out.sortByTimestamp();
    midi.swapWith (out);
}

//==============================================================================
namespace
{
    class ArpEditor : public te::Plugin::EditorComponent,
                      private juce::Timer
    {
    public:
        explicit ArpEditor (ArpeggiatorPlugin& p) : plugin (p)
        {
            for (auto [box, names, param] : { std::tuple { &modeBox, &ArpeggiatorPlugin::modeNames(), plugin.mode.get() },
                                              std::tuple { &rateBox, &ArpeggiatorPlugin::rateNames(), plugin.rate.get() } })
            {
                box->addItemList (*names, 1);
                box->onChange = [box, param] { param->setParameter ((float) box->getSelectedItemIndex(), juce::sendNotification); };
                addAndMakeVisible (box);
            }

            for (auto* l : { &modeLabel, &rateLabel })
            {
                l->setColour (juce::Label::textColourId, PT::textSecondary);
                addAndMakeVisible (l);
            }

            for (auto [param, label] : { std::pair { plugin.octaves.get(), "OCTAVES" }, std::pair { plugin.gate.get(), "GATE" },
                                         std::pair { plugin.swing.get(), "SWING" }, std::pair { plugin.velocity.get(), "VELOCITY" } })
                addAndMakeVisible (knobs.add (new ParamKnob (*param, label, arpAccent)));

            latchButton.setClickingTogglesState (true);
            latchButton.setColour (juce::TextButton::buttonOnColourId, arpAccent.darker (0.3f));
            latchButton.setTooltip ("Keep playing the last chord after the keys are let go");
            latchButton.onClick = [this] { plugin.latch->setParameter (latchButton.getToggleState() ? 1.0f : 0.0f, juce::sendNotification); };
            addAndMakeVisible (latchButton);

            setSize (540, 252);
            for (auto* l : { &modeLabel, &rateLabel })
                l->setColour (juce::Label::textColourId, juce::Colour (0xffd9dce0));
            HardwareStyle::styleButton (latchButton, arpAccent);
            sync();
            startTimerHz (10);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawPanel (g, getLocalBounds(), "Arpeggiator", "ToneMatic  /  MIDI FX", arpAccent,
                                      "Hold a chord: its notes play one after another, in time with the session. Put it before the instrument.");
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 12).withTrimmedTop (60);
            auto row = r.removeFromTop (26);
            modeLabel.setBounds (row.removeFromLeft (44));
            modeBox.setBounds (row.removeFromLeft (130));
            row.removeFromLeft (16);
            rateLabel.setBounds (row.removeFromLeft (40));
            rateBox.setBounds (row.removeFromLeft (90));
            latchButton.setBounds (row.removeFromRight (90));
            r.removeFromTop (12);
            const int w = r.getWidth() / knobs.size();
            for (auto* k : knobs)
                k->setBounds (r.removeFromLeft (w).reduced (4, 0));
        }

    private:
        ArpeggiatorPlugin& plugin;
        juce::ComboBox modeBox, rateBox;
        juce::Label modeLabel { {}, "Mode" }, rateLabel { {}, "Rate" };
        juce::OwnedArray<ParamKnob> knobs;
        juce::TextButton latchButton { "Latch" };

        void sync()
        {
            modeBox.setSelectedItemIndex (juce::roundToInt (plugin.mode->getCurrentValue()), juce::dontSendNotification);
            rateBox.setSelectedItemIndex (juce::roundToInt (plugin.rate->getCurrentValue()), juce::dontSendNotification);
            latchButton.setToggleState (plugin.latch->getCurrentValue() >= 0.5f, juce::dontSendNotification);
        }

        void timerCallback() override
        {
            sync();
            for (auto* k : knobs)
                k->refresh();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> ArpeggiatorPlugin::createEditor()
{
    return std::make_unique<ArpEditor> (*this);
}

//==============================================================================
int insertIndexForPlugin (te::Track& track, te::Plugin& plugin)
{
    auto& list = track.pluginList;

    if (dynamic_cast<ArpeggiatorPlugin*> (&plugin) != nullptr || dynamic_cast<RealTimePropsPlugin*> (&plugin) != nullptr
         || plugin.getPluginType() == "tonematicChordTrigger"   // (ChordTools::TriggerPlugin)
         || plugin.getPluginType() == "tonematicMicrotuner")    // (Microtuning::Plugin)
        for (int i = 0; i < list.size(); ++i)
            if (list[i]->isSynth())
                return i;

    const int fader = list.indexOf (TrackStacks::getVolumePlugin (track));
    return fader >= 0 ? fader : list.size();
}

//==============================================================================
RealTimePropsPlugin::RealTimePropsPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto make = [this] (const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range, float def,
                        std::function<juce::String (float)> text)
    {
        auto* value = values.add (new juce::CachedValue<float>());
        value->referTo (state, id, getUndoManager(), def);
        auto p = addParam (id, name, range, std::move (text), [] (const juce::String& s) { return s.getFloatValue(); });
        p->attachToCurrentValue (*value);
        return p;
    };

    transpose      = make ("transpose", "Transpose", { -24.0f, 24.0f, 1.0f }, 0.0f,
                           [] (float v) { auto n = juce::roundToInt (v); return (n > 0 ? "+" : "") + juce::String (n) + " st"; });
    velocityScale  = make ("velScale", "Velocity Scale", { 25.0f, 200.0f, 1.0f }, 100.0f,
                           [] (float v) { return juce::String (juce::roundToInt (v)) + "%"; });
    velocityOffset = make ("velOffset", "Velocity Offset", { -64.0f, 64.0f, 1.0f }, 0.0f,
                           [] (float v) { auto n = juce::roundToInt (v); return (n > 0 ? "+" : "") + juce::String (n); });
    delay          = make ("delay", "Delay", { 0.0f, 250.0f, 1.0f }, 0.0f,
                           [] (float v) { return juce::String (juce::roundToInt (v)) + " ms"; });
    playing.fill (-1);
}

RealTimePropsPlugin::~RealTimePropsPlugin()
{
    notifyListenersOfDeletion();

    for (auto* p : getAutomatableParameters())
        p->detachFromCurrentValue();
}

void RealTimePropsPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (auto* p : getAutomatableParameters())
        if (v.hasProperty (p->paramID))
            p->setParameter ((float) v[p->paramID], juce::dontSendNotification);
}

void RealTimePropsPlugin::initialise (const te::PluginInitialisationInfo&)
{
    pending.reserve (256);
    waiting.reserve (256);
    out.reserve (512);
    reset();
}

void RealTimePropsPlugin::reset()
{
    pending.clear();
    playing.fill (-1);
}

void RealTimePropsPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.bufferForMidiMessages != nullptr && fc.bufferNumSamples > 0)
        process (*fc.bufferForMidiMessages, fc.bufferNumSamples / juce::jmax (1.0, sampleRate));
}

void RealTimePropsPlugin::process (te::MidiMessageArray& midi, double blockSeconds)
{
    out.clear();

    // Stopped / located: whatever was waiting goes (its note-offs now), nothing hangs.
    if (midi.isAllNotesOff)
    {
        for (auto& m : pending)
            if (m.isNoteOff())
                out.addMidiMessage (m, 0.0, {});

        pending.clear();
        playing.fill (-1);
    }

    auto emit = [this, blockSeconds] (juce::MidiMessage m, double t)
    {
        if (t < blockSeconds)
        {
            out.addMidiMessage (m, juce::jmax (0.0, t), {});
        }
        else
        {
            m.setTimeStamp (t - blockSeconds);
            pending.push_back (m);
        }
    };

    // What was delayed into this block. (Swapped, not moved: a move would
    // leave `pending` with no capacity, and refilling it allocates on the audio thread.)
    waiting.clear();
    waiting.swap (pending);

    for (auto& m : waiting)
        emit (m, m.getTimeStamp());

    const int shift = juce::roundToInt (transpose->getCurrentValue());
    const float scale = velocityScale->getCurrentValue() / 100.0f;
    const int offset = juce::roundToInt (velocityOffset->getCurrentValue());
    const double wait = delay->getCurrentValue() / 1000.0;

    for (auto& m : midi)
    {
        juce::MidiMessage msg (m);
        const int ch = juce::jlimit (1, 16, m.getChannel());
        const double t = m.getTimeStamp() + wait;

        if (m.isNoteOn())
        {
            const int key = (ch - 1) * 128 + m.getNoteNumber(), note = m.getNoteNumber() + shift;

            if (note < 0 || note > 127)
                continue;

            playing[(size_t) key] = note;
            const int vel = juce::jlimit (1, 127, juce::roundToInt (m.getVelocity() * scale) + offset);
            msg = juce::MidiMessage::noteOn (ch, note, (juce::uint8) vel);
        }
        else if (m.isNoteOff())
        {
            const int key = (ch - 1) * 128 + m.getNoteNumber();
            const int note = playing[(size_t) key] >= 0 ? playing[(size_t) key] : m.getNoteNumber() + shift;
            playing[(size_t) key] = -1;

            if (note < 0 || note > 127)
                continue;

            msg = juce::MidiMessage::noteOff (ch, note, m.getVelocity());
        }

        emit (msg, t);
    }

    out.sortByTimestamp();
    midi.swapWith (out);
    midi.isAllNotesOff = out.isAllNotesOff;
}

namespace
{
    class RealTimePropsEditor : public te::Plugin::EditorComponent,
                                private juce::Timer
    {
    public:
        explicit RealTimePropsEditor (RealTimePropsPlugin& p)
        {
            for (auto [param, label] : { std::pair { p.transpose.get(), "TRANSPOSE" }, std::pair { p.velocityScale.get(), "VEL SCALE" },
                                         std::pair { p.velocityOffset.get(), "VEL OFFSET" }, std::pair { p.delay.get(), "DELAY" } })
                addAndMakeVisible (knobs.add (new ParamKnob (*param, label, arpAccent)));

            setSize (480, 214);
            startTimerHz (10);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawPanel (g, getLocalBounds(), "Real-Time Properties", "ToneMatic  /  MIDI FX", arpAccent,
                                      "Changes the MIDI as it plays -- the notes themselves stay as they are.");
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20, 10).withTrimmedTop (62);
            const int w = r.getWidth() / knobs.size();

            for (auto* k : knobs)
                k->setBounds (r.removeFromLeft (w).reduced (4, 0));
        }

    private:
        juce::OwnedArray<ParamKnob> knobs;

        void timerCallback() override
        {
            for (auto* k : knobs)
                k->refresh();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> RealTimePropsPlugin::createEditor()
{
    return std::make_unique<RealTimePropsEditor> (*this);
}
