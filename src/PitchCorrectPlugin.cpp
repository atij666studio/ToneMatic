#include "PitchCorrectPlugin.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"
#include "../third_party/tracktion_engine/modules/tracktion_engine/3rd_party/signalsmith-stretch/signalsmith-stretch.h"

const char* PitchCorrectPlugin::xmlTypeName = "tonematicTune";

namespace
{
    // Scales as the semitones (from the key) they allow, bit n = n semitones up.
    constexpr int scaleMasks[] =
    {
        0xfff,                                                           // Chromatic
        (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),  // Major
        (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),  // Minor
        (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 11),  // Harmonic Minor
        (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7) | (1 << 9),            // Major Pentatonic
        (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),           // Minor Pentatonic
        (1 << 0) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 7) | (1 << 10), // Blues
    };

    constexpr float minVoiceHz = 60.0f, maxVoiceHz = 1500.0f;

    float toMidi (float hz)   { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }
}

// Signalsmith Stretch, run at 1:1 time as a pitch shifter, with its own
// output buffer (it reads input lazily, so it can't work in place).
struct PitchCorrectPlugin::Shifter
{
    Shifter (double rate, int maxBlock)
    {
        // ~50 ms blocks: short enough to play along with, long enough for voices.
        stretch.configure (2, (int) (rate * 0.05), (int) (rate * 0.0125));
        for (auto& o : out)
            o.assign ((size_t) maxBlock, 0.0f);
    }

    int latency() const   { return stretch.inputLatency() + stretch.outputLatency(); }

    signalsmith::stretch::SignalsmithStretch<float> stretch;
    std::array<std::vector<float>, 2> out;
};

//==============================================================================
PitchCorrectPlugin::PitchCorrectPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();
    keyValue.referTo (state, "key", um, 0.0f);
    scaleValue.referTo (state, "scale", um, 0.0f);
    speedValue.referTo (state, "speed", um, 20.0f);
    amountValue.referTo (state, "amount", um, 100.0f);
    formantsValue.referTo (state, "formants", um, 1.0f);

    key = addParam ("key", "Key", { 0.0f, 11.0f, 1.0f },
                    [] (float v) { return keyNames()[juce::jlimit (0, 11, juce::roundToInt (v))]; },
                    [] (const juce::String& s) { return (float) juce::jmax (0, keyNames().indexOf (s.trim(), true)); });
    key->attachToCurrentValue (keyValue);

    scale = addParam ("scale", "Scale", { 0.0f, (float) (std::size (scaleMasks) - 1), 1.0f },
                      [] (float v) { return scaleNames()[juce::jlimit (0, scaleNames().size() - 1, juce::roundToInt (v))]; },
                      [] (const juce::String& s) { return (float) juce::jmax (0, scaleNames().indexOf (s.trim(), true)); });
    scale->attachToCurrentValue (scaleValue);

    speed = addParam ("speed", "Retune Speed", { 0.0f, 400.0f },
                      [] (float v) { return juce::String (juce::roundToInt (v)) + " ms"; },
                      [] (const juce::String& s) { return s.getFloatValue(); });
    speed->attachToCurrentValue (speedValue);

    amount = addParam ("amount", "Amount", { 0.0f, 100.0f },
                       [] (float v) { return juce::String (juce::roundToInt (v)) + "%"; },
                       [] (const juce::String& s) { return s.getFloatValue(); });
    amount->attachToCurrentValue (amountValue);

    formants = addParam ("formants", "Keep Formants", { 0.0f, 1.0f, 1.0f },
                         [] (float v) { return v >= 0.5f ? juce::String ("On") : juce::String ("Off"); },
                         [] (const juce::String& s) { return s.trim().equalsIgnoreCase ("on") ? 1.0f : 0.0f; });
    formants->attachToCurrentValue (formantsValue);
}

PitchCorrectPlugin::~PitchCorrectPlugin()
{
    notifyListenersOfDeletion();

    for (auto* p : { &key, &scale, &speed, &amount, &formants })
        (*p)->detachFromCurrentValue();
}

