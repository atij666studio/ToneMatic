#include "Microtuning.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

namespace Microtuning
{
bool parseScala (const juce::String& text, Scale& scale)
{
    juce::StringArray lines;

    for (auto line : juce::StringArray::fromLines (text))
        if (! line.trimStart().startsWithChar ('!'))
            lines.add (line.trim());

    if (lines.size() < 2)
        return false;

    scale.name = lines[0].isNotEmpty() ? lines[0] : juce::String ("Scala tuning");
    const int count = lines[1].getIntValue();

    if (count < 1 || lines.size() < 2 + count)
        return false;

    scale.cents.clear();

    for (int i = 0; i < count; ++i)
    {
        auto value = lines[2 + i].upToFirstOccurrenceOf (" ", false, false).trim();

        if (value.containsChar ('.'))
            scale.cents.push_back (value.getDoubleValue());
        else if (value.containsChar ('/'))
        {
            const double num = value.upToFirstOccurrenceOf ("/", false, false).getDoubleValue();
            const double den = value.fromFirstOccurrenceOf ("/", false, false).getDoubleValue();

            if (num <= 0.0 || den <= 0.0)
                return false;

            scale.cents.push_back (1200.0 * std::log2 (num / den));
        }
        else
        {
            const double ratio = value.getDoubleValue();

            if (ratio <= 0.0)
                return false;

            scale.cents.push_back (1200.0 * std::log2 (ratio));
        }
    }

    return scale.cents.back() > 0.0;
}

juce::StringArray presetNames()
{
    return { "12-tone equal (standard)", "Just intonation (5-limit)", "Pythagorean", "Quarter-comma meantone", "Werckmeister III",
             "Quarter tones (24 equal)", "19 equal", "Maqam Rast" };
}

Scale preset (int index)
{
    auto ratios = [] (const juce::String& name, std::initializer_list<double> rs)
    {
        Scale s { name, {} };

        for (auto r : rs)
            s.cents.push_back (1200.0 * std::log2 (r));

        return s;
    };

    auto equal = [] (const juce::String& name, int steps)
    {
        Scale s { name, {} };

        for (int i = 1; i <= steps; ++i)
            s.cents.push_back (1200.0 * i / steps);

        return s;
    };

    switch (index)
    {
        case 1: return ratios ("Just intonation (5-limit)", { 16.0 / 15, 9.0 / 8, 6.0 / 5, 5.0 / 4, 4.0 / 3, 45.0 / 32, 3.0 / 2, 8.0 / 5, 5.0 / 3, 9.0 / 5, 15.0 / 8, 2.0 });
        case 2: return ratios ("Pythagorean", { 256.0 / 243, 9.0 / 8, 32.0 / 27, 81.0 / 64, 4.0 / 3, 729.0 / 512, 3.0 / 2, 128.0 / 81, 27.0 / 16, 16.0 / 9, 243.0 / 128, 2.0 });
        case 3: return { "Quarter-comma meantone", { 76.05, 193.16, 310.26, 386.31, 503.42, 579.47, 696.58, 772.63, 889.74, 1006.84, 1082.89, 1200.0 } };
        case 4: return { "Werckmeister III", { 90.22, 192.18, 294.13, 390.22, 498.04, 588.27, 696.09, 792.18, 888.27, 996.09, 1092.18, 1200.0 } };
        case 5: return equal ("Quarter tones (24 equal)", 24);
        case 6: return equal ("19 equal", 19);
        case 7: return { "Maqam Rast", { 100.0, 200.0, 350.0, 400.0, 500.0, 600.0, 700.0, 800.0, 900.0, 1050.0, 1100.0, 1200.0 } };
        default: return equal ("12-tone equal (standard)", 12);
    }
}

std::array<double, 128> keyPitches (const Scale& scale, int rootKey)
{
    std::array<double, 128> pitches {};
    const int n = (int) scale.cents.size();
    const double period = n > 0 ? scale.cents.back() : 1200.0;

    for (int key = 0; key < 128; ++key)
    {
        if (n == 0)
        {
            pitches[(size_t) key] = key;
            continue;
        }

        const int degree = key - rootKey;
        const int octave = (int) std::floor ((double) degree / n);
        const int step = degree - octave * n;
        const double cents = octave * period + (step == 0 ? 0.0 : scale.cents[(size_t) step - 1]);
        pitches[(size_t) key] = rootKey + cents / 100.0;
    }

    return pitches;
}

//==============================================================================
Plugin::Plugin (te::PluginCreationInfo info) : te::Plugin (info)
{
    rebuild();
}

Plugin::~Plugin()   { notifyListenersOfDeletion(); }

Scale Plugin::getScale() const
{
    Scale s;

    if (parseScala (state["scl"].toString(), s))
        return s;

    return preset ((int) state.getProperty ("preset", 0));
}

void Plugin::setScale (const Scale& s, const juce::String& sclText)
{
    // Kept as .scl text, so a session carries its tuning with it.
    juce::String text = sclText;

    if (text.isEmpty())
    {
        text << "! " << s.name << "\n" << s.name << "\n " << (int) s.cents.size() << "\n!\n";

        for (auto c : s.cents)
            text << " " << juce::String (c, 5) << "\n";
    }

    state.setProperty ("scl", text, getUndoManager());
    rebuild();
}

void Plugin::setRootKey (int key)   { state.setProperty ("root", juce::jlimit (0, 127, key), getUndoManager()); rebuild(); }
int Plugin::getRootKey() const      { return (int) state.getProperty ("root", 60); }
void Plugin::setBendRange (int st)  { state.setProperty ("bend", st, getUndoManager()); rebuild(); }
int Plugin::getBendRange() const    { return (int) state.getProperty ("bend", 48); }

void Plugin::rebuild()
{
    auto pitches = keyPitches (getScale(), getRootKey());
    const juce::SpinLock::ScopedLockType sl (lock);
    table = pitches;
    bendRange = juce::jlimit (1, 96, getBendRange());
}

void Plugin::initialise (const te::PluginInitialisationInfo&)
{
    out.reserve (512);
    rebuild();
    reset();
}

void Plugin::reset()
{
    sounding.fill (0);
    nextChannel = 2;
}

void Plugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.bufferForMidiMessages != nullptr)
        process (*fc.bufferForMidiMessages);
}

