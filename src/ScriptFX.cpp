#include "ScriptFX.h"
#include "ui/Rack.h"
#include "pt/PTColours.h"
#include <regex>

extern "C"
{
   #include "lua.h"
   #include "lauxlib.h"
   #include "lualib.h"
}

const char* ScriptFXPlugin::xmlTypeName = "tonematicScriptFX";

//==============================================================================
// A compiled script: its Lua state and the functions it defined (registry references).
struct ScriptFXPlugin::Engine
{
    lua_State* L = nullptr;
    int sampleRef = LUA_NOREF, blockRef = LUA_NOREF, sliderRef = LUA_NOREF, sRef = LUA_NOREF;
    int numSliders = 0;
    Slider defs[maxSliders];
    float lastValues[maxSliders] {};

    ~Engine()   { if (L != nullptr) lua_close (L); }

    double map (int i, float normalised) const
    {
        return defs[i].fromNormalised (normalised);
    }
};

namespace
{
    // Stops a script that runs too long: on the audio thread a block may take ~250 ms at most
    // (it would be dropping out long before), a compile 2 s.
    void watchdog (lua_State* L, lua_Debug*)
    {
        lua_getfield (L, LUA_REGISTRYINDEX, "tonematic.deadline");
        const auto deadline = lua_tonumber (L, -1);
        lua_pop (L, 1);

        if (juce::Time::getMillisecondCounterHiRes() > deadline)
            luaL_error (L, "stopped: the script took too long");
    }

    void setDeadline (lua_State* L, double ms)
    {
        lua_pushnumber (L, juce::Time::getMillisecondCounterHiRes() + ms);
        lua_setfield (L, LUA_REGISTRYINDEX, "tonematic.deadline");
    }

    int functionRef (lua_State* L, const char* name)
    {
        lua_getglobal (L, name);

        if (lua_isfunction (L, -1))
            return luaL_ref (L, LUA_REGISTRYINDEX);

        lua_pop (L, 1);
        return LUA_NOREF;
    }

    struct BlockArgs
    {
        ScriptFXPlugin::Engine* engine;
        float* left;
        float* right;
        int numSamples;
        bool slidersChanged;
    };

    // One block, inside a single protected call: slider() when knobs moved, block(n), then sample(l, r) for each sample.
    int runBlock (lua_State* L)
    {
        auto& a = *static_cast<BlockArgs*> (lua_touserdata (L, 1));
        auto& e = *a.engine;

        if (a.slidersChanged && e.sliderRef != LUA_NOREF)
        {
            lua_rawgeti (L, LUA_REGISTRYINDEX, e.sliderRef);
            lua_call (L, 0, 0);
        }

        if (e.blockRef != LUA_NOREF)
        {
            lua_rawgeti (L, LUA_REGISTRYINDEX, e.blockRef);
            lua_pushinteger (L, a.numSamples);
            lua_call (L, 1, 0);
        }

        for (int i = 0; i < a.numSamples; ++i)
        {
            lua_rawgeti (L, LUA_REGISTRYINDEX, e.sampleRef);
            lua_pushnumber (L, a.left[i]);
            lua_pushnumber (L, a.right != nullptr ? a.right[i] : a.left[i]);
            lua_call (L, 2, 2);

            // (A sample() that returns nothing leaves the sound as it was.)
            int isNumber = 0;
            const auto l = lua_tonumberx (L, -2, &isNumber);
            if (isNumber) a.left[i] = (float) l;

            const auto r = lua_tonumberx (L, -1, &isNumber);
            if (isNumber && a.right != nullptr) a.right[i] = (float) r;

            lua_pop (L, 2);
        }

        return 0;
    }