const juce::StringArray& PitchCorrectPlugin::keyNames()
{
    static const juce::StringArray names { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names;
}

const juce::StringArray& PitchCorrectPlugin::scaleNames()
{
    static const juce::StringArray names { "Chromatic", "Major", "Minor", "Harmonic Minor", "Major Pentatonic", "Minor Pentatonic", "Blues" };
    return names;
}

bool PitchCorrectPlugin::isInScale (int midiNote) const
{
    return isInScale (midiNote, juce::roundToInt (key->getCurrentValue()), juce::roundToInt (scale->getCurrentValue()));
}

bool PitchCorrectPlugin::isInScale (int midiNote, int key, int scale)
{
    const int k = juce::jlimit (0, 11, key);
    const int s = juce::jlimit (0, (int) std::size (scaleMasks) - 1, scale);
    return (scaleMasks[s] >> ((((midiNote - k) % 12) + 12) % 12)) & 1;
}

void PitchCorrectPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    juce::CachedValue<float>* values[] = { &keyValue, &scaleValue, &speedValue, &amountValue, &formantsValue };
    const char* names[] = { "key", "scale", "speed", "amount", "formants" };

    for (int i = 0; i < 5; ++i)
        if (v.hasProperty (names[i]))
            *values[i] = (float) v[names[i]];
}

void PitchCorrectPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    shifter = std::make_unique<Shifter> (sampleRate, juce::jmax (info.blockSizeSamples, 8192));
    scratch.assign ((size_t) analysisSize, 0.0f);
    detector.prepare (analysisSize);
    reset();
}

void PitchCorrectPlugin::deinitialise()
{
}

void PitchCorrectPlugin::reset()
{
    if (shifter != nullptr)
        shifter->stretch.reset();

    analysis.fill (0.0f);
    analysisPos = hopCounter = 0;
    shiftSemis = targetShift = 0.0f;
    heldNote = -1;
    unvoicedHops = 0;
}

double PitchCorrectPlugin::getLatencySeconds()
{
    // Signalsmith's analysis + synthesis delay (~62 ms); delay compensation lines the track up.
    return shifter != nullptr ? shifter->latency() / sampleRate : 0.0625;
}

void PitchCorrectPlugin::analyse()
{
    // Oldest first.
    for (int i = 0; i < analysisSize; ++i)
        scratch[(size_t) i] = analysis[(size_t) ((analysisPos + i) % analysisSize)];

    const float hz = detector.detect (scratch.data(), analysisSize, sampleRate, minVoiceHz, maxVoiceHz, 0.15f);
    float detected = 0.0f;

    if (hz > 0.0f)
    {
        detected = toMidi (hz);
        unvoicedHops = 0;

        // A MIDI melody on the track decides the note -- in the octave being
        // sung, so a part written an octave off still works.
        if (const int target = midiNote.load(); target >= 0)
            heldNote = target + 12 * (int) std::round ((detected - (float) target) / 12.0f);
        // Otherwise keep aiming at the current note until the voice is clearly nearer
        // another (so vibrato and scoops don't flip between notes).
        else if (! (heldNote >= 0 && isInScale (heldNote) && std::abs (detected - (float) heldNote) < 0.65f))
        {
            int best = -1;

            for (int n = (int) std::round (detected) - 6; n <= (int) std::round (detected) + 6; ++n)
                if (isInScale (n) && (best < 0 || std::abs ((float) n - detected) < std::abs ((float) best - detected)))
                    best = n;

            heldNote = best;
        }

        targetShift = heldNote >= 0 ? ((float) heldNote - detected) * amount->getCurrentValue() / 100.0f : 0.0f;
    }
    else if (++unvoicedHops > 16)   // breaths and consonants: let go after ~80 ms
    {
        targetShift = 0.0f;
        heldNote = -1;
    }

    const int pos = historyPos.load();
    historyDetected[(size_t) pos].store (detected);
    historyCorrected[(size_t) pos].store (detected > 0.0f ? detected + targetShift : 0.0f);
    historyPos = (pos + 1) % historySize;
}

void PitchCorrectPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || shifter == nullptr)
        return;

    auto& buffer = *fc.destBuffer;
    const int channels = juce::jmin (2, buffer.getNumChannels());

    if (channels == 0)
        return;

    if (fc.bufferForMidiMessages != nullptr)
    {
        if (fc.bufferForMidiMessages->isAllNotesOff)
            midiNote = -1;

        for (auto& m : *fc.bufferForMidiMessages)
        {
            if (m.isNoteOn())
                midiNote = m.getNoteNumber();
            else if ((m.isNoteOff() && m.getNoteNumber() == midiNote.load()) || m.isAllNotesOff())
                midiNote = -1;
        }
    }

    auto& stretch = shifter->stretch;
    const int hop = juce::jmax (64, (int) (sampleRate / 200.0));   // analyse every ~5 ms
    const float speedMs = speed->getCurrentValue();
    stretch.setFormantFactor (1.0f, formants->getCurrentValue() >= 0.5f);

    for (int done = 0; done < fc.bufferNumSamples;)
    {
        const int len = juce::jmin (fc.bufferNumSamples - done, hop - hopCounter, (int) shifter->out[0].size());
        const int start = fc.bufferStartSample + done;
        const float* in[2] = { buffer.getReadPointer (0, start), buffer.getReadPointer (channels > 1 ? 1 : 0, start) };

        for (int i = 0; i < len; ++i)
        {
            analysis[(size_t) analysisPos] = 0.5f * (in[0][i] + in[1][i]);
            analysisPos = (analysisPos + 1) % analysisSize;
        }

        if ((hopCounter += len) >= hop)
        {
            hopCounter = 0;
            analyse();
        }

        // Glide toward the target at the retune speed (0 = jump).
        if (speedMs < 0.5f)
            shiftSemis = targetShift;
        else
            shiftSemis += (targetShift - shiftSemis) * (1.0f - std::exp (-(float) len / (speedMs * 0.001f * (float) sampleRate)));

        stretch.setTransposeSemitones (shiftSemis);
        float* out[2] = { shifter->out[0].data(), shifter->out[1].data() };
        stretch.process (in, len, out, len);

        for (int ch = 0; ch < channels; ++ch)
            buffer.copyFrom (ch, start, out[ch], len);

        done += len;
    }
}

PitchCorrectPlugin::HistoryPoint PitchCorrectPlugin::getHistory (int age) const
{
    const int i = ((historyPos.load() - 1 - age) % historySize + historySize) % historySize;
    return { historyDetected[(size_t) i].load(), historyCorrected[(size_t) i].load() };
}

//==============================================================================
namespace
{
    const juce::Colour tuneAccent (0xfff2a33a);

