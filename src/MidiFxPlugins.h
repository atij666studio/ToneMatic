#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// MIDI effects -- they change the notes on their way to the track's
// instrument, so they sit before it in the insert chain (Logic's MIDI FX).
//
// "ToneMatic Arpeggiator": held notes (from the keyboard or MIDI clips) played
// one after another in time with the session -- up, down, up/down, random,
// as played, or the whole chord repeated -- at 1/4 to 1/32 (and triplets),
// over 1-4 octaves, with gate length, swing, fixed or played velocity and
// latch. Follows the session's beat while playing and its own clock (at the
// session tempo) while stopped. Other MIDI (controllers, pitch bend) passes through.
class ArpeggiatorPlugin : public te::Plugin
{
public:
    explicit ArpeggiatorPlugin (te::PluginCreationInfo);
    ~ArpeggiatorPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Arpeggiator (MIDI FX)"; }

    juce::String getName() const override                    { return "ToneMatic Arpeggiator"; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Arp"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    bool takesMidiInput() override                           { return true; }
    bool takesAudioInput() override                          { return true; }
    bool producesAudioWhenNoAudioInput() override            { return false; }
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
    BusLayout getBusses() const override                     { return BusLayout::singlePassThrough(); }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    static const juce::StringArray& modeNames();
    static const juce::StringArray& rateNames();

    te::AutomatableParameter::Ptr mode, rate, octaves, gate, swing, velocity, latch;

private:
    juce::OwnedArray<juce::CachedValue<float>> values;
    double sampleRate = 48000.0;

    std::vector<int> held;                  // in the order pressed
    int heldVelocity[128] {};
    int keysDown = 0;
    std::vector<int> sounding;              // notes the arp has on
    double offBeat = -1.0;                  // when they go off
    long long step = 0;                     // steps since the pattern started
    double freeBeat = 0.0;                  // the clock while stopped
    bool wasPlaying = false;
    te::MidiMessageArray out;
    juce::Random random;

    std::vector<int> pattern() const;
};

// "ToneMatic Real-Time Properties": PT's track Real-Time Properties (and
// Logic's region playback parameters) as a MIDI FX insert -- transpose,
// velocity scale and offset, and delay, applied as the MIDI plays (clips and
// the live keyboard alike); the notes themselves never change. Note-offs
// follow their note-ons even if the transpose moves while a note is held.
// (Playback quantize is per clip: a MIDI clip's menu > Playback Quantize.)
class RealTimePropsPlugin : public te::Plugin
{
public:
    explicit RealTimePropsPlugin (te::PluginCreationInfo);
    ~RealTimePropsPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Real-Time Properties (MIDI FX)"; }

    juce::String getName() const override                    { return "Real-Time Properties"; }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "RTP"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    bool takesMidiInput() override                           { return true; }
    bool takesAudioInput() override                          { return true; }
    bool producesAudioWhenNoAudioInput() override            { return false; }
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
    BusLayout getBusses() const override                     { return BusLayout::singlePassThrough(); }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void reset() override;
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // The work, on one block of MIDI (times in seconds from the block's start).
    void process (te::MidiMessageArray&, double blockSeconds);

    te::AutomatableParameter::Ptr transpose, velocityScale, velocityOffset, delay;

private:
    juce::OwnedArray<juce::CachedValue<float>> values;
    std::array<int, 16 * 128> playing;          // channel * 128 + key -> the note sent, or -1
    std::vector<juce::MidiMessage> pending;     // delayed past this block (timestamp = seconds still to wait)
    std::vector<juce::MidiMessage> waiting;     // last block's `pending`, swapped in (both keep their capacity)
    te::MidiMessageArray out;
};

// For testing the crash guard only (registered when TONEMATIC_TEST_PLUGINS is set):
// a plugin that crashes (a null-pointer write) the first time it processes.
class CrashTestPlugin : public te::Plugin
{
public:
    explicit CrashTestPlugin (te::PluginCreationInfo info) : Plugin (info) {}
    ~CrashTestPlugin() override   { notifyListenersOfDeletion(); }
    static const char* xmlTypeName;
    static const char* getPluginName()   { return "Crash Test"; }
    juce::String getName() const override                    { return getPluginName(); }
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    void initialise (const te::PluginInitialisationInfo&) override {}
    void deinitialise() override {}
    BusLayout getBusses() const override                     { return BusLayout::singlePassThrough(); }
    void applyToBuffer (const te::PluginRenderContext&) override
    {
        volatile int* nothing = nullptr;
        *nothing = 1;
    }

    // Its window crashes as it closes (as Acustica's N4 did).
    std::unique_ptr<EditorComponent> createEditor() override
    {
        struct CrashingEditor : EditorComponent
        {
            CrashingEditor()   { setSize (200, 100); }
            ~CrashingEditor() override
            {
                volatile int* nothing = nullptr;
                *nothing = 1;
            }
            bool allowWindowResizing() override                               { return false; }
            juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }
        };

        return std::make_unique<CrashingEditor>();
    }
};

// Puts a plugin into a track's chain where it belongs: a MIDI effect before the
// track's first instrument, everything else before the fader.
int insertIndexForPlugin (te::Track&, te::Plugin&);