void Plugin::process (te::MidiMessageArray& midi)
{
    {
        const juce::SpinLock::ScopedTryLockType sl (lock);

        if (sl.isLocked())
            live = table;
    }

    if (midi.isAllNotesOff)
        reset();

    out.clear();
    const double range = (double) bendRange.load();

    for (auto& m : midi)
    {
        const int inChannel = juce::jlimit (1, 16, m.getChannel());

        if (m.isNoteOn())
        {
            // The nearest key, and the bend from it to the tuned pitch.
            const double target = live[(size_t) m.getNoteNumber()];
            const int key = juce::jlimit (0, 127, juce::roundToInt (target));
            const double bend = juce::jlimit (-range, range, target - key);
            const int channel = nextChannel;
            nextChannel = nextChannel >= 16 ? 2 : nextChannel + 1;
            sounding[(size_t) ((inChannel - 1) * 128 + m.getNoteNumber())] = channel * 128 + key;
            const int value = juce::jlimit (0, 16383, juce::roundToInt (8192.0 + bend / range * 8192.0));
            out.addMidiMessage (juce::MidiMessage::pitchWheel (channel, value), m.getTimeStamp(), m.mpeSourceID);
            out.addMidiMessage (juce::MidiMessage::noteOn (channel, key, m.getVelocity()), m.getTimeStamp(), m.mpeSourceID);
        }
        else if (m.isNoteOff())
        {
            auto& slot = sounding[(size_t) ((inChannel - 1) * 128 + m.getNoteNumber())];

            if (slot > 0)
                out.addMidiMessage (juce::MidiMessage::noteOff (slot / 128, slot % 128, m.getVelocity()), m.getTimeStamp(), m.mpeSourceID);

            slot = 0;
        }
        else
        {
            out.add (m);
        }
    }

    midi.swapWith (out);
    midi.isAllNotesOff = out.isAllNotesOff;
}

//==============================================================================
namespace
{
    const juce::Colour tuningAccent (0xff53b39b);