    class TuneEditor : public te::Plugin::EditorComponent,
                       private juce::Timer
    {
    public:
        explicit TuneEditor (PitchCorrectPlugin& p) : plugin (p)
        {
            keyBox.addItemList (PitchCorrectPlugin::keyNames(), 1);
            keyBox.setSelectedItemIndex (juce::roundToInt (plugin.key->getCurrentValue()), juce::dontSendNotification);
            keyBox.onChange = [this] { plugin.key->setParameter ((float) keyBox.getSelectedItemIndex(), juce::sendNotification); };

            scaleBox.addItemList (PitchCorrectPlugin::scaleNames(), 1);
            scaleBox.setSelectedItemIndex (juce::roundToInt (plugin.scale->getCurrentValue()), juce::dontSendNotification);
            scaleBox.onChange = [this] { plugin.scale->setParameter ((float) scaleBox.getSelectedItemIndex(), juce::sendNotification); };

            setUpSlider (speedSlider, 0.0, 400.0, plugin.speed->getCurrentValue(), " ms", 20.0);
            speedSlider.setSkewFactorFromMidPoint (60.0);
            speedSlider.setTooltip ("How fast notes are pulled into tune. 0 ms = the hard, robotic effect; 50-150 ms sounds natural.");
            speedSlider.onValueChange = [this] { plugin.speed->setParameter ((float) speedSlider.getValue(), juce::sendNotification); };

            setUpSlider (amountSlider, 0.0, 100.0, plugin.amount->getCurrentValue(), "%", 100.0);
            amountSlider.setTooltip ("How much of the correction is applied");
            amountSlider.onValueChange = [this] { plugin.amount->setParameter ((float) amountSlider.getValue(), juce::sendNotification); };

            formantButton.setClickingTogglesState (true);
            formantButton.setToggleState (plugin.formants->getCurrentValue() >= 0.5f, juce::dontSendNotification);
            formantButton.setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
            formantButton.setTooltip ("Keep the voice's character when it's shifted (off = can sound chipmunky on big shifts)");
            formantButton.onClick = [this] { plugin.formants->setParameter (formantButton.getToggleState() ? 1.0f : 0.0f, juce::sendNotification); };

            for (auto* c : std::initializer_list<juce::Component*> { &keyBox, &scaleBox, &speedSlider, &amountSlider, &formantButton })
                addAndMakeVisible (c);

            for (auto* l : { &keyLabel, &scaleLabel, &speedLabel, &amountLabel })
            {
                l->setColour (juce::Label::textColourId, PT::textSecondary);
                l->setFont (juce::FontOptions (12.0f));
                addAndMakeVisible (l);
            }

            setSize (640, 380);
            startTimerHz (30);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void resized() override
        {
            auto r = getLocalBounds().reduced (14);
            auto row = r.removeFromBottom (54);
            auto column = [&row] (int w) { auto c = row.removeFromLeft (w); row.removeFromLeft (12); return c; };

            auto place = [] (juce::Rectangle<int> c, juce::Label& l, juce::Component& comp)
            {
                l.setBounds (c.removeFromTop (18));
                comp.setBounds (c.removeFromTop (26));
            };

            place (column (70), keyLabel, keyBox);
            place (column (150), scaleLabel, scaleBox);
            place (column (150), speedLabel, speedSlider);
            place (column (120), amountLabel, amountSlider);
            formantButton.setBounds (row.removeFromBottom (26));
        }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), HardwareStyle::makeLook (HardwareStyle::Look::Finish::charcoal, HardwareStyle::Look::Knob::console));   // its own box
            auto area = getLocalBounds().reduced (14).withTrimmedBottom (66);