    const char* const examples[][2] =
    {
        { "Gain and Pan.lua", R"lua(-- Gain and Pan: level in dB, then a constant-power pan.
name = "Gain and Pan"
category = "Utility"
desc = "Level and balance"
sliders = {
  { name = "Gain", min = -24, max = 24, default = 0, unit = "dB" },
  { name = "Pan", min = -100, max = 100, default = 0, unit = "%" },
}

local gl, gr = 1, 1

function slider()
  local g = 10 ^ (s[1] / 20)
  local angle = (s[2] / 100 + 1) * math.pi / 4
  gl, gr = g * math.cos(angle) * math.sqrt(2), g * math.sin(angle) * math.sqrt(2)
end

function sample(l, r)
  return l * gl, r * gr
end
)lua" },
        { "Tremolo.lua", R"lua(-- Tremolo: the level rises and falls with a sine.
name = "Tremolo"
category = "Modulation"
desc = "Classic amplitude tremolo"
sliders = {
  { name = "Rate", min = 0.1, max = 20, default = 5, unit = "Hz", log = true },
  { name = "Depth", min = 0, max = 100, default = 50, unit = "%" },
}

local phase, inc, depth = 0, 0, 0
local sin, twoPi = math.sin, 2 * math.pi

function slider()
  inc = s[1] / srate
  depth = s[2] / 100
end

function sample(l, r)
  local g = 1 - depth * (0.5 + 0.5 * sin(phase * twoPi))
  phase = phase + inc
  if phase >= 1 then phase = phase - 1 end
  return l * g, r * g
end
)lua" },
        { "Lowpass.lua", R"lua(-- Lowpass: a 12 dB/octave resonant filter (RBJ biquad), per channel.
name = "Lowpass"
category = "Filter"
desc = "Resonant low-pass filter"
sliders = {
  { name = "Cutoff", min = 20, max = 20000, default = 2000, unit = "Hz", log = true },
  { name = "Resonance", min = 0.5, max = 8, default = 0.71, unit = "Q" },
}

local b0, b1, b2, a1, a2 = 1, 0, 0, 0, 0
local x1l, x2l, y1l, y2l, x1r, x2r, y1r, y2r = 0, 0, 0, 0, 0, 0, 0, 0

function slider()
  local w = 2 * math.pi * math.min(s[1], srate * 0.45) / srate
  local alpha = math.sin(w) / (2 * s[2])
  local c = math.cos(w)
  local a0 = 1 + alpha
  b0, b1, b2 = (1 - c) / 2 / a0, (1 - c) / a0, (1 - c) / 2 / a0
  a1, a2 = -2 * c / a0, (1 - alpha) / a0
end

function sample(l, r)
  local yl = b0 * l + b1 * x1l + b2 * x2l - a1 * y1l - a2 * y2l
  x2l, x1l, y2l, y1l = x1l, l, y1l, yl
  local yr = b0 * r + b1 * x1r + b2 * x2r - a1 * y1r - a2 * y2r
  x2r, x1r, y2r, y1r = x1r, r, y1r, yr
  return yl, yr
end
)lua" },
        { "Bitcrusher.lua", R"lua(-- Bitcrusher: fewer bits and a lower sample rate.
name = "Bitcrusher"
category = "Lo-Fi"
desc = "Bit depth and sample-rate reduction"
sliders = {
  { name = "Bits", min = 1, max = 16, default = 8, step = 1 },
  { name = "Downsample", min = 1, max = 32, default = 4, step = 1, unit = "x" },
  { name = "Mix", min = 0, max = 100, default = 100, unit = "%" },
}

local levels, hold, count, heldL, heldR, wet = 128, 1, 0, 0, 0, 1
local floor = math.floor

function slider()
  levels = 2 ^ (s[1] - 1)
  hold = s[2]
  wet = s[3] / 100
end

function sample(l, r)
  if count <= 0 then
    heldL = floor(l * levels + 0.5) / levels
    heldR = floor(r * levels + 0.5) / levels
    count = hold
  end
  count = count - 1
  return l + (heldL - l) * wet, r + (heldR - r) * wet
end
)lua" },
        { "Stereo Width.lua", R"lua(-- Stereo Width: mid/side -- 0 % is mono, 100 % as it was, 200 % wider.
name = "Stereo Width"
category = "Stereo"
desc = "Narrow or widen the stereo image"
sliders = {
  { name = "Width", min = 0, max = 200, default = 100, unit = "%" },
}

local width = 1

function slider()
  width = s[1] / 100
end

function sample(l, r)
  local mid, side = (l + r) * 0.5, (l - r) * 0.5 * width
  return mid + side, mid - side
end
)lua" },
        { "Soft Clip.lua", R"lua(-- Soft Clip: drive into a tanh curve, then make up the level.
name = "Soft Clip"
category = "Saturation & Distortion"
desc = "Warm soft clipping"
sliders = {
  { name = "Drive", min = 0, max = 24, default = 6, unit = "dB" },
  { name = "Output", min = -24, max = 6, default = -3, unit = "dB" },
}

local drive, out = 1, 1
local tanh = function (x) local e = math.exp(2 * x); return (e - 1) / (e + 1) end

function slider()
  drive = 10 ^ (s[1] / 20)
  out = 10 ^ (s[2] / 20)
end

function sample(l, r)
  return tanh(l * drive) * out, tanh(r * drive) * out
end
)lua" },
    };
}

//==============================================================================
ScriptFXPlugin::ScriptFXPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();

    for (int i = 0; i < maxSliders; ++i)
    {
        const auto id = "s" + juce::String (i + 1);
        values[i].referTo (state, id, um, 0.5f);
        params[i] = addParam (id, "Slider " + juce::String (i + 1), { 0.0f, 1.0f },
                              [this, i] (float v) { return sliderText (i, i < sliders.size() ? sliders[i].fromNormalised (v) : v); },
                              [] (const juce::String& s) { return s.getFloatValue(); });
    }

    if (getCode().isEmpty())
    {
        state.setProperty ("code", newScriptTemplate(), nullptr);
        state.setProperty ("knobsToDefaults", true, nullptr);
    }

    for (int i = 0; i < maxSliders; ++i)
        params[i]->attachToCurrentValue (values[i]);

    compile();
}

