#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <memory>

namespace te = tracktion;

// "ToneMatic Script FX": an effect written in Lua (Reaper's JS effects, in
// ToneMatic's scripting language). The script lives in the plugin's state
// (so a session carries it), starting from a file in %APPDATA%/Tonematic/
// Effects -- each file there is in the Plugin Browser under "Script FX".
//
//   name = "Tremolo"                      -- how it shows (else the file name)
//   category = "Modulation"               -- the browser's Type folder
//   desc = "The level rises and falls"
//   sliders = {                           -- up to 16 knobs, automatable
//     { name = "Rate", min = 0.1, max = 20, default = 5, unit = "Hz", log = true },   -- (step = 1: whole numbers)
//     { name = "Depth", min = 0, max = 100, default = 50, unit = "%" },
//   }
//   function init () end                  -- once, and when the sample rate changes (srate)
//   function slider () end                -- when a knob moves (its values in s[1], s[2]...)
//   function block (n) end                -- before each block of n samples
//   function sample (l, r) return l, r end   -- each sample (a mono track: l == r, the first is kept)
//
// The script runs on the audio thread, in its own Lua state with only the
// math, string and table libraries. One that errors, or takes too long,
// stops (the audio passes through) and the window shows why. Changes in the
// editor apply at once and are one undo step.
class ScriptFXPlugin : public te::Plugin,
                       private juce::AsyncUpdater
{
public:
    explicit ScriptFXPlugin (te::PluginCreationInfo);
    ~ScriptFXPlugin() override;

    static const char* xmlTypeName;
    static const char* getPluginName()   { return "ToneMatic Script FX"; }
    static constexpr int maxSliders = 16;

    juce::String getName() const override;
    juce::String getPluginType() override                    { return xmlTypeName; }
    juce::String getShortName (int) override                 { return "Script"; }
    juce::String getSelectableDescription() override         { return getPluginName(); }
    juce::String getVendor() override                        { return "ToneMatic"; }
    void initialise (const te::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    int getNumOutputChannelsGivenInputs (int numInputs) override  { return juce::jmax (1, numInputs); }
    BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }
    void applyToBuffer (const te::PluginRenderContext&) override;
    std::unique_ptr<EditorComponent> createEditor() override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override;

    // The script (undoable), and where it came from.
    juce::String getCode() const               { return state["code"].toString(); }
    void setCode (const juce::String& code, juce::UndoManager*);
    juce::String getFileName() const           { return state["scriptFile"].toString(); }
    void loadFile (const juce::File&);

    // What the compiled script declared (message thread).
    struct Slider
    {
        juce::String name, unit;
        double min = 0.0, max = 1.0, defaultValue = 0.0, step = 0.0;
        bool log = false;   // (log = true: even steps per octave, for frequencies)

        double fromNormalised (double n) const
        {
            auto v = log && min > 0.0 ? min * std::pow (max / min, n) : min + n * (max - min);
            return step > 0.0 ? juce::jlimit (min, max, min + std::round ((v - min) / step) * step) : v;
        }

        double toNormalised (double v) const
        {
            v = juce::jlimit (min, max, v);
            return log && min > 0.0 ? std::log (v / min) / std::log (max / min) : (v - min) / (max - min);
        }
    };
    juce::Array<Slider> getSliders() const     { return sliders; }
    juce::String getScriptName() const         { return scriptName; }
    juce::String getDescription() const        { return description; }
    juce::String getError() const;             // compile or run-time error, "" when it runs
    int getCompileCount() const                { return compileCount; }
    double sliderValue (int index) const;      // in the slider's own units
    juce::String sliderText (int index, double value) const;

    te::AutomatableParameter::Ptr params[maxSliders];

    // The examples (made the first time), the folder they're in, and a script's
    // name and category without running it (for the Plugin Browser).
    static juce::File getEffectsFolder();
    static juce::Array<juce::File> getEffectFiles();
    static juce::String readGlobal (const juce::String& code, const juce::String& name);
    static juce::String newScriptTemplate();

    juce::String test();   // --batch script-fx
    void compileNow()      { cancelPendingUpdate(); compile(); }
    void openScriptEditor();   // the code window (one per plugin)

    struct Engine;   // (a compiled script)

private:
    std::unique_ptr<Engine> engine;
    juce::SpinLock engineLock;
    juce::CachedValue<float> values[maxSliders];
    juce::Array<Slider> sliders;
    juce::String scriptName, description, compileError;
    juce::String runError;          // (set on the audio thread under runErrorLock)
    juce::CriticalSection runErrorLock;
    std::atomic<bool> runFailed { false };
    double sampleRate = 48000.0;
    int compileCount = 0;

    void compile();
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void handleAsyncUpdate() override   { compile(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScriptFXPlugin)
};