            // Current note, at the right.
            // The note readout and the pitch graph, each behind a lit screen.
            auto readout = area.removeFromRight (130);
            HardwareStyle::drawDisplayWindow (g, readout.toFloat(), juce::Colour (0xff0c0f0e));
            readout.reduce (6, 6);
            area.removeFromRight (10);
            const auto now = plugin.getHistory (2);
            g.setColour (now.detected > 0.0f ? tuneAccent : PT::textDimmed);
            g.setFont (juce::FontOptions (52.0f, juce::Font::bold));
            g.drawText (now.detected > 0.0f ? noteName (juce::roundToInt (now.corrected)) : "--", readout.removeFromTop (70), juce::Justification::centred);
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (13.0f));

            if (now.detected > 0.0f)
            {
                const float off = (now.detected - std::round (now.corrected)) * 100.0f;
                g.drawText ("sung " + juce::String (off >= 0 ? "+" : "") + juce::String (juce::roundToInt (off)) + " cents",
                            readout.removeFromTop (20), juce::Justification::centred);
            }

            readout.removeFromTop (14);
            g.setColour (PT::textDimmed);
            g.setFont (juce::FontOptions (12.0f));
            g.drawFittedText ((plugin.isFollowingMidi() ? juce::String ("Following MIDI notes")
                                                        : PitchCorrectPlugin::keyNames()[keyBox.getSelectedItemIndex()] + " " + scaleBox.getText())
                                + "\n\ngrey = sung\namber = output", readout, juce::Justification::centredTop, 6);

            // Pitch over the last ~3 seconds.
            HardwareStyle::drawDisplayWindow (g, area.toFloat(), juce::Colour (0xff0c0f0e));
            auto graph = area.reduced (8).toFloat();
            graph.removeFromLeft (28.0f);

            const float top = viewCentre + 7.0f, bottom = viewCentre - 7.0f;
            auto yFor = [&] (float midi) { return juce::jmap (midi, bottom, top, graph.getBottom(), graph.getY()); };

            g.setFont (juce::FontOptions (10.0f));

            for (int n = (int) std::ceil (bottom); n <= (int) std::floor (top); ++n)
            {
                const float y = yFor ((float) n);
                const bool inScale = plugin.isInScale (n);
                g.setColour (inScale ? PT::gridLine.brighter (0.25f) : PT::gridLine.withAlpha (0.4f));
                g.drawHorizontalLine ((int) y, graph.getX(), graph.getRight());

                if (inScale)
                {
                    g.setColour (PT::textDimmed);
                    g.drawText (noteName (n), juce::Rectangle<float> (graph.getX() - 30.0f, y - 6.0f, 28.0f, 12.0f), juce::Justification::centredRight);
                }
            }

            const int points = PitchCorrectPlugin::historySize;
            auto xFor = [&] (int age) { return graph.getRight() - graph.getWidth() * (float) age / (float) (points - 1); };

            auto trace = [&] (bool corrected, juce::Colour colour, float thickness)
            {
                juce::Path path;
                bool drawing = false;

                for (int age = points - 1; age >= 0; --age)
                {
                    const auto p = plugin.getHistory (age);
                    const float v = corrected ? p.corrected : p.detected;

                    if (v <= 0.0f || v < bottom - 1.0f || v > top + 1.0f)
                    {
                        drawing = false;
                        continue;
                    }

                    if (drawing) path.lineTo (xFor (age), yFor (v));
                    else         path.startNewSubPath (xFor (age), yFor (v));
                    drawing = true;
                }

                g.setColour (colour);
                g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            };

            g.saveState();
            g.reduceClipRegion (graph.toNearestInt());
            trace (false, PT::textSecondary.withAlpha (0.7f), 1.5f);
            trace (true, tuneAccent, 2.5f);
            g.restoreState();
        }

    private:
        PitchCorrectPlugin& plugin;
        juce::ComboBox keyBox, scaleBox;
        juce::Slider speedSlider, amountSlider;
        juce::TextButton formantButton { "Keep Formants" };
        juce::Label keyLabel { {}, "Key" }, scaleLabel { {}, "Scale" }, speedLabel { {}, "Retune Speed" }, amountLabel { {}, "Amount" };
        float viewCentre = 60.0f;

        // Middle C (60) = C3, as in the MIDI editor (and PT).
        static juce::String noteName (int midi)   { return juce::MidiMessage::getMidiNoteName (midi, true, true, 3); }

        void setUpSlider (juce::Slider& s, double lo, double hi, double value, const juce::String& suffix, double reset)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 22);
            s.setRange (lo, hi, 1.0);
            s.setTextValueSuffix (suffix);
            s.setValue (value, juce::dontSendNotification);
            s.setDoubleClickReturnValue (true, reset);
            s.setColour (juce::Slider::trackColourId, tuneAccent);
        }

        void timerCallback() override
        {
            // Follow the voice: centre the view on the recent sung notes, smoothly.
            float sum = 0.0f;
            int count = 0;

            for (int age = 0; age < PitchCorrectPlugin::historySize; age += 4)
                if (auto v = plugin.getHistory (age).corrected; v > 0.0f)
                {
                    sum += v;
                    ++count;
                }

            if (count > 0)
                viewCentre += (sum / (float) count - viewCentre) * 0.08f;

            repaint();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> PitchCorrectPlugin::createEditor()
{
    return std::make_unique<TuneEditor> (*this);
}
