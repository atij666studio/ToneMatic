#include "MonitorSection.h"
#include "pt/PTColours.h"
#include "CueMixes.h"
#include "TrackInputs.h"

namespace MonitorSection
{
static std::atomic<int> flags { 0 };
static std::atomic<bool> talking { false };

int getFlags()          { return flags.load(); }
bool isOn (Flag f)      { return (flags.load() & f) != 0; }

static Plugin* find (te::Edit& edit)
{
    for (auto* p : edit.getMasterPluginList())
        if (auto* m = dynamic_cast<Plugin*> (p))
            return m;

    return nullptr;
}

bool isMonitorPlugin (te::Plugin* p)   { return dynamic_cast<Plugin*> (p) != nullptr; }

void keepLast (te::Edit& edit)
{
    if (auto* m = find (edit))
    {
        auto& list = edit.getMasterPluginList().state;
        const int i = list.indexOf (m->state);

        if (i >= 0 && i != list.getNumChildren() - 1)
            list.moveChild (i, list.getNumChildren() - 1, nullptr);
    }
}

void setFlags (te::Edit& edit, int newFlags)
{
    flags = newFlags;

    // Made the first time anything is switched on (not undoable: it's the room, not the mix).
    if (newFlags != 0 && find (edit) == nullptr)
        if (auto created = edit.getPluginCache().createNewPlugin (Plugin::xmlTypeName, {}))
            edit.getMasterPluginList().insertPlugin (created, -1, nullptr);

    keepLast (edit);
}

void toggle (te::Edit& edit, Flag f)
{
    int now = getFlags() ^ f;

    if (f == leftOnly && (now & leftOnly))    now &= ~rightOnly;
    if (f == rightOnly && (now & rightOnly))  now &= ~leftOnly;

    setFlags (edit, now);
}

void process (float* left, float* right, int n, int f)
{
    if (f == 0 || left == nullptr)
        return;

    if (right == nullptr)   // (mono master: only Dim and Cut mean anything)
        right = left;

    if (f & cut)
    {
        juce::FloatVectorOperations::clear (left, n);
        if (right != left) juce::FloatVectorOperations::clear (right, n);
        return;
    }

    if (right != left)
    {
        if (f & leftOnly)        juce::FloatVectorOperations::copy (right, left, n);
        else if (f & rightOnly)  juce::FloatVectorOperations::copy (left, right, n);
        else if (f & mono)
            for (int i = 0; i < n; ++i)
                left[i] = right[i] = 0.5f * (left[i] + right[i]);
    }

    if (f & dim)
    {
        const auto g = juce::Decibels::decibelsToGain (dimDb);
        juce::FloatVectorOperations::multiply (left, g, n);
        if (right != left) juce::FloatVectorOperations::multiply (right, g, n);
    }
}

void Plugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || fc.isRendering)
        return;

    auto& b = *fc.destBuffer;
    process (b.getWritePointer (0, fc.bufferStartSample),
             b.getNumChannels() > 1 ? b.getWritePointer (1, fc.bufferStartSample) : nullptr,
             fc.bufferNumSamples, getFlags() | (talking.load() ? (int) dim : 0));   // (talking dims the speakers)
}

//==============================================================================
static const juce::Identifier talkbackProperty { "tonematicTalkback" };

bool isTalking()                  { return talking.load(); }
void setTalking (bool on)         { talking = on; }
bool isTalkGate (te::Plugin* p)   { return dynamic_cast<TalkGate*> (p) != nullptr; }
bool isTalkbackTrack (const te::Track& t)   { return t.state.getProperty (talkbackProperty, false); }

te::AudioTrack* getTalkbackTrack (te::Edit& edit)
{
    for (auto* t : te::getAudioTracks (edit))
        if (isTalkbackTrack (*t))
            return t;

    return nullptr;
}

void TalkGate::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    // Shut while rendering, whatever TALK is doing.
    const float target = talking.load() && ! fc.isRendering ? 1.0f : 0.0f;
    auto& b = *fc.destBuffer;

    if (gain == target)
    {
        if (target == 0.0f)
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                juce::FloatVectorOperations::clear (b.getWritePointer (ch, fc.bufferStartSample), fc.bufferNumSamples);

        return;
    }

    const float step = (target - gain) / (float) fc.bufferNumSamples;

    for (int ch = 0; ch < b.getNumChannels(); ++ch)
    {
        auto* d = b.getWritePointer (ch, fc.bufferStartSample);
        float g = gain;

        for (int i = 0; i < fc.bufferNumSamples; ++i)
        {
            g += step;
            d[i] *= g;
        }
    }

    gain = target;
}

