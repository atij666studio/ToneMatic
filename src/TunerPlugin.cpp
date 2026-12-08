#include "TunerPlugin.h"
#include "ui/HardwareStyle.h"
#include "PitchDetect.h"
#include "pt/PTColours.h"

const char* TunerPlugin::xmlTypeName = "tonematicTuner";

TunerPlugin::TunerPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();
    referenceValue.referTo (state, "reference", um, 440.0f);
    muteValue.referTo (state, "mute", um, 0.0f);

    reference = addParam ("reference", "Reference (A4)", { 430.0f, 450.0f },
                          [] (float v) { return juce::String (v, 1) + " Hz"; },
                          [] (const juce::String& s) { return s.getFloatValue(); });
    reference->attachToCurrentValue (referenceValue);

    mute = addParam ("mute", "Mute While Tuning", { 0.0f, 1.0f },
                     [] (float v) { return v >= 0.5f ? juce::String ("On") : juce::String ("Off"); },
                     [] (const juce::String& s) { return s.trim().equalsIgnoreCase ("on") ? 1.0f : 0.0f; });
    mute->attachToCurrentValue (muteValue);
}

TunerPlugin::~TunerPlugin()
{
    notifyListenersOfDeletion();
    reference->detachFromCurrentValue();
    mute->detachFromCurrentValue();
}

void TunerPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    if (v.hasProperty ("reference")) referenceValue = (float) v["reference"];
    if (v.hasProperty ("mute"))      muteValue = (float) v["mute"];
}

void TunerPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
}

void TunerPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& buffer = *fc.destBuffer;
    tap.capture (buffer, fc.bufferStartSample, fc.bufferNumSamples);

    if (mute->getCurrentValue() >= 0.5f)
        buffer.clear (fc.bufferStartSample, fc.bufferNumSamples);
}

//==============================================================================
namespace
{
    class TunerEditor : public te::Plugin::EditorComponent,
                        private juce::Timer
    {
    public:
        explicit TunerEditor (TunerPlugin& p) : plugin (p)
        {
            for (auto* s : { &referenceSlider })
            {
                s->setSliderStyle (juce::Slider::LinearHorizontal);
                s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 20);
                addAndMakeVisible (s);
            }

            referenceSlider.setColour (juce::Slider::trackColourId, PT::fxLit.withAlpha (0.8f));
            referenceSlider.setColour (juce::Slider::backgroundColourId, juce::Colour (0xff0b0c0d));
            referenceSlider.setRange (430.0, 450.0, 0.5);
            referenceSlider.setTextValueSuffix (" Hz");
            referenceSlider.setValue (plugin.getReference(), juce::dontSendNotification);
            referenceSlider.setDoubleClickReturnValue (true, 440.0);
            referenceSlider.onValueChange = [this] { plugin.reference->setParameter ((float) referenceSlider.getValue(), juce::sendNotification); };

            muteButton.setClickingTogglesState (true);
            muteButton.setToggleState (plugin.mute->getCurrentValue() >= 0.5f, juce::dontSendNotification);
            muteButton.setColour (juce::TextButton::buttonOnColourId, PT::muteLit);
            muteButton.onClick = [this] { plugin.mute->setParameter (muteButton.getToggleState() ? 1.0f : 0.0f, juce::sendNotification); };
            addAndMakeVisible (muteButton);

            referenceLabel.setColour (juce::Label::textColourId, PT::textSecondary);
            addAndMakeVisible (referenceLabel);

            setSize (420, 260);
            startTimerHz (20);
        }

