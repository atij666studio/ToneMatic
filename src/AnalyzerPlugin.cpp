#include "AnalyzerPlugin.h"
#include "pt/PTColours.h"
#include "ui/HardwareStyle.h"

const char* AnalyzerPlugin::xmlTypeName = "tonematicAnalyzer";

AnalyzerPlugin::AnalyzerPlugin (te::PluginCreationInfo info) : Plugin (info) {}

AnalyzerPlugin::~AnalyzerPlugin()
{
    notifyListenersOfDeletion();
}

void AnalyzerPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    tap.capture (*fc.destBuffer, fc.bufferStartSample, fc.bufferNumSamples);
}

//==============================================================================
namespace
{
    class AnalyzerEditor : public te::Plugin::EditorComponent,
                           private juce::Timer
    {
    public:
        explicit AnalyzerEditor (AnalyzerPlugin& p) : plugin (p)
        {
            for (int i = 0; i < fftSize; ++i)   // Hann
                window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (fftSize - 1));

            std::fill (smoothed.begin(), smoothed.end(), -120.0f);
            std::fill (held.begin(), held.end(), -120.0f);
            setSize (600, 340);
            timerCallback();   // the first frame shows at once
            startTimerHz (30);
        }

        bool allowWindowResizing() override                            { return true; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override
        {
            constrainer.setSizeLimits (360, 200, 1600, 900);
            return &constrainer;
        }

        void mouseDown (const juce::MouseEvent&) override   { std::fill (held.begin(), held.end(), -120.0f); }

        void paint (juce::Graphics& g) override
        {
            // A spectrum analyser unit: the faceplate, and the plot behind a lit screen.
            HardwareStyle::drawPanel (g, getLocalBounds(), "Analyzer", "ToneMatic  /  Spectrum", light, {}, 1,
                                      &look);
            HardwareStyle::drawDisplayWindow (g, screenArea(), juce::Colour (0xff0c0f0e));
            auto area = plotArea();
            g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.5f, juce::Font::bold));

            // dB lines every 12 dB, frequency lines at 1-2-5 steps.
            for (int db = 0; db >= minDb; db -= 12)
            {
                const float y = yFor ((float) db);
                g.setColour (light.withAlpha (0.14f));
                g.drawHorizontalLine ((int) y, area.getX(), area.getRight());
                g.setColour (light.withAlpha (0.55f));
                g.drawText (juce::String (db), juce::Rectangle<float> (area.getX() - 32.0f, y - 7.0f, 28.0f, 14.0f), juce::Justification::centredRight);
            }

            for (float f : { 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
            {
                const float x = xFor (f);
                g.setColour (light.withAlpha (0.14f));
                g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
                g.setColour (light.withAlpha (0.55f));
                g.drawText (f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f),
                            juce::Rectangle<float> (x - 20.0f, area.getBottom() + 2.0f, 40.0f, 12.0f), juce::Justification::centred);
            }

            const double rate = plugin.getSampleRate();
            auto pathFor = [&] (const std::array<float, fftSize / 2>& values, bool closed)
            {
                juce::Path p;
                bool started = false;

                for (int bin = 1; bin < fftSize / 2; ++bin)
                {
                    const float f = (float) (bin * rate / fftSize);

                    if (f < 20.0f || f > 20000.0f)
                        continue;

                    const juce::Point<float> pt (xFor (f), yFor (values[(size_t) bin]));

                    if (! started) { p.startNewSubPath (closed ? pt.withY (area.getBottom()) : pt); if (closed) p.lineTo (pt); started = true; }
                    else           p.lineTo (pt);
                }

                if (closed && started)
                {
                    p.lineTo (p.getCurrentPosition().withY (area.getBottom()));
                    p.closeSubPath();
                }

                return p;
            };

            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (area.toNearestInt());
            g.setColour (light.withAlpha (0.22f));
            g.fillPath (pathFor (smoothed, true));
            g.setColour (light.withAlpha (0.3f));
            g.strokePath (pathFor (smoothed, false), juce::PathStrokeType (4.0f));
            g.setColour (light);
            g.strokePath (pathFor (smoothed, false), juce::PathStrokeType (1.4f));
            g.setColour (juce::Colour (0xffffb54a).withAlpha (0.7f));
            g.strokePath (pathFor (held, false), juce::PathStrokeType (1.0f));
        }

    private:
        static constexpr int fftOrder = 12, fftSize = 1 << fftOrder, minDb = -96;
        AnalyzerPlugin& plugin;
        juce::dsp::FFT fft { fftOrder };
        std::array<float, fftSize> window {};
        std::array<float, fftSize * 2> data {};
        std::array<float, fftSize / 2> smoothed {}, held {};
        juce::ComponentBoundsConstrainer constrainer;
        bool firstFrame = true;

        const HardwareStyle::Look look = HardwareStyle::makeLook (HardwareStyle::Look::Finish::anodised, HardwareStyle::Look::Knob::machined);
        const juce::Colour light { 0xff7df0c8 };

        juce::Rectangle<float> screenArea() const
        {
            return getLocalBounds().toFloat().withTrimmedTop ((float) HardwareStyle::panelHeaderHeight).reduced (22.0f, 0.0f).withTrimmedBottom (20.0f);
        }

        juce::Rectangle<float> plotArea() const   { return screenArea().reduced (8.0f, 6.0f).withTrimmedLeft (32.0f).withTrimmedBottom (14.0f).withTrimmedTop (4.0f); }

        float xFor (float hz) const
        {
            auto a = plotArea();
            return a.getX() + a.getWidth() * (std::log10 (hz / 20.0f) / 3.0f);   // 20 Hz .. 20 kHz
        }

        float yFor (float db) const
        {
            auto a = plotArea();
            return juce::jmap (juce::jlimit ((float) minDb, 0.0f, db), (float) minDb, 0.0f, a.getBottom(), a.getY());
        }

        void timerCallback() override
        {
            std::fill (data.begin(), data.end(), 0.0f);
            plugin.copyLatest (data.data(), fftSize);

            for (int i = 0; i < fftSize; ++i)
                data[(size_t) i] *= window[(size_t) i];

            fft.performFrequencyOnlyForwardTransform (data.data());

            // Hann's coherent gain is 0.5: a full-scale sine reads 0 dB.
            const float norm = 4.0f / (float) fftSize;

            for (int bin = 0; bin < fftSize / 2; ++bin)
            {
                const float db = juce::Decibels::gainToDecibels (data[(size_t) bin] * norm, -120.0f);
                auto& s = smoothed[(size_t) bin];
                s = firstFrame ? db : (db > s ? s + (db - s) * 0.6f : s + (db - s) * 0.15f);   // quick up, slow down
                held[(size_t) bin] = juce::jmax (held[(size_t) bin] - 0.25f, s);
            }

            firstFrame = false;

            repaint();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> AnalyzerPlugin::createEditor()
{
    return std::make_unique<AnalyzerEditor> (*this);
}