ScriptFXPlugin::~ScriptFXPlugin()
{
    cancelPendingUpdate();
    notifyListenersOfDeletion();

    for (auto& p : params)
        p->detachFromCurrentValue();
}

juce::String ScriptFXPlugin::getName() const
{
    return scriptName.isNotEmpty() ? "Script: " + scriptName : juce::String (getPluginName());
}

void ScriptFXPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    if (v.hasProperty ("code"))
        state.setProperty ("code", v["code"], nullptr);

    for (int i = 0; i < maxSliders; ++i)
        if (v.hasProperty ("s" + juce::String (i + 1)))
            values[i] = (float) v["s" + juce::String (i + 1)];
}

void ScriptFXPlugin::setCode (const juce::String& code, juce::UndoManager* um)
{
    state.setProperty ("code", code, um);
}

void ScriptFXPlugin::loadFile (const juce::File& file)
{
    state.setProperty ("scriptFile", file.getFileName(), nullptr);

    // A new script: its knobs start at its own defaults.
    state.setProperty ("knobsToDefaults", true, nullptr);
    setCode (file.loadFileAsString(), nullptr);
}

void ScriptFXPlugin::valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id)
{
    Plugin::valueTreePropertyChanged (v, id);

    if (v == state && id == juce::Identifier ("code"))
        triggerAsyncUpdate();
}

void ScriptFXPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    if (std::abs (info.sampleRate - sampleRate) > 0.5)
    {
        sampleRate = info.sampleRate;

        if (juce::MessageManager::getInstance()->isThisTheMessageThread())
            compile();
        else
            triggerAsyncUpdate();
    }
}

juce::String ScriptFXPlugin::getError() const
{
    if (compileError.isNotEmpty())
        return compileError;

    const juce::ScopedLock sl (runErrorLock);
    return runError;
}

double ScriptFXPlugin::sliderValue (int index) const
{
    if (! juce::isPositiveAndBelow (index, sliders.size()))
        return 0.0;

    auto& s = sliders.getReference (index);
    return s.fromNormalised (params[index]->getCurrentValue());
}

juce::String ScriptFXPlugin::sliderText (int index, double value) const
{
    if (! juce::isPositiveAndBelow (index, sliders.size()))
        return juce::String (value, 2);

    auto& s = sliders.getReference (index);
    const bool whole = s.step >= 1.0 || std::abs (s.max - s.min) >= 100.0;
    auto text = whole ? juce::String (juce::roundToInt (value)) : juce::String (value, std::abs (value) < 10.0 ? 2 : 1);
    return s.unit.isNotEmpty() ? text + " " + s.unit : text;
}

