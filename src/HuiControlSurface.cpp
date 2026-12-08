#include "HuiControlSurface.h"

namespace
{
    // Which port of a zone does what (the HUI's own layout).
    enum TransportMainPort { talkback = 0, rewindPort, fastForwardPort, stopPort, playPort, recordPort };
    enum TransportMorePort { rtzPort = 0, endPort, onlinePort, loopPort, quickPunchPort };
    enum ChannelSelectPort { channelLeft = 0, bankLeft, channelRight, bankRight };
    enum KeyboardPort      { ctrlClutch = 0, shiftAdd, editMode, undo, altFine, optionAll, editTool, save };
    enum CursorPort        { cursorDown = 0, cursorLeft, cursorMode, cursorRight, cursorUp, scrub, shuttle };
    enum AutoModePort      { autoTrim = 0, autoLatch, autoRead, autoOff, autoWrite, autoTouch };
    enum EditPort          { paste = 0, cut, capture, deleteEdit, copy, separate };

    // A meter level 0-12 from a gain (the HUI's segments run about -60 dB to clip).
    int meterLevel (float gain)
    {
        static constexpr float thresholdsDb[] = { -60.0f, -50.0f, -40.0f, -30.0f, -24.0f, -18.0f, -14.0f, -10.0f, -6.0f, -3.0f, -1.0f, 0.0f };
        const auto db = juce::Decibels::gainToDecibels (gain, -100.0f);
        int level = 0;

        for (auto t : thresholdsDb)
            if (db >= t)
                ++level;

        return level;
    }

    std::function<void (const juce::MidiMessage&)> sentForTest;   // (--batch hui listens to what the host sends)
}

HuiControlSurface::HuiControlSurface (te::ExternalControllerManager& ecm) : ControlSurface (ecm)
{
    deviceDescription = name;
    needsMidiChannel = true;
    needsMidiBackChannel = true;
    wantsClock = false;
    numberOfFaderChannels = 8;
    numCharactersForTrackNames = 4;
    numParameterControls = 0;
    numMarkers = 0;
    deletable = false;
    lastFader.fill (-1);
    lastRing.fill (-1);
    lastMeter.fill (-1);
}

HuiControlSurface::~HuiControlSurface()
{
    stopTimer();
    notifyListenersOfDeletion();
}

void HuiControlSurface::initialiseDevice (bool connect)
{
    connected = connect;
    lastFader.fill (-1);
    lastRing.fill (-1);
    lastMeter.fill (-1);
    touched.fill (false);

    if (! connect)
    {
        stopTimer();
        return;
    }

    // Every LED off, then the pings that keep the surface online.
    for (int z = 0; z < 0x1d; ++z)
        for (int p = 0; p < 8; ++p)
            setLed (z, p, false);

    timerCallback();
    startTimer (1000);
}

void HuiControlSurface::shutDownDevice()
{
    if (connected)
        for (int ch = 0; ch < 8; ++ch)
        {
            send (0xb0, 0x00 + ch, 0);   // faders down, names cleared
            send (0xb0, 0x20 + ch, 0);
            showName (ch, {});
        }

    stopTimer();
    connected = false;
}

void HuiControlSurface::timerCallback()
{
    send (0x90, 0x00, 0x00);
}

void HuiControlSurface::send (int b0, int b1, int b2)
{
    const juce::MidiMessage m ((juce::uint8) b0, (juce::uint8) (b1 & 0x7f), (juce::uint8) (b2 & 0x7f));

    if (sentForTest)
        sentForTest (m);

    sendMidiCommandToController (0, m);
}

void HuiControlSurface::setLed (int z, int port, bool on)
{
    send (0xb0, 0x0c, z);
    send (0xb0, 0x2c, (on ? 0x40 : 0x00) | port);
}

void HuiControlSurface::showName (int channel, const juce::String& text)
{
    // Four characters, plain ASCII (the strips' own font has little else).
    auto shown = text.retainCharacters (" !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~")
                     .substring (0, 4).paddedRight (' ', 4);
    juce::uint8 data[] = { 0xf0, 0x00, 0x00, 0x66, 0x05, 0x00, 0x10, (juce::uint8) channel, 0, 0, 0, 0, 0xf7 };

    for (int i = 0; i < 4; ++i)
        data[8 + i] = (juce::uint8) (shown[i] & 0x7f);

    const auto m = juce::MidiMessage (data, (int) sizeof (data));

    if (sentForTest)
        sentForTest (m);

    sendMidiCommandToController (0, m);
}

