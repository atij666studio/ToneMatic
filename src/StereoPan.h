#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Stereo panning beyond the fader's balance pan (Logic's Stereo Pan, PT's dual
// pan knobs on stereo tracks, Cubase's Combined Panner):
//  - Width: 0% folds the track to mono, 100% leaves it as it is, 200% spreads it
//    wider (mid/side). The fader's pan then places it, as Logic's position knob.
//  - Dual Pan: the left and the right channel each panned on their own
//    (constant power, -3 dB in the middle); the fader's pan stays centred.
// A hidden plugin just before the fader, made when first needed (none at all for
// a track left at 100% balance); its controls are on the mixer strip under the
// pan knob (right-click the knob for the mode) and in the Inspector.
namespace StereoPan
{
    enum class Mode { width = 0, dualPan = 1 };

    class Plugin : public te::Plugin
    {
    public:
        explicit Plugin (te::PluginCreationInfo);
        ~Plugin() override;

        static inline const char* xmlTypeName = "tonematicStereoPan";
        static const char* getPluginName()   { return "Stereo Pan"; }
        juce::String getName() const override                    { return getPluginName(); }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Stereo"; }
        juce::String getSelectableDescription() override         { return getPluginName(); }
        juce::String getVendor() override                        { return "ToneMatic"; }
        int getNumOutputChannelsGivenInputs (int) override       { return 2; }
        bool canBeAddedToClip() override                         { return false; }
        BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }

        void initialise (const te::PluginInitialisationInfo&) override   { update(); }
        void deinitialise() override {}
        void applyToBuffer (const te::PluginRenderContext&) override;

        juce::CachedValue<int> mode;          // Mode
        juce::CachedValue<float> width;       // 0..2 (1 = as it is)
        juce::CachedValue<float> leftPan, rightPan;   // -1..1 each, for Dual Pan

        // The same three as automatable parameters (lanes in the Edit window:
        // the track's view menu > Stereo Width / Left Pan / Right Pan).
        te::AutomatableParameter::Ptr widthParam, leftParam, rightParam;

        // The left / right gains for a pan position (constant power): exposed for tests.
        static std::pair<float, float> panGains (float pan);

    private:
        std::atomic<int> modeNow { 0 };
        std::atomic<float> widthNow { 1.0f }, leftNow { -1.0f }, rightNow { 1.0f };   // the settings, when not automated

        // A parameter's value now: what its automation plays, or the setting.
        static float valueOf (te::AutomatableParameter&, const std::atomic<float>& setting);

        void update();
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Plugin)
    };

    Plugin* find (te::Track&);
    Plugin* findOrCreate (te::Track&);   // (part of the caller's undo step)

    Mode getMode (te::Track&);
    float getWidth (te::Track&);      // 0..2
    float getLeftPan (te::Track&);    // -1..1
    float getRightPan (te::Track&);

    // Each its own undo step unless `ownUndoStep` is false. Switching to Dual Pan
    // centres the fader's pan (the two knobs do the placing).
    void setMode (te::Track&, Mode, bool ownUndoStep = true);
    void setWidth (te::Track&, float, bool ownUndoStep = true);
    void setDualPan (te::Track&, float left, float right, bool ownUndoStep = true);

    // "100%", "Mono", "L<100 R100>"...
    juce::String describe (te::Track&);

    // --batch stereo-pan: what each mode does to a test signal.
    juce::String runTest (te::Edit&);
}