//==============================================================================
void ScriptFXPlugin::compile()
{
    auto e = std::make_unique<Engine>();
    e->L = luaL_newstate();
    auto* L = e->L;
    compileError.clear();

    {
        const juce::ScopedLock sl (runErrorLock);
        runError.clear();
    }

    luaL_requiref (L, "_G", luaopen_base, 1);                lua_pop (L, 1);
    luaL_requiref (L, LUA_MATHLIBNAME, luaopen_math, 1);     lua_pop (L, 1);
    luaL_requiref (L, LUA_STRLIBNAME, luaopen_string, 1);    lua_pop (L, 1);
    luaL_requiref (L, LUA_TABLIBNAME, luaopen_table, 1);     lua_pop (L, 1);

    for (auto* unsafe : { "dofile", "loadfile", "load", "require", "print", "collectgarbage" })
    {
        lua_pushnil (L);
        lua_setglobal (L, unsafe);
    }

    lua_pushnumber (L, sampleRate);
    lua_setglobal (L, "srate");
    lua_newtable (L);
    lua_setglobal (L, "s");
    lua_sethook (L, watchdog, LUA_MASKCOUNT, 100000);
    setDeadline (L, 2000.0);

    const auto code = getCode().toStdString();
    juce::Array<Slider> found;
    juce::String foundName, foundDesc;

    auto fail = [&] (const juce::String& message)
    {
        compileError = message.isNotEmpty() ? message : juce::String ("the script failed");
        e.reset();
    };

    if (luaL_loadbuffer (L, code.data(), code.size(), "=script") != LUA_OK || lua_pcall (L, 0, 0, 0) != LUA_OK)
    {
        fail (lua_tostring (L, -1));
    }
    else
    {
        lua_getglobal (L, "name");
        foundName = lua_isstring (L, -1) ? juce::String (lua_tostring (L, -1)) : juce::String();
        lua_getglobal (L, "desc");
        foundDesc = lua_isstring (L, -1) ? juce::String (lua_tostring (L, -1)) : juce::String();
        lua_pop (L, 2);

        lua_getglobal (L, "sliders");

        if (lua_istable (L, -1))
        {
            const int n = juce::jmin ((int) lua_rawlen (L, -1), (int) maxSliders);

            for (int i = 1; i <= n; ++i)
            {
                lua_rawgeti (L, -1, i);

                if (lua_istable (L, -1))
                {
                    Slider s;
                    auto field = [&] (const char* key, double fallback)
                    {
                        lua_getfield (L, -1, key);
                        const auto v = lua_isnumber (L, -1) ? lua_tonumber (L, -1) : fallback;
                        lua_pop (L, 1);
                        return v;
                    };
                    auto text = [&] (const char* key)
                    {
                        lua_getfield (L, -1, key);
                        const juce::String v = lua_isstring (L, -1) ? lua_tostring (L, -1) : "";
                        lua_pop (L, 1);
                        return v;
                    };

                    s.name = text ("name");
                    s.unit = text ("unit");
                    s.min = field ("min", 0.0);
                    s.max = field ("max", 1.0);
                    s.step = field ("step", 0.0);
                    lua_getfield (L, -1, "log");
                    s.log = lua_toboolean (L, -1) != 0;
                    lua_pop (L, 1);

                    if (s.max <= s.min)
                        s.max = s.min + 1.0;

                    s.defaultValue = juce::jlimit (s.min, s.max, field ("default", s.min));

                    if (s.name.isEmpty())
                        s.name = "Slider " + juce::String (i);

                    found.add (s);
                }

                lua_pop (L, 1);
            }
        }

        lua_pop (L, 1);

        // A new script's knobs start at its defaults.
        if ((bool) state["knobsToDefaults"])
        {
            for (int i = 0; i < found.size(); ++i)
            {
                auto& s = found.getReference (i);
                params[i]->setParameter ((float) s.toNormalised (s.defaultValue), juce::sendNotification);
            }

            state.removeProperty ("knobsToDefaults", nullptr);
        }

        e->numSliders = found.size();

        for (int i = 0; i < found.size(); ++i)
            e->defs[i] = found[i];

        // s[1], s[2]... as the knobs are now; then init() and slider().
        lua_getglobal (L, "s");

        for (int i = 0; i < e->numSliders; ++i)
        {
            e->lastValues[i] = params[i]->getCurrentValue();
            lua_pushnumber (L, e->map (i, e->lastValues[i]));
            lua_rawseti (L, -2, i + 1);
        }

        e->sRef = luaL_ref (L, LUA_REGISTRYINDEX);
        e->sampleRef = functionRef (L, "sample");
        e->blockRef = functionRef (L, "block");
        e->sliderRef = functionRef (L, "slider");

        for (auto* fn : { "init", "slider" })
        {
            lua_getglobal (L, fn);

            if (lua_isfunction (L, -1))
            {
                if (lua_pcall (L, 0, 0, 0) != LUA_OK)
                {
                    fail (juce::String (fn) + "(): " + lua_tostring (L, -1));
                    break;
                }
            }
            else
            {
                lua_pop (L, 1);
            }
        }

        if (e != nullptr && e->sampleRef == LUA_NOREF)
            fail ("the script has no sample (l, r) function");

        if (e != nullptr)
            lua_gc (e->L, LUA_GCGEN, 0, 0);
    }

    sliders = found;
    scriptName = foundName.isNotEmpty() ? foundName : getFileName().upToLastOccurrenceOf (".", false, false);
    description = foundDesc;

    {
        const juce::SpinLock::ScopedLockType sl (engineLock);
        std::swap (engine, e);
        runFailed = false;
    }

    ++compileCount;
    // (The old engine, in e, goes here: off the audio thread.)
}