//==============================================================================
// From the surface.
void HuiControlSurface::acceptMidiMessage (int, const juce::MidiMessage& m)
{
    if (! m.isController())
        return;   // (the ping's answer, 90 00 7F, and anything else)

    const int cc = m.getControllerNumber(), value = m.getControllerValue();

    if (cc < 0x08)                                       // fader high byte: the low one completes it
    {
        faderHigh[(size_t) cc] = value;
    }
    else if (cc >= 0x20 && cc < 0x28)                    // fader low byte
    {
        const int ch = cc - 0x20;
        const int pos = (faderHigh[(size_t) ch] << 7) | value;
        lastFader[(size_t) ch] = pos;
        userMovedFader (ch, (float) pos / 16383.0f);
    }
    else if (cc == 0x0f || cc == 0x0c)                   // a switch: its zone, then its port
    {
        zone = value;
    }
    else if ((cc == 0x2f || cc == 0x2c) && zone >= 0)
    {
        switchChanged (zone, value & 0x0f, (value & 0x40) != 0);
    }
    else if (cc >= 0x40 && cc < 0x48)                    // a V-pot: pan
    {
        userMovedPanPot (cc - 0x40, delta (value) * 0.02f, true);
    }
    else if (cc == 0x0d)                                 // the jog wheel
    {
        userMovedJogWheel (delta (value));
    }
}

void HuiControlSurface::switchChanged (int z, int port, bool down)
{
    if (z < 8)   // a channel strip
    {
        if (port == faderTouch)
        {
            touched[(size_t) z] = down;
            userTouchedFader (z, down);
            return;
        }

        if (! down)
            return;

        switch (port)
        {
            case selectPort:  userSelectedTrack (z); break;
            case mutePort:    userPressedMute (z, false); break;
            case soloPort:    userPressedSolo (z); break;
            case recPort:     userPressedRecEnable (z, false); break;
            case vpotSwitch:  userMovedPanPot (z, 0.0f); break;   // a press centres the pan
            default: break;
        }

        return;
    }

    if (z == transportMain)
    {
        if (port == rewindPort)       { userChangedRewindButton (down); return; }
        if (port == fastForwardPort)  { userChangedFastForwardButton (down); return; }
    }

    if (z == keyboard && port == shiftAdd)
        shiftDown = down;

    if (! down)
        return;

    switch (z)
    {
        case transportMain:
            if (port == stopPort)        userPressedStop();
            else if (port == playPort)   userPressedPlay();
            else if (port == recordPort) userPressedRecord();
            break;

        case transportMore:
            if (port == rtzPort)              userPressedHome();
            else if (port == endPort)         userPressedEnd();
            else if (port == loopPort)        userToggledLoopOnOff();
            else if (port == quickPunchPort)  userToggledPunchOnOff();
            break;

        case channelSelect:
            if (port == channelLeft)       userChangedFaderBanks (-1);
            else if (port == channelRight) userChangedFaderBanks (1);
            else if (port == bankLeft)     userChangedFaderBanks (-8);
            else if (port == bankRight)    userChangedFaderBanks (8);
            break;

        case keyboard:
            if (port == undo)       { if (! appAction (shiftDown ? "redo" : "undo")) shiftDown ? userPressedRedo() : userPressedUndo(); }
            else if (port == save)  { if (! appAction ("save")) userPressedSave(); }
            break;

        case cursor:
            if (port == cursorLeft)        { if (! appAction ("nudgeEarlier")) userNudgedLeft(); }
            else if (port == cursorRight)  { if (! appAction ("nudgeLater")) userNudgedRight(); }
            else if (port == cursorUp)     { if (! appAction ("zoomIn")) userZoomedIn(); }
            else if (port == cursorDown)   { if (! appAction ("zoomOut")) userZoomedOut(); }
            break;

        case autoMode:
            if (port == autoRead)        userPressedAutomationReading();
            else if (port == autoWrite)  userPressedAutomationWriting();
            break;

        case editZone:
            if (port == cut)              { if (! appAction ("cut")) userPressedCut(); }
            else if (port == copy)        { if (! appAction ("copy")) userPressedCopy(); }
            else if (port == paste)       { if (! appAction ("paste")) userPressedPaste (false); }
            else if (port == deleteEdit)  { if (! appAction ("deleteClip")) userPressedDelete (false); }
            break;

        default:
            break;
    }
}

//==============================================================================
// To the surface.
void HuiControlSurface::moveFader (int channel, float newSliderPos)
{
    ControlSurface::moveFader (channel, newSliderPos);

    // (Not while a hand is on it: the motor would fight the move.)
    if (! juce::isPositiveAndBelow (channel, 8) || touched[(size_t) channel])
        return;

    const int pos = juce::jlimit (0, 0x3fff, juce::roundToInt (newSliderPos * 16383.0f));

    if (std::abs (pos - lastFader[(size_t) channel]) <= 4)
        return;

    lastFader[(size_t) channel] = pos;
    send (0xb0, 0x00 + channel, pos >> 7);
    send (0xb0, 0x20 + channel, pos & 0x7f);
}