        bool allowWindowResizing() override                            { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            auto bottom = r.removeFromBottom (24);
            muteButton.setBounds (bottom.removeFromRight (130));
            bottom.removeFromRight (10);
            referenceLabel.setBounds (bottom.removeFromLeft (70));
            referenceSlider.setBounds (bottom);
        }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), HardwareStyle::makeLook (HardwareStyle::Look::Finish::anodised, HardwareStyle::Look::Knob::ribbed));   // its own box
            auto r = getLocalBounds().reduced (12).withTrimmedBottom (32);

            static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            const bool hasPitch = frequency > 0.0f;
            float cents = 0.0f;
            juce::String note = "--", detail = "Play a single note";

            if (hasPitch)
            {
                const double midi = 69.0 + 12.0 * std::log2 (frequency / plugin.getReference());
                const int nearest = (int) std::round (midi);
                cents = (float) ((midi - nearest) * 100.0);
                note = names[((nearest % 12) + 12) % 12];
                detail = juce::String (nearest / 12 - 1) + "   |   " + juce::String (frequency, 1) + " Hz   |   "
                         + (cents >= 0 ? "+" : "") + juce::String (cents, 1) + " cents";
            }

            const bool inTune = hasPitch && std::abs (cents) <= 3.0f;
            const auto colour = ! hasPitch ? PT::textDimmed : inTune ? PT::fxLit : std::abs (cents) <= 15.0f ? PT::soloLit : PT::muteLit;

            // Needle scale, -50 .. +50 cents.
            auto scale = r.removeFromTop (r.getHeight() / 2).toFloat().reduced (10.0f, 6.0f);
            g.setColour (PT::recessedBg);
            g.fillRoundedRectangle (scale, 6.0f);
            g.setColour (PT::textDimmed);

            for (int c = -50; c <= 50; c += 10)
            {
                const float x = juce::jmap ((float) c, -50.0f, 50.0f, scale.getX() + 10.0f, scale.getRight() - 10.0f);
                g.fillRect (x - 0.5f, scale.getBottom() - (c == 0 ? 28.0f : 14.0f), c == 0 ? 2.0f : 1.0f, c == 0 ? 24.0f : 10.0f);
            }

            if (hasPitch)
            {
                const float x = juce::jmap (juce::jlimit (-50.0f, 50.0f, smoothedCents), -50.0f, 50.0f, scale.getX() + 10.0f, scale.getRight() - 10.0f);
                g.setColour (colour);
                g.fillRoundedRectangle (x - 2.5f, scale.getY() + 8.0f, 5.0f, scale.getHeight() - 14.0f, 2.0f);
            }

            g.setColour (colour);
            g.setFont (juce::FontOptions (54.0f, juce::Font::bold));
            g.drawText (note, r.removeFromTop (60), juce::Justification::centred);
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (14.0f));
            g.drawText (detail, r, juce::Justification::centredTop);
        }

    private:
        TunerPlugin& plugin;
        juce::Slider referenceSlider;
        juce::Label referenceLabel { {}, "A4 =" };
        juce::TextButton muteButton { "Mute While Tuning" };
        float frequency = 0.0f, smoothedCents = 0.0f;
        std::vector<float> buffer = std::vector<float> (4096);
        PitchDetector detector = [] { PitchDetector d; d.prepare (4096); return d; }();
        int silentFrames = 0;

        void timerCallback() override
        {
            plugin.copyLatest (buffer.data(), (int) buffer.size());
            auto f = detector.detect (buffer.data(), (int) buffer.size(), plugin.getSampleRate(), 27.0f, 2100.0f); // A0 .. C7

            if (f > 0.0f)
            {
                const double midi = 69.0 + 12.0 * std::log2 (f / plugin.getReference());
                const float cents = (float) ((midi - std::round (midi)) * 100.0);
                const bool sameNote = frequency > 0.0f && std::abs (std::log2 (f / frequency)) < 1.0 / 24.0;
                smoothedCents = sameNote ? smoothedCents * 0.6f + cents * 0.4f : cents;
                frequency = f;
                silentFrames = 0;
            }
            else if (++silentFrames > 10) // hold the last reading briefly
            {
                frequency = 0.0f;
            }

            repaint();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> TunerPlugin::createEditor()
{
    return std::make_unique<TunerEditor> (*this);
}