//==============================================================================
void ScriptFXPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || runFailed)
        return;

    const juce::SpinLock::ScopedTryLockType sl (engineLock);

    if (! sl.isLocked() || engine == nullptr)
        return;

    auto& e = *engine;
    auto* L = e.L;
    auto& buffer = *fc.destBuffer;

    // The knobs that moved go into s[] (slider() then runs before the samples).
    bool changed = false;
    lua_rawgeti (L, LUA_REGISTRYINDEX, e.sRef);

    for (int i = 0; i < e.numSliders; ++i)
    {
        const auto v = params[i]->getCurrentValue();

        if (v != e.lastValues[i])
        {
            e.lastValues[i] = v;
            lua_pushnumber (L, e.map (i, v));
            lua_rawseti (L, -2, i + 1);
            changed = true;
        }
    }

    lua_pop (L, 1);

    BlockArgs args { &e, buffer.getWritePointer (0, fc.bufferStartSample),
                     buffer.getNumChannels() > 1 ? buffer.getWritePointer (1, fc.bufferStartSample) : nullptr,
                     fc.bufferNumSamples, changed };

    setDeadline (L, 250.0);
    lua_pushcfunction (L, runBlock);
    lua_pushlightuserdata (L, &args);

    if (lua_pcall (L, 1, 0, 0) != LUA_OK)
    {
        {
            const juce::ScopedLock lock (runErrorLock);
            runError = juce::String (lua_tostring (L, -1));
        }

        lua_pop (L, 1);
        runFailed = true;
    }

    te::sanitiseValues (buffer, fc.bufferStartSample, fc.bufferNumSamples, 4.0f);
}

//==============================================================================
juce::File ScriptFXPlugin::getEffectsFolder()
{
    auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").getChildFile ("Effects");

    if (! folder.isDirectory())
    {
        folder.createDirectory();

        for (auto& [file, code] : examples)
            folder.getChildFile (file).replaceWithText (code);
    }

    return folder;
}

juce::Array<juce::File> ScriptFXPlugin::getEffectFiles()
{
    auto files = getEffectsFolder().findChildFiles (juce::File::findFiles, false, "*.lua");
    files.sort();
    return files;
}

juce::String ScriptFXPlugin::readGlobal (const juce::String& code, const juce::String& name)
{
    // name = "..." at the start of a line (what the browser lists, without running the script).
    const std::regex pattern ("^[ \\t]*" + name.toStdString() + "[ \\t]*=[ \\t]*[\"']([^\"']*)[\"']");

    for (auto& line : juce::StringArray::fromLines (code))
    {
        const auto text = line.toStdString();
        std::smatch m;

        if (std::regex_search (text, m, pattern))
            return juce::String (m[1].str());
    }

    return {};
}

juce::String ScriptFXPlugin::newScriptTemplate()
{
    return R"lua(-- A new Script FX. Each sample goes through sample(l, r); the knobs are in s[1], s[2]...
name = "My Effect"
category = "Utility"
desc = "What it does"
sliders = {
  { name = "Gain", min = -24, max = 24, default = 0, unit = "dB" },
}

local g = 1

function slider()          -- when a knob moves
  g = 10 ^ (s[1] / 20)
end

function sample(l, r)      -- every sample (srate is the sample rate)
  return l * g, r * g
end
)lua";
}

