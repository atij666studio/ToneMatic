#include "InstrumentPlayer.h"
#include "ui/HardwareStyle.h"
#include "SoundLibrary.h"
#include "pt/PTColours.h"

#define TSF_IMPLEMENTATION
#define TSF_STATIC
#include "../third_party/tinysoundfont/tsf.h"

const char* InstrumentPlayer::xmlTypeName = "tonematicInstruments";

//==============================================================================
// One loaded SoundFont, shared by every instance that plays it.
struct InstrumentPlayer::Font
{
    explicit Font (tsf* f, juce::File file) : master (f), source (std::move (file)) {}
    ~Font()   { tsf_close (master); }

    tsf* master;
    juce::File source;

    static std::shared_ptr<Font> get (const juce::File& file, juce::String& error)
    {
        static std::map<juce::String, std::weak_ptr<Font>> cache;
        const auto key = file.getFullPathName();

        if (auto existing = cache[key].lock())
            return existing;

        auto* loaded = tsf_load_filename (key.toRawUTF8());

        if (loaded == nullptr)
        {
            error = file.existsAsFile() ? file.getFileName() + " isn't a SoundFont (.sf2) ToneMatic can read."
                                        : "SoundFont not found: " + key;
            return {};
        }

        auto font = std::make_shared<Font> (loaded, file);
        cache[key] = font;
        return font;
    }
};

namespace
{
    const char* familyNames[] =
    {
        "Piano", "Chromatic Percussion", "Organ", "Guitar", "Bass", "Strings", "Ensemble", "Brass",
        "Reed", "Pipe", "Synth Lead", "Synth Pad", "Synth Effects", "World", "Percussive", "Sound Effects"
    };
}

juce::String InstrumentPlayer::familyOf (int bank, int program)
{
    return bank == 128 ? juce::String ("Drum Kits") : juce::String (familyNames[juce::jlimit (0, 15, program / 8)]);
}

juce::String InstrumentPlayer::familyFor (int bank, int program) const
{
    const auto family = state["family"].toString();
    return family.isNotEmpty() ? family : familyOf (bank, program);
}

juce::String InstrumentPlayer::loadSound (const juce::File& file, const juce::String& family, int bank, int program)
{
    if (auto error = loadSoundFont (file); error.isNotEmpty())
        return error;

    state.setProperty ("family", family, getUndoManager());
    const auto presets = getPresets();

    if (presets.isEmpty())
        return {};

    bool has = false;

    for (auto& p : presets)
        has = has || (p.bank == bank && p.program == program);

    if (has)
        choosePreset (bank, program);
    else
        choosePreset (presets.getFirst().bank, presets.getFirst().program);

    return {};
}

juce::String InstrumentPlayer::renderNote (const juce::File& sf2, int note, float velocity, double seconds,
                                           double rate, juce::AudioBuffer<float>& out)
{
    auto* font = tsf_load_filename (sf2.getFullPathName().toRawUTF8());

    if (font == nullptr)
        return "Couldn't read " + sf2.getFileName();

    tsf_set_output (font, TSF_STEREO_UNWEAVED, (int) rate, 0.0f);
    tsf_set_max_voices (font, 32);
    tsf_channel_set_presetindex (font, 0, 0);

    const int total = (int) (seconds * rate), block = 512;
    out.setSize (2, total);
    out.clear();
    juce::HeapBlock<float> scratch ((size_t) block * 2);
    tsf_channel_note_on (font, 0, note, velocity);

    for (int done = 0; done < total; done += block)
    {
        const int n = juce::jmin (block, total - done);

        if (done <= total / 2 && done + n > total / 2)
            tsf_channel_note_off (font, 0, note);

        tsf_render_float (font, scratch, n, 0);
        out.copyFrom (0, done, scratch.get(), n);
        out.copyFrom (1, done, scratch.get() + n, n);
    }

    tsf_close (font);
    return {};
}

juce::File InstrumentPlayer::getDefaultSoundFont()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile)
               .getSiblingFile ("Sounds").getChildFile ("GeneralUser-GS.sf2");
}