void HuiControlSurface::movePanPot (int channel, float newPan)
{
    ControlSurface::movePanPot (channel, newPan);

    if (! juce::isPositiveAndBelow (channel, 8))
        return;

    // LED 1 (hard left) to 11 (hard right), lit out from the centre.
    const int ring = 0x10 | juce::jlimit (1, 11, 6 + juce::roundToInt (newPan * 5.0f));

    if (ring != lastRing[(size_t) channel])
    {
        lastRing[(size_t) channel] = ring;
        send (0xb0, 0x10 + channel, ring);
    }
}

void HuiControlSurface::updateSoloAndMute (int channel, te::Track::MuteAndSoloLightState state, bool isBright)
{
    if (! juce::isPositiveAndBelow (channel, 8))
        return;

    setLed (channel, mutePort, (state & te::Track::muteLit) != 0 || (isBright && (state & te::Track::muteFlashing) != 0));
    setLed (channel, soloPort, (state & te::Track::soloLit) != 0 || (isBright && (state & te::Track::soloFlashing) != 0));
}

void HuiControlSurface::trackSelectionChanged (int channel, bool isSelected)
{
    if (juce::isPositiveAndBelow (channel, 8))
        setLed (channel, selectPort, isSelected);
}

void HuiControlSurface::trackRecordEnabled (int channel, bool isEnabled)
{
    if (juce::isPositiveAndBelow (channel, 8))
        setLed (channel, recPort, isEnabled);
}

void HuiControlSurface::playStateChanged (bool isPlaying)
{
    setLed (transportMain, playPort, isPlaying);
    setLed (transportMain, stopPort, ! isPlaying);
}

void HuiControlSurface::recordStateChanged (bool isRecording)   { setLed (transportMain, recordPort, isRecording); }
void HuiControlSurface::loopOnOffChanged (bool isLoopOn)        { setLed (transportMore, loopPort, isLoopOn); }
void HuiControlSurface::punchOnOffChanged (bool isPunching)     { setLed (transportMore, quickPunchPort, isPunching); }
void HuiControlSurface::automationReadModeChanged (bool on)     { setLed (autoMode, autoRead, on); }
void HuiControlSurface::automationWriteModeChanged (bool on)    { setLed (autoMode, autoWrite, on); }

void HuiControlSurface::faderBankChanged (int, const juce::StringArray& trackNames)
{
    for (int ch = 0; ch < 8; ++ch)
        showName (ch, trackNames[ch]);
}

void HuiControlSurface::channelLevelChanged (int channel, std::span<const float> levels)
{
    if (! juce::isPositiveAndBelow (channel, 8))
        return;

    const float left = levels.size() > 0 ? levels[0] : 0.0f;
    const float right = levels.size() > 1 ? levels[1] : left;
    const int l = meterLevel (left), r = meterLevel (right);
    const int both = (l << 4) | r;

    if (both == lastMeter[(size_t) channel])
        return;

    lastMeter[(size_t) channel] = both;
    send (0xa0, channel, (0 << 4) | l);
    send (0xa0, channel, (1 << 4) | r);
}