//==============================================================================
namespace
{
    // The script's editor: Lua with colours, Apply (Ctrl+Enter or Ctrl+S) puts it into the plugin
    // (one undo step), Save to File writes it to the Effects folder for the Plugin Browser.
    class ScriptEditorWindow : public juce::DocumentWindow
    {
    public:
        explicit ScriptEditorWindow (ScriptFXPlugin& p)
            : juce::DocumentWindow ("Script -- " + p.getName(), PT::panelBg, juce::DocumentWindow::closeButton), plugin (p)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new Content (*this), true);
            setResizable (true, false);
            setResizeLimits (480, 300, 2400, 1600);
            centreWithSize (760, 620);
            setVisible (true);
        }

        void closeButtonPressed() override   { juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<ScriptEditorWindow> (this)] { delete sp.getComponent(); }); }

        static void open (ScriptFXPlugin& p)
        {
            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* w = dynamic_cast<ScriptEditorWindow*> (juce::Desktop::getInstance().getComponent (i)); w != nullptr && &w->plugin == &p)
                    return w->toFront (true);

            new ScriptEditorWindow (p);   // (deletes itself when closed)
        }

    private:
        ScriptFXPlugin& plugin;

        struct Content : public juce::Component, private juce::Timer, private juce::KeyListener
        {
            explicit Content (ScriptEditorWindow& w) : window (w)
            {
                document.replaceAllContent (w.plugin.getCode());
                document.clearUndoHistory();
                editor.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.5f, juce::Font::plain)));
                editor.setTabSize (2, true);
                editor.setColour (juce::CodeEditorComponent::backgroundColourId, juce::Colour (0xff141517));
                editor.setColour (juce::CodeEditorComponent::defaultTextColourId, juce::Colour (0xffd8dadd));
                editor.setColour (juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour (0xff1c1d20));
                editor.setColour (juce::CodeEditorComponent::lineNumberTextId, juce::Colour (0xff6b6f75));
                editor.setColour (juce::CodeEditorComponent::highlightColourId, juce::Colour (0xff2f5d8a));
                editor.setColour (juce::CaretComponent::caretColourId, juce::Colours::white);

                juce::CodeEditorComponent::ColourScheme scheme;
                scheme.set ("Error", juce::Colour (0xffff6b6b));
                scheme.set ("Comment", juce::Colour (0xff6a9955));
                scheme.set ("Keyword", juce::Colour (0xff569cd6));
                scheme.set ("Operator", juce::Colour (0xffd4d4d4));
                scheme.set ("Identifier", juce::Colour (0xffdcdcaa));
                scheme.set ("Integer", juce::Colour (0xffb5cea8));
                scheme.set ("Float", juce::Colour (0xffb5cea8));
                scheme.set ("String", juce::Colour (0xffce9178));
                scheme.set ("Bracket", juce::Colour (0xffffd700));
                scheme.set ("Punctuation", juce::Colour (0xffd4d4d4));
                editor.setColourScheme (scheme);
                editor.addKeyListener (this);
                addAndMakeVisible (editor);

                for (auto* b : { &applyButton, &saveButton, &revertButton, &helpButton })
                    addAndMakeVisible (b);

                applyButton.setColour (juce::TextButton::buttonColourId, PT::toolSelected);
                applyButton.onClick = [this] { apply(); };
                saveButton.onClick = [this] { saveToFile(); };
                revertButton.onClick = [this] { document.replaceAllContent (window.plugin.getCode()); };
                helpButton.onClick = [this]
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Script FX",
                        "name, category, desc: how it shows.\n"
                        "sliders = { { name = \"Gain\", min = -24, max = 24, default = 0, unit = \"dB\" }, ... }  (up to 16 knobs;\n"
                        "  step = 1 for whole numbers, log = true for frequencies)\n\n"
                        "function init() -- when it starts or the sample rate (srate) changes\n"
                        "function slider() -- when a knob moves; the values are in s[1], s[2]...\n"
                        "function block(n) -- before each block of n samples\n"
                        "function sample(l, r) return l, r end -- every sample\n\n"
                        "Libraries: math, string, table. Keep sample() light: it runs 48,000+ times a second.\n"
                        "Ctrl+Enter (or Ctrl+S) applies; the knobs keep their places.");
                };

                status.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
                addAndMakeVisible (status);
                setSize (760, 620);
                startTimerHz (4);
            }

            ~Content() override   { editor.removeKeyListener (this); }

            void paint (juce::Graphics& g) override   { g.fillAll (PT::panelBg); }

            void resized() override
            {
                auto r = getLocalBounds();
                auto bar = r.removeFromBottom (40).reduced (8, 6);
                applyButton.setBounds (bar.removeFromLeft (150));
                bar.removeFromLeft (6);
                saveButton.setBounds (bar.removeFromLeft (110));
                bar.removeFromLeft (6);
                revertButton.setBounds (bar.removeFromLeft (80));
                helpButton.setBounds (bar.removeFromRight (40));
                bar.removeFromRight (8);
                status.setBounds (bar.withTrimmedLeft (10));
                editor.setBounds (r);
            }

            bool keyPressed (const juce::KeyPress& key, juce::Component*) override
            {
                if (key == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0)
                     || key == juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0))
                {
                    apply();
                    return true;
                }

                return false;
            }

            void apply()
            {
                auto& p = window.plugin;
                p.edit.getUndoManager().beginNewTransaction ("Edit Script");
                p.setCode (document.getAllContent(), &p.edit.getUndoManager());
            }

            void saveToFile()
            {
                apply();
                auto& p = window.plugin;
                auto name = p.getScriptName().isNotEmpty() ? p.getScriptName() : juce::String ("My Effect");
                chooser = std::make_shared<juce::FileChooser> ("Save Script FX", ScriptFXPlugin::getEffectsFolder().getChildFile (juce::File::createLegalFileName (name) + ".lua"), "*.lua");
                juce::Component::SafePointer<Content> sp (this);
                chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [sp] (const juce::FileChooser& fc)
                {
                    if (sp != nullptr && fc.getResult() != juce::File())
                    {
                        fc.getResult().withFileExtension ("lua").replaceWithText (sp->document.getAllContent());
                        sp->window.plugin.state.setProperty ("scriptFile", fc.getResult().withFileExtension ("lua").getFileName(), nullptr);
                    }
                });
            }

            void timerCallback() override
            {
                auto& p = window.plugin;
                const auto error = p.getError();
                const bool edited = document.getAllContent() != p.getCode();
                status.setColour (juce::Label::textColourId, error.isNotEmpty() ? juce::Colour (0xffff6b6b) : edited ? PT::soloLit : PT::fxLit);
                status.setText (error.isNotEmpty() ? error : edited ? juce::String ("edited -- Ctrl+Enter applies") : "running: " + p.getName(), juce::dontSendNotification);
                window.setName ("Script -- " + p.getName());
            }

            ScriptEditorWindow& window;
            juce::CodeDocument document;
            juce::LuaTokeniser tokeniser;
            juce::CodeEditorComponent editor { document, &tokeniser };
            juce::TextButton applyButton { "Apply  (Ctrl+Enter)" }, saveButton { "Save to File..." }, revertButton { "Revert" }, helpButton { "?" };
            juce::Label status;
            std::shared_ptr<juce::FileChooser> chooser;
        };
    };

    //==============================================================================
    // The plugin's window: a rack unit -- the script's screen (name, what it does, or the error)
    // and its buttons on the left, its knobs (as many as it declares) on the right.
    class ScriptFXEditor : public te::Plugin::EditorComponent, private juce::Timer
    {
    public:
        explicit ScriptFXEditor (ScriptFXPlugin& p)
            : plugin (p), look (HardwareStyle::makeLook (HardwareStyle::Look::Finish::charcoal, HardwareStyle::Look::Knob::console)),
              screen ([this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light) { drawScreen (g, r, light); }, juce::Colour (0xff7df0c8))
        {
            screen.signature = [this] { return plugin.getName() + plugin.getError() + plugin.getDescription(); };
            addAndMakeVisible (screen);

            for (auto* b : { &editButton, &openButton })
                addAndMakeVisible (b);

            editButton.onClick = [this] { ScriptEditorWindow::open (plugin); };
            openButton.onClick = [this] { showOpenMenu(); };
            rebuild();
            startTimerHz (20);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            Rack::drawRackUnit (g, getLocalBounds(), look, "SFX-1", "Script FX", juce::Colour (0xff3cc8a0));
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (Rack::earWidth, 0).reduced (16, 0).withTrimmedTop (40).withTrimmedBottom (12);
            auto left = r.removeFromLeft (240);
            auto buttons = left.removeFromBottom (26);
            editButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (2, 0));
            openButton.setBounds (buttons.reduced (2, 0));
            left.removeFromBottom (8);
            screen.setBounds (left);
            r.removeFromLeft (16);

            const int cols = juce::jmax (1, juce::jmin (8, knobs.size())), knobW = 100, knobH = 132;

            for (int i = 0; i < knobs.size(); ++i)
                knobs[i]->setBounds (r.getX() + (i % cols) * knobW, r.getY() + (i / cols) * knobH, knobW, knobH);
        }

    private:
        ScriptFXPlugin& plugin;
        HardwareStyle::Look look;
        Rack::Display screen;
        juce::TextButton editButton { "Edit Script..." }, openButton { "Open..." };
        juce::OwnedArray<Rack::Knob> knobs;
        int shownCompile = -1;

        void rebuild()
        {
            shownCompile = plugin.getCompileCount();
            knobs.clear();
            auto sliders = plugin.getSliders();

            for (int i = 0; i < sliders.size(); ++i)
            {
                Rack::Binding b;
                te::AutomatableParameter::Ptr param = plugin.params[i];
                auto s = sliders[i];
                b.get = [param] { return (double) param->getCurrentValue(); };
                b.set = [param] (double v) { param->setParameter ((float) v, juce::sendNotification); };
                b.begin = [param] { param->parameterChangeGestureBegin(); };
                b.end = [param] { param->parameterChangeGestureEnd(); };
                b.defaultValue = s.toNormalised (s.defaultValue);
                b.text = [this, i, s] (double v) { return plugin.sliderText (i, s.fromNormalised (v)); };

                auto* k = knobs.add (new Rack::Knob (std::move (b), s.name, look, HardwareStyle::capColourFor (s.name, juce::Colour (0xff3cc8a0)), 3));
                k->scaleText = [s] (double v)
                {
                    const auto value = s.fromNormalised (v);
                    return Rack::shortScale (std::abs (value) >= 100.0 || s.step >= 1.0 ? juce::String (juce::roundToInt (value)) : juce::String (value, 1));
                };
                addAndMakeVisible (k);
            }

            const int rows = juce::jmax (1, (knobs.size() + 7) / 8), cols = juce::jmax (4, juce::jmin (8, knobs.size()));
            setSize (2 * Rack::earWidth + 32 + 240 + 16 + cols * 100, juce::jmax (200, 52 + rows * 132 + 12));
            resized();
            repaint();
        }

        void drawScreen (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour light)
        {
            const auto error = plugin.getError();
            g.setColour (light);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 15.0f, juce::Font::bold)));
            g.drawText (plugin.getScriptName().isNotEmpty() ? plugin.getScriptName().toUpperCase() : juce::String ("SCRIPT"), r.removeFromTop (20.0f), juce::Justification::centredLeft, true);
            r.removeFromTop (4.0f);

            if (error.isNotEmpty())
            {
                g.setColour (juce::Colour (0xffff6b5a));
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::bold)));
                g.drawFittedText (error.startsWithIgnoreCase ("stopped") ? error : "STOPPED: " + error, r.toNearestInt(), juce::Justification::topLeft, 6, 0.9f);
                return;
            }

            g.setColour (light.withAlpha (0.8f));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.5f, juce::Font::plain)));
            g.drawFittedText (plugin.getDescription() + (plugin.getFileName().isNotEmpty() ? "\n\n" + plugin.getFileName() : juce::String()),
                              r.toNearestInt(), juce::Justification::topLeft, 6, 0.9f);
        }

        void showOpenMenu()
        {
            juce::PopupMenu m;
            auto files = ScriptFXPlugin::getEffectFiles();

            for (int i = 0; i < files.size(); ++i)
                m.addItem (i + 1, files[i].getFileNameWithoutExtension(), true, files[i].getFileName() == plugin.getFileName());

            m.addSeparator();
            m.addItem (1000, "New (an empty template)");
            m.addItem (1001, "Show Effects Folder");

            juce::Component::SafePointer<ScriptFXEditor> sp (this);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&openButton), [sp, files] (int r)
            {
                if (sp == nullptr || r == 0)
                    return;

                auto& p = sp->plugin;
                p.edit.getUndoManager().beginNewTransaction ("Open Script");

                if (r >= 1 && r <= files.size())
                    p.loadFile (files[r - 1]);
                else if (r == 1000)
                    p.setCode (ScriptFXPlugin::newScriptTemplate(), &p.edit.getUndoManager());
                else if (r == 1001)
                    ScriptFXPlugin::getEffectsFolder().startAsProcess();
            });
        }

        void timerCallback() override
        {
            if (plugin.getCompileCount() != shownCompile)
                rebuild();

            for (auto* k : knobs)
                k->refresh();
        }
    };
}