//==============================================================================
InstrumentPlayer::InstrumentPlayer (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();
    volumeValue.referTo (state, "volume", um, 0.0f);
    transposeValue.referTo (state, "transpose", um, 0.0f);

    volume = addParam ("volume", "Volume", { -36.0f, 12.0f },
                       [] (float v) { return juce::String (v, 1) + " dB"; },
                       [] (const juce::String& s) { return s.getFloatValue(); });
    volume->attachToCurrentValue (volumeValue);

    transpose = addParam ("transpose", "Transpose", { -24.0f, 24.0f, 1.0f },
                          [] (float v) { return (v > 0 ? "+" : "") + juce::String (juce::roundToInt (v)) + " st"; },
                          [] (const juce::String& s) { return s.getFloatValue(); });
    transpose->attachToCurrentValue (transposeValue);

    toneValue.referTo (state, "tone", um, 1.0f);
    tone = addParam ("tone", "Tone", { 0.0f, 1.0f },
                     [] (float v) { return v >= 0.995f ? juce::String ("Open") : juce::String (juce::roundToInt (v * 100.0f)) + " %"; },
                     [] (const juce::String& s) { return s.getFloatValue() / 100.0f; });
    tone->attachToCurrentValue (toneValue);

    roomValue.referTo (state, "room", um, 0.0f);
    room = addParam ("room", "Room", { 0.0f, 1.0f },
                     [] (float v) { return v <= 0.005f ? juce::String ("Dry") : juce::String (juce::roundToInt (v * 100.0f)) + " %"; },
                     [] (const juce::String& s) { return s.getFloatValue() / 100.0f; });
    room->attachToCurrentValue (roomValue);

    events.ensureSize (8192);
    loadSoundFont (getSoundFontFile());
}

InstrumentPlayer::~InstrumentPlayer()
{
    notifyListenersOfDeletion();
    volume->detachFromCurrentValue();
    transpose->detachFromCurrentValue();
    tone->detachFromCurrentValue();
    room->detachFromCurrentValue();
    replaceSynth (nullptr);
}

juce::File InstrumentPlayer::getSoundFontFile() const
{
    auto path = state["soundFont"].toString();
    return path.isNotEmpty() ? juce::File (path) : getDefaultSoundFont();
}

void InstrumentPlayer::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (auto* id : { "bank", "program", "soundFont", "family" })
        if (v.hasProperty (id))
            state.setProperty (id, v[id], nullptr);

    if (v.hasProperty ("volume"))    volumeValue = (float) v["volume"];
    if (v.hasProperty ("transpose")) transposeValue = (float) v["transpose"];
    if (v.hasProperty ("tone"))      toneValue = (float) v["tone"];
    if (v.hasProperty ("room"))      roomValue = (float) v["room"];

    loadSoundFont (getSoundFontFile());
}

juce::String InstrumentPlayer::loadSoundFont (const juce::File& file)
{
    juce::String error;
    auto loaded = Font::get (file, error);

    if (loaded == nullptr)
        return error;

    state.setProperty ("soundFont", file == getDefaultSoundFont() ? juce::String() : file.getFullPathName(), nullptr);
    replaceSynth (loaded);
    return {};
}

void InstrumentPlayer::replaceSynth (std::shared_ptr<Font> newFont)
{
    tsf* fresh = nullptr;

    if (newFont != nullptr && (fresh = tsf_copy (newFont->master)) != nullptr)
    {
        tsf_set_output (fresh, TSF_STEREO_UNWEAVED, (int) sampleRate, 0.0f);
        tsf_set_max_voices (fresh, 96);        // allocated now, not while playing
        tsf_channel_set_presetindex (fresh, 0, 0);
    }

    tsf* old = nullptr;
    {
        const juce::SpinLock::ScopedLockType sl (synthLock);
        old = synth;
        synth = fresh;
    }

    if (old != nullptr)
        tsf_close (old);

    font = std::move (newFont);   // after the old copy is closed: it shares the font's data

    if (synth != nullptr)
        applyPresetToSynth();
}

juce::Array<InstrumentPlayer::PresetInfo> InstrumentPlayer::getPresets() const
{
    juce::Array<PresetInfo> presets;

    if (font == nullptr)
        return presets;

    for (int i = 0; i < tsf_get_presetcount (font->master); ++i)
    {
        auto& p = font->master->presets[i];
        presets.add ({ juce::String (tsf_get_presetname (font->master, i)).trim(), (int) p.bank, (int) p.preset, i });
    }

    std::sort (presets.begin(), presets.end(), [] (auto& a, auto& b)
    {
        return a.bank != b.bank ? a.bank < b.bank : a.program < b.program;
    });

    return presets;
}

void InstrumentPlayer::choosePreset (int bank, int program)
{
    state.setProperty ("bank", bank, getUndoManager());
    state.setProperty ("program", program, getUndoManager());
    applyPresetToSynth();
}

void InstrumentPlayer::applyPresetToSynth()
{
    if (font == nullptr)
        return;

    int index = tsf_get_presetindex (font->master, getBank(), getProgram());

    if (index < 0) index = tsf_get_presetindex (font->master, 0, getProgram());   // a variation bank this font lacks
    if (index < 0) index = 0;

    const juce::SpinLock::ScopedLockType sl (synthLock);

    if (synth != nullptr)
    {
        tsf_channel_sounds_off_all (synth, 0);
        tsf_channel_set_presetindex (synth, 0, index);
    }
}