//==============================================================================
juce::String HuiControlSurface::test (te::Engine& engine, te::Edit& edit)
{
    HuiControlSurface* hui = nullptr;
    te::ExternalController* controller = nullptr;

    for (auto* c : engine.getExternalControllerManager().getControllers())
        if (c->getName() == name)
            if (auto* h = dynamic_cast<HuiControlSurface*> (c->getControlSurfaceIfType<HuiControlSurface>()))
            {
                hui = h;
                controller = c;
            }

    if (hui == nullptr)
        return "no HUI controller registered";

    juce::String r;
    juce::Array<juce::MidiMessage> sent;
    sentForTest = [&sent] (const juce::MidiMessage& m) { sent.add (m); };

    // (No MIDI ports here, so the surface is "off" for the engine: it's given the
    // session directly, as Options > Control Surface does when switching it on.)
    auto& ecm = engine.getExternalControllerManager();
    const bool attachHere = ! ecm.isAttachedToEdit (&edit);   // (the app attaches its open session itself)

    if (attachHere)
        ecm.setCurrentEdit (&edit, nullptr);

    controller->currentEditChanged (&edit);

    auto tracks = te::getAudioTracks (edit);
    auto describe = [] (const juce::MidiMessage& m)
    {
        juce::String s;
        for (int i = 0; i < m.getRawDataSize(); ++i)
            s << juce::String::toHexString (m.getRawData()[i]).paddedLeft ('0', 2) << " ";
        return s.trim();
    };
    auto cc = [&] (int number, int value) { hui->acceptMidiMessage (0, juce::MidiMessage::controllerEvent (1, number, value)); };
    auto press = [&] (int z, int port, bool down) { cc (0x0f, z); cc (0x2f, (down ? 0x40 : 0) | port); };
    auto settle = [] {};   // (all synchronous: --batch runs before the message loop)

    settle();
    sent.clear();
    hui->initialiseDevice (true);
    r << "connect: " << sent.size() << " messages (LEDs off, then ping " << describe (sent.getLast()) << ")" << juce::newLine;
    settle();

    // Fader 2 to about -10 dB (touched, as a hand would), then let go.
    auto* t2 = tracks[1];
    const auto before = t2->getVolumePlugin()->getVolumeDb();
    press (1, faderTouch, true);
    const int pos = juce::roundToInt (te::decibelsToVolumeFaderPosition (-10.0f) * 16383.0f);
    cc (0x01, pos >> 7);
    cc (0x21, pos & 0x7f);
    press (1, faderTouch, false);
    settle();
    r << "fader 2 (" << t2->getName() << "): " << juce::String (before, 1) << " -> " << juce::String (t2->getVolumePlugin()->getVolumeDb(), 1) << " dB" << juce::newLine;

    // V-pot 1: three clicks right, then two left.
    auto* t1 = tracks[0];
    cc (0x40, 0x03);
    settle();
    const auto panRight = t1->getVolumePlugin()->getPan();
    cc (0x40, 0x42);
    settle();
    r << "v-pot 1 (" << t1->getName() << "): +3 -> pan " << juce::String (panRight, 2) << ", -2 -> pan "
      << juce::String (t1->getVolumePlugin()->getPan(), 2) << juce::newLine;

    // Mute and solo on strip 3, record-arm... and the LEDs coming back.
    auto* t3 = tracks[2];
    sent.clear();
    press (2, mutePort, true);
    press (2, mutePort, false);
    hui->updateSoloAndMute (2, t3->getMuteAndSoloLightState(), true);   // (what the engine sends back, asynchronously)
    juce::StringArray leds;
    for (int i = 0; i + 1 < sent.size(); ++i)
        if (sent[i].isController() && sent[i].getControllerNumber() == 0x0c && sent[i + 1].getControllerNumber() == 0x2c)
            leds.add ("zone " + juce::String (sent[i].getControllerValue()) + " port " + juce::String (sent[i + 1].getControllerValue() & 0x0f)
                      + ((sent[i + 1].getControllerValue() & 0x40) != 0 ? " on" : " off"));
    r << "mute 3 (" << t3->getName() << "): muted " << (t3->isMuted (false) ? "yes" : "no") << "; LEDs sent: " << leds.joinIntoString (", ") << juce::newLine;
    press (2, mutePort, true);
    settle();
    r << "mute 3 again: muted " << (t3->isMuted (false) ? "yes" : "no") << juce::newLine;

    // Transport: play, stop; loop.
    press (transportMain, playPort, true);
    settle();
    const bool playing = edit.getTransport().isPlaying();
    press (transportMain, stopPort, true);
    settle();
    r << "play: " << (playing ? "playing" : "NOT playing") << ", stop: " << (edit.getTransport().isPlaying() ? "STILL playing" : "stopped") << juce::newLine;
    const bool loopBefore = edit.getTransport().looping;
    press (transportMore, loopPort, true);
    settle();
    r << "loop: " << (loopBefore ? "on" : "off") << " -> " << (edit.getTransport().looping ? "on" : "off") << juce::newLine;

    // Names on the strips.
    sent.clear();
    hui->faderBankChanged (0, { "Kick", "Snare", "Hats" });
    r << "names: " << describe (sent[0]) << " | " << describe (sent[1]) << juce::newLine;

    // A loud and a quiet meter, and the motor fader following the session.
    sent.clear();
    hui->channelLevelChanged (0, std::vector<float> { 1.0f, 0.01f });
    hui->moveFader (3, 0.5f);
    hui->movePanPot (3, -1.0f);
    for (auto& m : sent)
        r << "  sent " << describe (m) << juce::newLine;

    hui->initialiseDevice (false);
    sentForTest = nullptr;
    controller->currentEditChanged (nullptr);

    if (attachHere)
        ecm.setCurrentEdit (nullptr, nullptr);
    return r;
}