void ScriptFXPlugin::openScriptEditor()   { ScriptEditorWindow::open (*this); }

std::unique_ptr<te::Plugin::EditorComponent> ScriptFXPlugin::createEditor()
{
    return std::make_unique<ScriptFXEditor> (*this);
}

//==============================================================================
juce::String ScriptFXPlugin::test()
{
    juce::String r;
    initialise ({ te::TimePosition(), 48000.0, 512 });

    auto render = [this] (float in)
    {
        juce::AudioBuffer<float> b (2, 512);

        for (int i = 0; i < 512; ++i)
        {
            b.setSample (0, i, in * std::sin ((float) i * 0.05f));
            b.setSample (1, i, in * std::sin ((float) i * 0.05f));
        }

        const auto before = b.getRMSLevel (0, 0, 512);
        applyToBuffer (te::PluginRenderContext (&b, 0, 512, nullptr, 0.0, te::TimeRange(), false, false, false, false));
        return std::make_pair (before, b.getRMSLevel (0, 0, 512));
    };

    for (auto& file : getEffectFiles())
    {
        loadFile (file);
        compile();
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        auto [before, after] = render (0.5f);

        for (int i = 0; i < 93; ++i)   // (a second of audio, for the timing)
            render (0.5f);

        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
        r << getScriptName() << " (" << getSliders().size() << " knobs): "
          << (getError().isNotEmpty() ? "ERROR " + getError()
                                      : juce::String (juce::Decibels::gainToDecibels (after / juce::jmax (1.0e-9f, before)), 2) + " dB through it, "
                                          + juce::String (ms, 1) + " ms per second of stereo audio")
          << juce::newLine;
    }

    // A knob: Gain and Pan at +6 dB.
    loadFile (getEffectsFolder().getChildFile ("Gain and Pan.lua"));
    compile();
    params[0]->setParameter ((float) ((6.0 + 24.0) / 48.0), juce::dontSendNotification);
    auto [b1, a1] = render (0.5f);
    r << "Gain at " << sliderText (0, sliderValue (0)) << ": " << juce::String (juce::Decibels::gainToDecibels (a1 / b1), 2) << " dB" << juce::newLine;

    // A typo, a run-time error and an endless loop: each stops the script, the audio passes through.
    setCode ("function sample(l, r) return l *, r end", nullptr);
    compile();
    r << "a typo: " << getError() << juce::newLine;

    setCode ("function sample(l, r) return l * nothing.here, r end", nullptr);
    compile();
    auto [b2, a2] = render (0.5f);
    r << "a run-time error: " << getError() << " (audio " << (std::abs (a2 - b2) < 1.0e-6f ? "passes through" : "CHANGED") << ")" << juce::newLine;

    setCode ("function sample(l, r) while true do end end", nullptr);
    compile();
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    render (0.5f);
    r << "an endless loop: " << getError() << " (after " << juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) << " ms)" << juce::newLine;
    return r;
}