juce::String InstrumentPlayer::getPresetName() const
{
    if (font == nullptr)
        return "No SoundFont";

    auto index = tsf_get_presetindex (font->master, getBank(), getProgram());
    return index >= 0 ? juce::String (tsf_get_presetname (font->master, index)).trim() : juce::String ("(none)");
}

//==============================================================================
void InstrumentPlayer::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    scratch.setSize (2, juce::jmax (info.blockSizeSamples, 4096));
    reverb.setSampleRate (sampleRate);
    reverb.reset();
    toneState[0] = toneState[1] = 0.0f;

    const juce::SpinLock::ScopedLockType sl (synthLock);

    if (synth != nullptr)
        tsf_set_output (synth, TSF_STEREO_UNWEAVED, (int) sampleRate, 0.0f);
}

void InstrumentPlayer::reset()
{
    const juce::SpinLock::ScopedLockType sl (synthLock);

    if (synth != nullptr)
        tsf_channel_sounds_off_all (synth, 0);

    reverb.reset();
}

void InstrumentPlayer::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& out = *fc.destBuffer;
    out.clear (fc.bufferStartSample, fc.bufferNumSamples);

    const juce::SpinLock::ScopedTryLockType sl (synthLock);

    if (! sl.isLocked() || synth == nullptr)
        return;

    // Track MIDI and the on-screen keyboard, in time order.
    events.clear();

    if (fc.bufferForMidiMessages != nullptr)
    {
        if (fc.bufferForMidiMessages->isAllNotesOff)
            tsf_channel_note_off_all (synth, 0);

        for (auto& m : *fc.bufferForMidiMessages)
            events.addEvent (m, juce::jlimit (0, fc.bufferNumSamples - 1, juce::roundToInt (m.getTimeStamp() * sampleRate)));
    }

    keyboardState.processNextMidiBuffer (events, 0, fc.bufferNumSamples, true);

    const int shift = juce::roundToInt (transpose->getCurrentValue());
    const float gain = juce::Decibels::decibelsToGain (volume->getCurrentValue());
    int done = 0;

    auto renderTo = [&] (int end)
    {
        while (done < end)
        {
            const int n = juce::jmin (end - done, scratch.getNumSamples());
            tsf_render_float (synth, scratch.getWritePointer (0), n, 0);   // unweaved: n left, then n right

            const float* rendered = scratch.getReadPointer (0);

            for (int ch = 0; ch < juce::jmin (2, out.getNumChannels()); ++ch)
                out.addFrom (ch, fc.bufferStartSample + done, rendered + ch * n, n, gain);

            done += n;
        }
    };

    for (const auto meta : events)
    {
        renderTo (meta.samplePosition);
        const auto m = meta.getMessage();

        if (m.isNoteOn())
        {
            soundingAs[m.getNoteNumber()] = juce::jlimit (0, 127, m.getNoteNumber() + shift);
            tsf_channel_note_on (synth, 0, soundingAs[m.getNoteNumber()], m.getFloatVelocity());
        }
        else if (m.isNoteOff())
        {
            tsf_channel_note_off (synth, 0, soundingAs[m.getNoteNumber()]);
        }
        else if (m.isPitchWheel())
            tsf_channel_set_pitchwheel (synth, 0, m.getPitchWheelValue());
        else if (m.isAllNotesOff())
            tsf_channel_note_off_all (synth, 0);
        else if (m.isAllSoundOff())
            tsf_channel_sounds_off_all (synth, 0);
        else if (m.isController())
            tsf_channel_midi_control (synth, 0, m.getControllerNumber(), m.getControllerValue());
    }

    renderTo (fc.bufferNumSamples);

    // Tone: a gentle low-pass, 20 kHz (open) down to 1.2 kHz.
    const float toneAmount = tone->getCurrentValue();

    if (toneAmount < 0.995f)
    {
        const float cutoff = 1200.0f * std::pow (20000.0f / 1200.0f, toneAmount);
        const float a = std::exp (-juce::MathConstants<float>::twoPi * cutoff / (float) sampleRate);

        for (int ch = 0; ch < juce::jmin (2, out.getNumChannels()); ++ch)
        {
            auto* d = out.getWritePointer (ch, fc.bufferStartSample);
            float y = toneState[ch];

            for (int i = 0; i < fc.bufferNumSamples; ++i)
                d[i] = y = (1.0f - a) * d[i] + a * y;

            toneState[ch] = y;
        }
    }

    // Room: a hall around the instrument (Logic's instrument patches come with their own).
    if (const float wet = room->getCurrentValue(); wet > 0.005f && out.getNumChannels() >= 2)
    {
        juce::Reverb::Parameters p;
        p.roomSize = 0.55f + wet * 0.35f;
        p.damping = 0.45f;
        p.wetLevel = wet * 0.45f;
        p.dryLevel = 1.0f - wet * 0.25f;
        p.width = 1.0f;
        reverb.setParameters (p);
        reverb.processStereo (out.getWritePointer (0, fc.bufferStartSample), out.getWritePointer (1, fc.bufferStartSample), fc.bufferNumSamples);
    }
}