juce::String setUpTalkback (te::Edit& edit, te::InputDevice* mic)
{
    auto* track = getTalkbackTrack (edit);

    if (track == nullptr)
    {
        auto t = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);

        if (t == nullptr)
            return "Couldn't add the Talkback track.";

        track = t.get();
        track->setName ("Talkback");
        track->state.setProperty (talkbackProperty, true, nullptr);
    }

    // The gate first, the fader down: the mic only ever reaches the cues.
    bool hasGate = false;

    for (auto* p : track->pluginList)
        hasGate = hasGate || isTalkGate (p);

    if (! hasGate)
        if (auto gate = edit.getPluginCache().createNewPlugin (TalkGate::xmlTypeName, {}))
            track->pluginList.insertPlugin (gate, 0, nullptr);

    if (auto vp = track->getVolumePlugin())
        vp->setVolumeDb (-100.0f);

    juce::StringArray notes;

    if (mic != nullptr)
    {
        if (auto error = TrackInputs::setInput (*track, mic); error.isNotEmpty())
            notes.add (error);

        // Heard all the time (the gate does the switching).
        mic->setMonitorMode (te::InputDevice::MonitorMode::on);

        for (auto* t : te::getAudioTracks (edit))
            if (t != track && TrackInputs::getInput (*t) == mic)
                notes.add (t->getName().quoted() + " uses this input too, and now hears it all the time. A mic input of its own is best.");
    }

    const auto cues = CueMixes::getCues (edit);

    for (auto* cue : cues)
        if (auto* send = CueMixes::getOrCreateSend (*track, *cue))
            send->setGainDb (0.0f);

    if (cues.isEmpty())
        notes.add ("No cue mixes yet: add one in Window > Cue Mixes. Talkback goes to each of them.");

    return notes.joinIntoString ("\n");
}

void showTalkbackMenu (te::Edit& edit, juce::Component& target)
{
    auto& dm = edit.engine.getDeviceManager();
    auto* track = getTalkbackTrack (edit);
    auto* current = track != nullptr ? TrackInputs::getInput (*track) : nullptr;
    juce::PopupMenu menu;
    menu.addSectionHeader ("Talkback mic");
    auto* e = &edit;

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        if (auto* d = dm.getWaveInDevice (i))
            menu.addItem (d->getName(), true, d == current, [e, d]
            {
                if (auto note = setUpTalkback (*e, d); note.isNotEmpty())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Talkback", note);
            });

    if (dm.getNumWaveInDevices() == 0)
        menu.addItem ("(No audio inputs: check Window > Audio Settings)", false, false, nullptr);

    menu.addSeparator();
    menu.addItem ("Latch (stays on until clicked again)", track != nullptr, isTalking(), [] { setTalking (! isTalking()); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target));
}

//==============================================================================
Buttons::Buttons (te::Edit& e) : edit (e)
{
    struct B { juce::TextButton* button; Flag flag; const char* tip; };

    for (auto& b : { B { &monoButton, mono, "Mono: hear left and right summed (-6 dB) -- check the mix in mono. Not in bounces." },
                     B { &dimButton, dim, "Dim: 20 dB quieter, to talk over the mix. Not in bounces." },
                     B { &cutButton, cut, "Cut: silence the speakers. Not in bounces." },
                     B { &leftButton, leftOnly, "L: just the left side, in both speakers. Not in bounces." },
                     B { &rightButton, rightOnly, "R: just the right side, in both speakers. Not in bounces." } })
    {
        addAndMakeVisible (*b.button);
        b.button->setTooltip (b.tip);
        b.button->onClick = [this, f = b.flag] { toggle (edit, f); update(); };
    }

    // TALK: held down it talks; right-click (or before it's set up) to pick the mic and latch it.
    addAndMakeVisible (talkButton);
    talkButton.setTooltip ("Talkback: hold to talk to the cue (headphone) mixes; the speakers dim. Right-click to pick the mic or latch it on.");
    talkButton.addMouseListener (&talkMouse, false);
    talkMouse.owner = this;

    update();
    startTimerHz (4);   // (the actions can switch them too)
}

void Buttons::TalkMouse::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || getTalkbackTrack (owner->edit) == nullptr)
    {
        showTalkbackMenu (owner->edit, owner->talkButton);
        return;
    }

    latchedBefore = isTalking();
    setTalking (true);
    owner->update();
}

void Buttons::TalkMouse::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || latchedBefore)
    {
        // (A click on a latched TALK lets it go.)
        if (latchedBefore && ! e.mods.isPopupMenu())
            setTalking (false);

        latchedBefore = false;
        owner->update();
        return;
    }

    setTalking (false);
    owner->update();
}

void Buttons::timerCallback()
{
    if (getFlags() != shownFlags || isTalking() != shownTalk)
        update();
}

void Buttons::update()
{
    shownFlags = getFlags();
    shownTalk = isTalking();

    auto style = [] (juce::TextButton& b, bool on, juce::Colour lit)
    {
        b.setColour (juce::TextButton::buttonColourId, on ? lit : PT::recessedBg);
        b.setColour (juce::TextButton::textColourOffId, on ? juce::Colours::black : PT::textSecondary);
    };

    style (monoButton, isOn (mono), PT::fxLit);
    style (dimButton, isOn (dim), juce::Colour (0xffe0b040));
    style (cutButton, isOn (cut), PT::muteLit);
    style (leftButton, isOn (leftOnly), PT::toolSelected.brighter (0.3f));
    style (rightButton, isOn (rightOnly), PT::toolSelected.brighter (0.3f));
    style (talkButton, isTalking(), juce::Colour (0xff60c060));
    repaint();
}

