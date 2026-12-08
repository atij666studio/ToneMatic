#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// A monitor controller on the Master (Logic's and Reaper's monitor buttons,
// a hardware box's Mono / Dim / Cut): what you hear, never what's bounced.
// Mono sums left and right (at -6 dB, so it never clips), Dim drops 20 dB,
// Cut silences the speakers, L and R play just that side in both. Like a
// hardware controller they belong to the room, not the session: kept for this
// run of the app only, and switched off on export (the plugin passes audio
// through while rendering). A hidden plugin at the end of the master chain,
// made when first used; the buttons are on the Mix window's master strip.
namespace MonitorSection
{
    enum Flag { mono = 1, dim = 2, cut = 4, leftOnly = 8, rightOnly = 16 };

    int getFlags();
    bool isOn (Flag);
    void toggle (te::Edit&, Flag);   // L and R exclude each other
    void setFlags (te::Edit&, int);

    constexpr float dimDb = -20.0f;

    // What the plugin does to a block (left, right), given the flags.
    void process (float* left, float* right, int numSamples, int flags);

    class Plugin : public te::Plugin
    {
    public:
        explicit Plugin (te::PluginCreationInfo info) : te::Plugin (info) {}
        ~Plugin() override   { notifyListenersOfDeletion(); }

        static inline const char* xmlTypeName = "tonematicMonitor";
        static const char* getPluginName()   { return "Monitor"; }
        juce::String getName() const override                    { return getPluginName(); }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Monitor"; }
        juce::String getSelectableDescription() override         { return getPluginName(); }
        juce::String getVendor() override                        { return "ToneMatic"; }
        int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
        BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
        bool canBeAddedToClip() override                         { return false; }

        void initialise (const te::PluginInitialisationInfo&) override {}
        void deinitialise() override {}
        void applyToBuffer (const te::PluginRenderContext&) override;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Plugin)
    };

    bool isMonitorPlugin (te::Plugin*);

    //==============================================================================
    // Talkback (a console's talkback button, Pro Tools' and Cubase's control
    // room talkback): hold TALK and a mic goes to every cue (headphone) mix,
    // the speakers dimmed while you talk. Set Up Talkback picks the mic's
    // input: a "Talkback" track hears it, its fader down (never in the main
    // mix or a bounce) and pre-fader sends into each cue; a hidden gate first
    // on the track opens only while TALK is held (or latched on).
    bool isTalking();
    void setTalking (bool);
    bool isTalkbackTrack (const te::Track&);
    te::AudioTrack* getTalkbackTrack (te::Edit&);
    juce::String setUpTalkback (te::Edit&, te::InputDevice* mic);   // "" or a note on what's missing
    void showTalkbackMenu (te::Edit&, juce::Component& target);

    class TalkGate : public te::Plugin
    {
    public:
        explicit TalkGate (te::PluginCreationInfo info) : te::Plugin (info) {}
        ~TalkGate() override   { notifyListenersOfDeletion(); }

        static inline const char* xmlTypeName = "tonematicTalkGate";
        static const char* getPluginName()   { return "Talkback"; }
        juce::String getName() const override                    { return getPluginName(); }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Talk"; }
        BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
        juce::String getSelectableDescription() override         { return getPluginName(); }
        juce::String getVendor() override                        { return "ToneMatic"; }
        int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
        bool canBeAddedToClip() override                         { return false; }
        void initialise (const te::PluginInitialisationInfo&) override   { gain = 0.0f; }
        void deinitialise() override {}
        void applyToBuffer (const te::PluginRenderContext&) override;

    private:
        float gain = 0.0f;   // (ramped: no click as it opens and closes)
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TalkGate)
    };

    bool isTalkGate (te::Plugin*);

    // Keeps the monitor last on the master chain (call after adding a master plugin).
    void keepLast (te::Edit&);

    // The master strip's buttons.
    class Buttons : public juce::Component, private juce::Timer
    {
    public:
        explicit Buttons (te::Edit&);
        void resized() override;
        void paint (juce::Graphics&) override;
        static constexpr int preferredHeight = 13 + 3 * 20 + 4;

    private:
        te::Edit& edit;
        juce::TextButton monoButton { "MONO" }, dimButton { "DIM" }, cutButton { "CUT" }, leftButton { "L" }, rightButton { "R" }, talkButton { "TALK" };
        bool shownTalk = false;

        struct TalkMouse : public juce::MouseListener
        {
            Buttons* owner = nullptr;
            bool latchedBefore = false;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseUp (const juce::MouseEvent&) override;
        } talkMouse;
        int shownFlags = -1;
        void timerCallback() override;
        void update();
    };

    // --batch monitor: each control on a test block; a bounce with all of them on is untouched.
    juce::String test (te::Edit&, std::function<float()> renderRmsDb);
}