//==============================================================================
namespace
{
    // The cabinet a sound's family is built into -- what a real instrument of
    // that kind looks like: a grand in black lacquer between wooden cheeks, a
    // tonewheel organ in oxblood, a cream guitar amp, a bass rig in tolex...
    struct Cabinet
    {
        const char* model;
        HardwareStyle::Look look;
        juce::Colour accent;
    };

    Cabinet cabinetFor (const juce::String& family)
    {
        using F = HardwareStyle::Look::Finish;
        using K = HardwareStyle::Look::Knob;
        auto make = [] (const char* model, F f, K k, bool wood, juce::uint32 accent)
        {
            return Cabinet { model, HardwareStyle::makeLook (f, k, wood), juce::Colour (accent) };
        };

        if (family == "Piano")                return make ("Studio Grand",    F::anodised,    K::machined,    true,  0xffd9b45c);
        if (family == "Chromatic Percussion") return make ("Mallets",         F::cream,       K::console,     true,  0xffb5602c);
        if (family == "Organ")                return make ("Tonewheel Organ", F::oxblood,     K::chickenHead, true,  0xfff0dcb0);
        if (family == "Guitar")               return make ("Studio Guitar",   F::cream,       K::chickenHead, false, 0xffa8402a);
        if (family == "Bass")                 return make ("Studio Bass",     F::charcoal,    K::chickenHead, false, 0xff5aa8e6);
        if (family == "Strings")              return make ("Studio Strings",  F::anodised,    K::ribbed,      true,  0xffcf9a5a);
        if (family == "Ensemble")             return make ("Ensemble",        F::hammertone,  K::ribbed,      true,  0xffe8d6a0);
        if (family == "Brass")                return make ("Studio Horns",    F::brushed,     K::machined,    false, 0xffb8862a);
        if (family == "Reed")                 return make ("Woodwinds",       F::olive,       K::ribbed,      true,  0xfff0e2b8);
        if (family == "Pipe")                 return make ("Flutes",          F::powderBlue,  K::console,     false, 0xff24506e);
        if (family == "Synth Lead")           return make ("Lead Synth",      F::blueGrey,    K::machined,    true,  0xff7fe0ff);
        if (family == "Synth Pad")            return make ("Pad Synth",       F::anodised,    K::machined,    true,  0xffb48cff);
        if (family == "Synth Effects")        return make ("FX Synth",        F::anodised,    K::ribbed,      false, 0xff6ef0b0);
        if (family == "World")                return make ("World",           F::pedalOrange, K::chickenHead, true,  0xff2a1a10);
        if (family == "Percussive")           return make ("Percussion",      F::hammertone,  K::console,     false, 0xfff2c24e);
        if (family == "Drum Kits")            return make ("Drum Kits",       F::charcoal,    K::machined,    false, 0xffffb02e);
        return make ("Sound FX", F::charcoal, K::console, false, 0xff9fd0a0);
    }

    juce::String shortFamilyName (const juce::String& family)
    {
        static const std::pair<const char*, const char*> names[] =
        {
            { "Chromatic Percussion", "Mallets" }, { "Synth Lead", "Lead" }, { "Synth Pad", "Pad" },
            { "Synth Effects", "Synth FX" }, { "Sound Effects", "Sound FX" },
        };

        for (auto& [full, shortName] : names)
            if (family == full)
                return shortName;

        return family;
    }

    const juce::Colour lcdText (0xffffb547), lcdGlass (0xff0b0d0c);

    // An 88-key keyboard drawn like a real one: ivory keys with a lip at the
    // front, black keys with a bevelled top, a felt strip behind them.
    class RealKeyboard : public juce::MidiKeyboardComponent
    {
    public:
        using juce::MidiKeyboardComponent::MidiKeyboardComponent;