void Buttons::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (13);
    auto row = r.removeFromTop (20);
    monoButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (1));
    dimButton.setBounds (row.reduced (1));
    r.removeFromTop (2);
    row = r.removeFromTop (20);
    const int w = row.getWidth() / 3;
    leftButton.setBounds (row.removeFromLeft (w).reduced (1));
    rightButton.setBounds (row.removeFromLeft (w).reduced (1));
    cutButton.setBounds (row.reduced (1));
    r.removeFromTop (2);
    talkButton.setBounds (r.removeFromTop (20).reduced (1));
}

void Buttons::paint (juce::Graphics& g)
{
    g.setColour (getFlags() != 0 ? juce::Colour (0xffe0b040) : PT::textSecondary);
    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
    g.drawText (getFlags() != 0 ? "MONITOR (ON)" : "MONITOR", getLocalBounds().removeFromTop (13), juce::Justification::centred);
}

//==============================================================================
juce::String test (te::Edit& edit, std::function<float()> renderRmsDb)
{
    juce::String r;

    auto run = [] (int f)
    {
        float l[2] = { 1.0f, 0.5f }, rt[2] = { 0.0f, -0.5f };
        process (l, rt, 2, f);
        return juce::String (l[0], 2) + "/" + juce::String (rt[0], 2) + " " + juce::String (l[1], 2) + "/" + juce::String (rt[1], 2);
    };

    r << "L/R in: 1.00/0.00 0.50/-0.50" << juce::newLine
      << "mono: " << run (mono) << "; dim: " << run (dim) << "; cut: " << run (cut) << "; L: " << run (leftOnly)
      << "; R: " << run (rightOnly) << "; mono + dim: " << run (mono | dim) << juce::newLine;

    const auto before = renderRmsDb();
    setFlags (edit, mono | dim);
    toggle (edit, leftOnly);
    toggle (edit, rightOnly);   // (takes over from L)
    r << "flags now: mono " << (isOn (mono) ? "on" : "off") << ", dim " << (isOn (dim) ? "on" : "off")
      << ", L " << (isOn (leftOnly) ? "on" : "off") << ", R " << (isOn (rightOnly) ? "on" : "off")
      << "; monitor plugin last on the master chain: "
      << (edit.getMasterPluginList().size() > 0 && isMonitorPlugin (edit.getMasterPluginList()[edit.getMasterPluginList().size() - 1]) ? "yes" : "no") << juce::newLine;

    const auto during = renderRmsDb();
    setFlags (edit, 0);
    r << "bounce: " << juce::String (before, 2) << " dB before, " << juce::String (during, 2) << " dB with Mono + Dim + R on ("
      << (std::abs (before - during) < 0.01f ? "untouched" : "CHANGED") << ")" << juce::newLine;

    // Talkback: two cues; set up (no mic in a test); talking dims the speakers, not a bounce.
    CueMixes::addCue (edit, "Drummer");
    const auto note = setUpTalkback (edit, nullptr);
    CueMixes::addCue (edit, "Singer");   // (made after: it gets talkback too)
    auto* talkback = getTalkbackTrack (edit);

    if (talkback == nullptr)
        return r + "talkback: no track\n";

    juce::StringArray sends;

    for (auto* cue : CueMixes::getCues (edit))
        if (auto* send = CueMixes::getSend (*talkback, *cue))
            sends.add (cue->getName() + " " + juce::String (send->getGainDb(), 1) + " dB");

    bool gateFirst = talkback->pluginList.size() > 0 && isTalkGate (talkback->pluginList[0]);
    r << "talkback: track \"" << talkback->getName() << "\", fader " << juce::String (talkback->getVolumePlugin()->getVolumeDb(), 0) << " dB, gate first "
      << (gateFirst ? "yes" : "no") << "; sends: " << sends.joinIntoString (", ") << (note.isNotEmpty() ? " (" + note + ")" : juce::String()) << juce::newLine;

    float l[2] = { 1.0f, 0.5f }, rt[2] = { 0.0f, -0.5f };
    const auto quiet = renderRmsDb();
    setTalking (true);
    process (l, rt, 2, getFlags() | dim);
    const auto talkingBounce = renderRmsDb();
    setTalking (false);
    r << "talking: the speakers " << juce::String (juce::Decibels::gainToDecibels (l[0]), 1) << " dB; bounce " << juce::String (talkingBounce, 2) << " dB ("
      << (std::abs (talkingBounce - quiet) < 0.01f ? "untouched" : "CHANGED") << ")" << juce::newLine;
    return r;
}
}
