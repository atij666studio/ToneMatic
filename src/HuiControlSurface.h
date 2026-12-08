#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// A HUI driver (Mackie/Digidesign's Pro Tools protocol, 1997), for surfaces
// that offer HUI mode but not Mackie Control: older Mackie HUIs, SSL and
// Yamaha consoles, Icon/Behringer/PreSonus units in their HUI mode. Tracktion
// has no HUI driver; this one plugs into its control-surface framework like
// the built-in Mackie Control one (Options > Control Surface...).
//
// The protocol, both ways on MIDI channel 1:
//   Ping          host 90 00 00 about once a second; the surface answers 90 00 7F
//                 (without pings it shows itself offline)
//   Switches      surface B0 0F zone, B0 2F 4p (port p down) / 0p (up)
//   LEDs          host    B0 0C zone, B0 2C 4p (on) / 0p (off)
//   Faders 1-8    both    B0 0n hi7, B0 2n lo7 (14 bits)
//   Fader touch   switch zone n, port 0
//   V-pots 1-8    surface B0 4n d: d = steps clockwise, d | 0x40 = counter-clockwise
//   Jog wheel     surface B0 0D d (same encoding)
//   V-pot rings   host    B0 1n v: low 4 bits = LED 1-11 (0 off), 0x10 = from the centre
//   Meters        host    A0 n (side << 4 | level 0-12), side 0 = left, 1 = right
//   Names         host    F0 00 00 66 05 00 10 n c1 c2 c3 c4 F7 (4-character strips)
//   Main display  host    F0 00 00 66 05 00 12 zone(0-7) ten characters F7
class HuiControlSurface : public te::ControlSurface,
                          private juce::Timer
{
public:
    explicit HuiControlSurface (te::ExternalControllerManager&);
    ~HuiControlSurface() override;

    static constexpr const char* name = "HUI";

    void initialiseDevice (bool connect) override;
    void shutDownDevice() override;
    void acceptMidiMessage (int idx, const juce::MidiMessage&) override;

    void moveFader (int channel, float newSliderPos) override;
    void movePanPot (int channel, float newPan) override;
    void updateSoloAndMute (int channel, te::Track::MuteAndSoloLightState, bool isBright) override;
    void trackSelectionChanged (int channel, bool isSelected) override;
    void trackRecordEnabled (int channel, bool isEnabled) override;
    void playStateChanged (bool isPlaying) override;
    void recordStateChanged (bool isRecording) override;
    void loopOnOffChanged (bool isLoopOn) override;
    void punchOnOffChanged (bool isPunching) override;
    void automationReadModeChanged (bool isReading) override;
    void automationWriteModeChanged (bool isWriting) override;
    void faderBankChanged (int newStartChannelNumber, const juce::StringArray& trackNames) override;
    void channelLevelChanged (int channel, std::span<const float> levels) override;

    bool wantsMessage (int, const juce::MidiMessage&) override   { return true; }
    bool eatsAllMessages() override                              { return true; }
    bool showingPluginParams() override                          { return false; }
    bool showingMarkers() override                               { return false; }
    bool showingTracks() override                                { return true; }

    // The surface's buttons (zone, port).
    enum Zone
    {
        transportMain = 0x0e,   // talkback, rewind, fast fwd, stop, play, record
        transportMore = 0x0f,   // RTZ, end, online, loop, quick punch
        channelSelect = 0x0a,   // channel left, bank left, channel right, bank right
        keyboard      = 0x08,   // ctrl, shift, edit mode, undo, alt, option, edit tool, save
        cursor        = 0x0d,   // down, left, mode, right, up, scrub, shuttle
        autoMode      = 0x18,   // trim, latch, read, off, write, touch
        editZone      = 0x1a    // paste, cut, capture, delete, copy, separate
    };

    // Strip ports (zones 0-7).
    enum StripPort { faderTouch = 0, selectPort, mutePort, soloPort, autoPort, vpotSwitch, insertPort, recPort };

    // ToneMatic's own menu actions by id ("undo", "save", "cut"...), set by the
    // main window: the edit buttons do exactly what its menus and keys do.
    // (Unset, they fall back to Tracktion's own commands.)
    static inline std::function<bool (const juce::String&)> runAction;

    // --batch hui: what a surface's messages do, and what the host sends back.
    static juce::String test (te::Engine&, te::Edit&);

private:
    std::array<int, 8> faderHigh {};
    std::array<bool, 8> touched {};
    std::array<int, 8> lastFader, lastRing, lastMeter;
    int zone = -1;
    bool shiftDown = false, connected = false;

    void timerCallback() override;   // the ping

    void send (int b0, int b1, int b2);
    void setLed (int zone, int port, bool on);
    void showName (int channel, const juce::String&);
    void switchChanged (int zone, int port, bool down);
    bool appAction (const juce::String& id)   { return runAction != nullptr && runAction (id); }
    static float delta (int value)   { return (value & 0x40) != 0 ? -(float) (value & 0x3f) : (float) (value & 0x3f); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HuiControlSurface)
};