        void drawWhiteNote (int note, juce::Graphics& g, juce::Rectangle<float> area, bool down, bool over, juce::Colour, juce::Colour) override
        {
            auto key = area.reduced (0.5f, 0.0f);
            const float lip = down ? 2.0f : 5.0f;
            auto face = key.withTrimmedBottom (lip);

            g.setGradientFill (juce::ColourGradient (down ? juce::Colour (0xffded7c8) : juce::Colour (0xfffbf8f1), 0.0f, face.getY(),
                                                     down ? juce::Colour (0xffcbc3b2) : juce::Colour (0xffe9e3d6), 0.0f, face.getBottom(), false));
            g.fillRect (face);

            if (over && ! down)
            {
                g.setColour (juce::Colours::white.withAlpha (0.25f));
                g.fillRect (face);
            }

            // The front lip, and the shadow at the back of the key.
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffcfc7b6), 0.0f, face.getBottom(), juce::Colour (0xff9e9686), 0.0f, key.getBottom(), false));
            g.fillRect (key.withTop (face.getBottom()));
            g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.28f), 0.0f, key.getY(),
                                                     juce::Colours::transparentBlack, 0.0f, key.getY() + 10.0f, false));
            g.fillRect (face.withHeight (10.0f));

            g.setColour (juce::Colour (0xff6d675c));
            g.drawVerticalLine (juce::roundToInt (area.getRight()) - 1, area.getY(), area.getBottom());

            if (note % 12 == 0 && area.getWidth() > 10.0f)   // the Cs marked, as on a stage piano
            {
                g.setColour (juce::Colour (0xff8a8478));
                g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
                g.drawText ("C" + juce::String (note / 12 - 1), face.removeFromBottom (14.0f), juce::Justification::centred);
            }
        }

        void drawBlackNote (int, juce::Graphics& g, juce::Rectangle<float> area, bool down, bool over, juce::Colour) override
        {
            auto key = area.reduced (area.getWidth() * 0.06f, 0.0f);

            g.setColour (juce::Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (key.translated (1.5f, 2.0f), 2.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1f1f22), 0.0f, key.getY(), juce::Colour (0xff050506), 0.0f, key.getBottom(), false));
            g.fillRoundedRectangle (key, 2.0f);

            // The top face: shorter when pressed, lit along its front edge.
            auto top = key.reduced (key.getWidth() * 0.14f, 0.0f).withTrimmedBottom (down ? key.getHeight() * 0.06f : key.getHeight() * 0.13f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (over ? 0xff3e3e44 : 0xff2e2e33), 0.0f, top.getY(),
                                                     juce::Colour (0xff141416), 0.0f, top.getBottom(), false));
            g.fillRoundedRectangle (top, 1.5f);
            g.setColour (juce::Colours::white.withAlpha (down ? 0.08f : 0.22f));
            g.fillRect (top.withY (top.getBottom() - 1.5f).withHeight (1.5f).reduced (1.0f, 0.0f));
            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.fillRect (top.withWidth (1.0f).translated (1.0f, 0.0f));
        }
    };

    class InstrumentEditor : public te::Plugin::EditorComponent,
                             private juce::ListBoxModel,
                             private juce::Timer
    {
    public:
        explicit InstrumentEditor (InstrumentPlayer& p) : plugin (p)
        {
            presets = plugin.getPresets();
            rebuildFamilies();

            soundList.setModel (this);
            soundList.setRowHeight (21);
            soundList.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
            soundList.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
            soundList.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, lcdText.withAlpha (0.45f));
            addAndMakeVisible (soundList);

            for (auto* b : { &loadButton, &defaultButton })
            {
                b->setLookAndFeel (&keys);
                addAndMakeVisible (b);
            }

            loadButton.setTooltip ("Play any SoundFont (.sf2) -- pianos, orchestras, whole sound sets");
            loadButton.onClick = [this] { browse(); };
            defaultButton.setTooltip ("Sampled instruments: real pianos, basses, guitars, organs, sax, drums -- and the General MIDI sets");
            defaultButton.onClick = [this] { showLibrary(); };

            addKnob ("Volume", plugin.volume);
            addKnob ("Tone", plugin.tone);
            addKnob ("Room", plugin.room);
            addKnob ("Transpose", plugin.transpose);

            keyboard.setAvailableRange (21, 108);   // all 88
            keyboard.setScrollButtonsVisible (false);
            keyboard.setBlackNoteLengthProportion (0.62f);
            keyboard.setColour (juce::MidiKeyboardComponent::shadowColourId, juce::Colours::transparentBlack);
            keyboard.setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colours::transparentBlack);
            keyboard.setWantsKeyboardFocus (false);
            addAndMakeVisible (keyboard);

            setSize (900, 580);
            selectCurrent();
            timerCallback();
            startTimerHz (10);
        }

        ~InstrumentEditor() override
        {
            soundList.setModel (nullptr);

            for (auto* b : familyKeys) b->setLookAndFeel (nullptr);
            for (auto* b : { &loadButton, &defaultButton }) b->setLookAndFeel (nullptr);
            for (auto& k : knobs) k->slider.setLookAndFeel (nullptr);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            const auto cab = cabinet();
            HardwareStyle::drawFaceplate (g, getLocalBounds(), cab.look);
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight), cab.model,
                                          "ToneMatic Instruments", cab.accent, cab.look);

            // The display: the sound's name over the list of its family's sounds.
            auto lcd = lcdArea.toFloat();
            HardwareStyle::drawDisplayWindow (g, lcd, lcdGlass);
            auto text = lcd.reduced (12.0f, 8.0f);
            g.setColour (lcdText);
            g.setFont (juce::FontOptions (21.0f, juce::Font::bold));
            g.drawFittedText (plugin.getPresetName(), text.removeFromTop (26.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);
            g.setColour (lcdText.withAlpha (0.6f));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
            g.drawFittedText (plugin.getFamily().toUpperCase() + "   "
                                  + juce::String (plugin.getBank()) + ":" + juce::String (plugin.getProgram() + 1) + "   "
                                  + plugin.getSoundFontFile().getFileNameWithoutExtension()
                                  + (presets.isEmpty() ? "   (couldn't load -- Load SoundFont...)" : juce::String()),
                              text.removeFromTop (16.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);
            g.setColour (lcdText.withAlpha (0.18f));
            g.fillRect (text.removeFromTop (4.0f).withHeight (1.0f));

            g.setColour (cab.look.ink.withAlpha (0.8f));
            g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)).withExtraKerningFactor (0.2f));
            g.drawText ("SOUNDS", familyCaption, juce::Justification::centredLeft);

            // The keybed: a dark slot with a strip of red felt behind the keys.
            auto bed = keyboard.getBounds().toFloat().expanded (6.0f, 8.0f).withTrimmedBottom (2.0f);
            g.setColour (juce::Colours::black.withAlpha (0.85f));
            g.fillRoundedRectangle (bed, 4.0f);
            g.setColour (juce::Colours::white.withAlpha (cab.look.isLight() ? 0.4f : 0.08f));
            g.drawRoundedRectangle (bed.translated (0.0f, 1.0f), 4.0f, 1.0f);
            g.setColour (juce::Colour (0xff7a1c22));
            g.fillRect (keyboard.getBounds().toFloat().withHeight (3.0f).translated (0.0f, -4.0f));
        }

        void resized() override
        {
            const int cheek = cabinet().look.woodCheeks ? (int) HardwareStyle::woodCheekWidth : 0;
            auto r = getLocalBounds().reduced (24 + cheek, 0);

            auto header = r.removeFromTop (HardwareStyle::panelHeaderHeight);
            loadButton.setBounds (header.removeFromRight (140).withSizeKeepingCentre (140, 28).translated (0, -2));
            header.removeFromRight (6);
            defaultButton.setBounds (header.removeFromRight (80).withSizeKeepingCentre (80, 28).translated (0, -2));

            r.removeFromTop (12);
            r.removeFromBottom (18);
            keyboard.setBounds (r.removeFromBottom (118).reduced (6, 0));
            keyboard.setKeyWidth ((float) keyboard.getWidth() / 52.0f);   // 52 white keys
            r.removeFromBottom (14);

            auto knobRow = r.removeFromBottom (112);
            r.removeFromBottom (10);

            lcdArea = r.removeFromLeft (420);
            soundList.setBounds (lcdArea.reduced (6, 0).withTrimmedTop (58).withTrimmedBottom (6));
            r.removeFromLeft (20);

            familyCaption = r.removeFromTop (14);
            r.removeFromTop (4);
            const int cols = 3, rows = juce::jmax (1, (familyKeys.size() + cols - 1) / cols);

            for (int i = 0; i < familyKeys.size(); ++i)
                familyKeys[i]->setBounds (r.getX() + (i % cols) * (r.getWidth() / cols), r.getY() + (i / cols) * (r.getHeight() / rows),
                                          r.getWidth() / cols - 4, juce::jmin (34, r.getHeight() / rows - 3));

            const int w = knobRow.getWidth() / juce::jmax (1, (int) knobs.size());

            for (auto& k : knobs)
            {
                auto cell = knobRow.removeFromLeft (w).withSizeKeepingCentre (110, knobRow.getHeight());
                k->caption.setBounds (cell.removeFromBottom (16));
                k->readout.setBounds (cell.removeFromBottom (18).withSizeKeepingCentre (64, 16));
                k->slider.setBounds (cell);
            }
        }

    private:
        InstrumentPlayer& plugin;
        juce::Array<InstrumentPlayer::PresetInfo> presets;
        juce::StringArray families;
        juce::Array<int> shown;   // indexes into presets for the chosen family
        juce::String shownFamily;
        juce::ListBox soundList;
        juce::OwnedArray<juce::TextButton> familyKeys;
        juce::TextButton loadButton { "Load SoundFont..." }, defaultButton { "Library" };
        HardwareStyle::KeysLookAndFeel keys;
        HardwareStyle::KnobLookAndFeel knobLook;
        RealKeyboard keyboard { plugin.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard };
        juce::Rectangle<int> lcdArea, familyCaption;
        std::unique_ptr<juce::FileChooser> chooser;
        bool updating = false;

        struct Knob
        {
            juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox };
            juce::Label caption, readout;
            te::AutomatableParameter::Ptr param;
        };

        std::vector<std::unique_ptr<Knob>> knobs;

        Cabinet cabinet() const   { return cabinetFor (plugin.getFamily()); }

        void addKnob (const juce::String& name, te::AutomatableParameter::Ptr param)
        {
            auto k = std::make_unique<Knob>();
            auto* raw = k.get();
            k->param = param;
            k->slider.setName (name);
            k->slider.setLookAndFeel (&knobLook);
            const auto range = param->getValueRange();
            k->slider.setRange (range.getStart(), range.getEnd(), name == "Transpose" ? 1.0 : 0.0);
            k->slider.setDoubleClickReturnValue (true, name == "Tone" ? 1.0 : 0.0);   // (the defaults: open, 0 dB, dry, no shift)
            k->slider.setValue (param->getCurrentValue(), juce::dontSendNotification);
            k->slider.onValueChange = [raw] { raw->param->setParameter ((float) raw->slider.getValue(), juce::sendNotification); };
            k->slider.onDragStart = [raw] { raw->param->parameterChangeGestureBegin(); };
            k->slider.onDragEnd = [raw] { raw->param->parameterChangeGestureEnd(); };
            k->caption.setText (name.toUpperCase(), juce::dontSendNotification);
            addAndMakeVisible (k->slider);
            addAndMakeVisible (k->caption);
            addAndMakeVisible (k->readout);
            knobs.push_back (std::move (k));
        }

        // The panel's finish, knobs and printing follow the sound's family.
        void applyCabinet()
        {
            const auto cab = cabinet();
            knobLook.look = cab.look;
            knobLook.accent = cab.accent;

            for (auto& k : knobs)
            {
                HardwareStyle::styleCaption (k->caption, cab.look);
                HardwareStyle::styleReadout (k->readout, lcdText);
                k->slider.repaint();
            }

            for (auto* b : familyKeys)
                b->getProperties().set ("ledColour", (juce::int64) lcdText.getARGB());

            resized();
            repaint();
        }

        void rebuildFamilies()
        {
            for (auto* b : familyKeys) b->setLookAndFeel (nullptr);
            familyKeys.clear();
            families.clear();

            for (auto& pr : presets)
                families.addIfNotAlreadyThere (plugin.familyFor (pr.bank, pr.program));

            for (auto& family : families)
            {
                auto* b = familyKeys.add (new juce::TextButton (shortFamilyName (family)));
                b->setLookAndFeel (&keys);
                b->setTooltip (family);
                b->onClick = [this, family] { showFamily (family); };
                addAndMakeVisible (b);
            }
        }

        void timerCallback() override
        {
            for (auto& k : knobs)
            {
                if (! k->slider.isMouseButtonDown())
                    k->slider.setValue (k->param->getCurrentValue(), juce::dontSendNotification);

                k->readout.setText (k->param->getCurrentValueAsString(), juce::dontSendNotification);
            }
        }

        // The sound list (this editor is its model).
        int getNumRows() override   { return shown.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, shown.size()))
                return;

            auto& p = presets.getReference (shown[row]);

            if (selected)
            {
                g.setColour (lcdText.withAlpha (0.85f));
                g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 1.0f, (float) w - 4.0f, (float) h - 2.0f), 2.0f);
            }

            g.setColour (selected ? lcdGlass : lcdText.withAlpha (0.88f));
            g.setFont (juce::FontOptions (13.0f, selected ? juce::Font::bold : juce::Font::plain));
            g.drawText (p.name, 10, 0, w - 80, h, juce::Justification::centredLeft, true);
            g.setColour (selected ? lcdGlass.withAlpha (0.7f) : lcdText.withAlpha (0.45f));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::plain)));
            g.drawText (juce::String (p.bank) + ":" + juce::String (p.program + 1), w - 70, 0, 62, h, juce::Justification::centredRight);
        }

        void selectedRowsChanged (int row) override
        {
            if (juce::isPositiveAndBelow (row, shown.size()) && ! updating)
            {
                auto& p = presets.getReference (shown[row]);
                plugin.choosePreset (p.bank, p.program);
                applyCabinet();
                litFamily();
            }
        }

        // The family on show lit; the playing sound's family marked when it's another.
        void litFamily()
        {
            const auto current = plugin.getFamily();

            for (int i = 0; i < familyKeys.size(); ++i)
            {
                familyKeys[i]->getProperties().set ("lit", families[i] == shownFamily);
                familyKeys[i]->setButtonText (shortFamilyName (families[i]) + (families[i] == current && current != shownFamily ? " *" : ""));
                familyKeys[i]->repaint();
            }
        }

        void showFamily (const juce::String& family)
        {
            shownFamily = family;
            shown.clearQuick();

            for (int i = 0; i < presets.size(); ++i)
                if (plugin.familyFor (presets[i].bank, presets[i].program) == family)
                    shown.add (i);

            updating = true;
            soundList.updateContent();
            soundList.deselectAllRows();

            for (int i = 0; i < shown.size(); ++i)
                if (presets[shown[i]].bank == plugin.getBank() && presets[shown[i]].program == plugin.getProgram())
                    soundList.selectRow (i);

            updating = false;
            soundList.repaint();
            litFamily();
        }

        void selectCurrent()
        {
            const auto family = plugin.getFamily();
            showFamily (families[juce::jmax (0, families.indexOf (family))]);
            applyCabinet();
        }

        void showLibrary()
        {
            juce::PopupMenu m;
            m.addSectionHeader ("General MIDI sets (every instrument)");
            m.addItem ("GeneralUser GS (comes with ToneMatic)", [this] { load (InstrumentPlayer::getDefaultSoundFont()); });

            if (auto* gm = SoundLibrary::find ("MuseScore General"); gm != nullptr && SoundLibrary::isInstalled (*gm))
                m.addItem ("MuseScore General (fuller)", [this, f = SoundLibrary::getFile (*gm)] { load (f); });

            juce::String lastFamily;

            for (auto& s : SoundLibrary::sounds())
            {
                if (juce::String (s.family).isEmpty() || ! SoundLibrary::isInstalled (s))
                    continue;

                if (lastFamily != juce::String (s.family))
                    m.addSectionHeader (shortFamilyName (lastFamily = s.family));

                m.addItem (s.name, true, plugin.getSoundFontFile() == SoundLibrary::getFile (s), [this, &s]
                {
                    load (SoundLibrary::getFile (s), s.family);
                });
            }

            m.addSeparator();

            if (! SoundLibrary::allInstalled())
                m.addItem ("Get the Sound Library (about " + juce::String (SoundLibrary::missingMegabytes()) + " MB, free)...", [this]
                {
                    SoundLibrary::installAllAsync ([sp = juce::Component::SafePointer<InstrumentEditor> (this)] (const juce::String& error)
                    {
                        if (error.isNotEmpty())
                            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Sound Library", error);
                        else if (sp != nullptr)
                            sp->showLibrary();
                    });
                });

            m.addItem ("Credits and Licences...", []
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Sound Library", SoundLibrary::getCredits());
            });
            m.addItem ("Open the Library Folder", [] { SoundLibrary::getFolder().createDirectory(); SoundLibrary::getFolder().startAsProcess(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (defaultButton));
        }

        void load (const juce::File& f, const juce::String& family = {})
        {
            if (auto error = plugin.loadSound (f, family, family.isEmpty() ? plugin.getBank() : -1, plugin.getProgram()); error.isNotEmpty())
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "ToneMatic Instruments", error);
                return;
            }

            presets = plugin.getPresets();
            rebuildFamilies();
            selectCurrent();
        }

        void browse()
        {
            chooser = std::make_unique<juce::FileChooser> ("Load a SoundFont", plugin.getSoundFontFile().getParentDirectory(), "*.sf2");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [sp = juce::Component::SafePointer<InstrumentEditor> (this)] (const juce::FileChooser& fc)
            {
                if (sp != nullptr && fc.getResult().existsAsFile())
                    sp->load (fc.getResult());
            });
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> InstrumentPlayer::createEditor()
{
    return std::make_unique<InstrumentEditor> (*this);
}