    class Editor : public te::Plugin::EditorComponent
    {
    public:
        explicit Editor (Plugin& p) : plugin (p)
        {
            addAndMakeVisible (presetBox);
            presetBox.addItemList (presetNames(), 1);
            presetBox.setTextWhenNothingSelected (p.getScale().name);
            presetBox.onChange = [this] { plugin.setScale (preset (presetBox.getSelectedId() - 1)); repaint(); };

            addAndMakeVisible (loadButton);
            loadButton.onClick = [this]
            {
                chooser = std::make_shared<juce::FileChooser> ("Load a Scala tuning", juce::File(), "*.scl");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
                {
                    const auto f = fc.getResult();
                    Scale s;

                    if (f.existsAsFile() && parseScala (f.loadFileAsString(), s))
                    {
                        plugin.setScale (s, f.loadFileAsString());
                        presetBox.setSelectedId (0, juce::dontSendNotification);
                        presetBox.setTextWhenNothingSelected (s.name);
                        repaint();
                    }
                    else if (f.existsAsFile())
                    {
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Microtuner", f.getFileName() + " isn't a Scala tuning this can read.");
                    }
                });
            };

            addAndMakeVisible (rootBox);
            static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

            for (int k = 36; k <= 84; ++k)
                rootBox.addItem (juce::String ("Root ") + names[k % 12] + juce::String (k / 12 - 2), k + 1);

            rootBox.setSelectedId (p.getRootKey() + 1, juce::dontSendNotification);
            rootBox.onChange = [this] { plugin.setRootKey (rootBox.getSelectedId() - 1); };

            addAndMakeVisible (bendBox);

            for (int r : { 2, 12, 24, 48 })
                bendBox.addItem ("Synth bend range +/-" + juce::String (r), r);

            bendBox.setSelectedId (p.getBendRange(), juce::dontSendNotification);
            bendBox.onChange = [this] { plugin.setBendRange (bendBox.getSelectedId()); };
            setSize (560, 214);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawPanel (g, getLocalBounds(), "Microtuner", "ToneMatic  /  MIDI FX", tuningAccent,
                                      "Each note on its own channel with its own bend: switch the synth to MPE (or multichannel) "
                                      "and set its bend range to match.");
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (12.0f));
            const auto s = plugin.getScale();
            juce::String line = s.name + ": " + juce::String ((int) s.cents.size()) + " notes per "
                                + (std::abs (s.cents.empty() ? 1200.0 : s.cents.back() - 1200.0) < 0.01 ? juce::String ("octave") : juce::String (s.cents.back(), 1) + " cents");
            g.drawText (line, getLocalBounds().reduced (24, 0).withTrimmedTop (150).withHeight (20), juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 0).withTrimmedTop (72).withHeight (28);
            presetBox.setBounds (r.removeFromLeft (220));
            r.removeFromLeft (8);
            loadButton.setBounds (r.removeFromLeft (130));
            auto r2 = getLocalBounds().reduced (24, 0).withTrimmedTop (110).withHeight (28);
            rootBox.setBounds (r2.removeFromLeft (150));
            r2.removeFromLeft (8);
            bendBox.setBounds (r2.removeFromLeft (200));
        }

    private:
        Plugin& plugin;
        juce::ComboBox presetBox, rootBox, bendBox;
        juce::TextButton loadButton { "Load .scl File..." };
        std::shared_ptr<juce::FileChooser> chooser;
    };
}

std::unique_ptr<te::Plugin::EditorComponent> Plugin::createEditor()
{
    return std::make_unique<Editor> (*this);
}

//==============================================================================
juce::String test()
{
    juce::String r;
    Scale s;
    const bool ok = parseScala ("! test.scl\n!\nTest: 5-limit major triad steps\n 3\n!\n 5/4\n 386.314 ! a third\n 2/1\n", s);
    r << "scala: " << (ok ? "parsed" : "FAILED") << " \"" << s.name << "\" -> " << juce::String (s.cents[0], 3) << ", " << juce::String (s.cents[1], 3)
      << ", " << juce::String (s.cents[2], 1) << " cents" << juce::newLine;

    auto show = [] (const Scale& scale, int key)
    {
        const auto p = keyPitches (scale, 60);
        return juce::String ((p[(size_t) key] - key) * 100.0, 2);
    };

    r << "from C (60), cents off equal temperament: just E " << show (preset (1), 64) << ", just A " << show (preset (1), 69)
      << ", Pythagorean F# " << show (preset (2), 66) << ", meantone E " << show (preset (3), 64)
      << "; quarter tones: key 61 sounds at " << juce::String (keyPitches (preset (5), 60)[61], 2) << ", key 62 at " << juce::String (keyPitches (preset (5), 60)[62], 2) << juce::newLine;
    return r;
}
}
