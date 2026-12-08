#include "LowerZone.h"
#include "SpectralEditor.h"
#include "SessionFiles.h"
#include "pt/PTColours.h"
#include "ui/HardwareStyle.h"

namespace SpectralEditor
{
namespace
{
    constexpr int fftOrder = 11, fftSize = 1 << fftOrder, hop = fftSize / 4;

    const std::vector<float>& hann()
    {
        static const std::vector<float> w = []
        {
            std::vector<float> v ((size_t) fftSize);

            for (int i = 0; i < fftSize; ++i)
                v[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);

            return v;
        }();

        return w;
    }

    // A box's gain at a frame time and frequency: full inside, easing to none
    // over a short margin outside (so edges don't ring).
    float boxGain (const Box& b, double t, float hz)
    {
        const double timeEdge = 0.02;
        const float freqEdge = 0.15f;   // in octaves

        auto ramp = [] (double inside) { return (float) juce::jlimit (0.0, 1.0, inside); };
        const float inTime = juce::jmin (ramp ((t - (b.startSeconds - timeEdge)) / timeEdge), ramp (((b.endSeconds + timeEdge) - t) / timeEdge));

        const float octave = std::log2 (juce::jmax (1.0f, hz));
        const float lo = std::log2 (juce::jmax (1.0f, b.lowHz)), hi = std::log2 (juce::jmax (1.0f, b.highHz));
        const float inFreq = juce::jmin (juce::jlimit (0.0f, 1.0f, (octave - (lo - freqEdge)) / freqEdge),
                                         juce::jlimit (0.0f, 1.0f, ((hi + freqEdge) - octave) / freqEdge));

        const float amount = inTime * inFreq;   // 0 outside .. 1 inside
        return std::pow (10.0f, b.gainDb * amount / 20.0f);
    }
}

void process (juce::AudioBuffer<float>& audio, double rate, const std::vector<Box>& boxes)
{
    if (boxes.empty() || audio.getNumSamples() == 0)
        return;

    juce::dsp::FFT fft (fftOrder);
    const auto& window = hann();
    const int n = audio.getNumSamples();
    const int frames = n / hop + 3;   // centred frames from -fftSize/2 to past the end

    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
    {
        // (index = sample + fftSize; the last frame reaches n + 2.5 fftSize)
        std::vector<float> out ((size_t) (n + 3 * fftSize), 0.0f), norm ((size_t) (n + 3 * fftSize), 0.0f);
        std::vector<float> buffer ((size_t) fftSize * 2);
        const float* in = audio.getReadPointer (ch);

        for (int f = 0; f < frames; ++f)
        {
            const int start = f * hop - fftSize / 2;   // centred frames
            std::fill (buffer.begin(), buffer.end(), 0.0f);

            for (int i = 0; i < fftSize; ++i)
                if (const int s = start + i; s >= 0 && s < n)
                    buffer[(size_t) i] = in[s] * window[(size_t) i];

            fft.performRealOnlyForwardTransform (buffer.data());
            const double t = (start + fftSize / 2) / rate;

            for (int bin = 0; bin <= fftSize / 2; ++bin)
            {
                const float hz = (float) (bin * rate / fftSize);
                float gain = 1.0f;

                for (auto& b : boxes)
                    gain *= boxGain (b, t, hz);

                buffer[(size_t) bin * 2] *= gain;
                buffer[(size_t) bin * 2 + 1] *= gain;
            }

            fft.performRealOnlyInverseTransform (buffer.data());

            for (int i = 0; i < fftSize; ++i)
            {
                const int s = start + i + fftSize;   // (offset: start may be negative)
                out[(size_t) s] += buffer[(size_t) i] * window[(size_t) i];
                norm[(size_t) s] += window[(size_t) i] * window[(size_t) i];
            }
        }

        float* dest = audio.getWritePointer (ch);

        for (int i = 0; i < n; ++i)
            dest[i] = out[(size_t) (i + fftSize)] / juce::jmax (1.0e-6f, norm[(size_t) (i + fftSize)]);
    }
}

//==============================================================================
namespace
{
    // The spectrogram as an image: frames across, log-frequency rows up, dB as colour.
    juce::Image makeSpectrogram (const juce::AudioBuffer<float>& audio, double rate, int height)
    {
        juce::dsp::FFT fft (fftOrder);
        const auto& window = hann();
        const int n = audio.getNumSamples();
        const int frames = juce::jmax (1, n / hop);
        juce::Image image (juce::Image::RGB, frames, height, true);
        std::vector<float> buffer ((size_t) fftSize * 2);
        const float minHz = 20.0f, maxHz = (float) juce::jmin (20000.0, rate * 0.5);

        auto colour = [] (float db)   // -90..0 dB: black, blue, purple, orange, yellow-white
        {
            const float v = juce::jlimit (0.0f, 1.0f, (db + 90.0f) / 90.0f);
            static const juce::Colour stops[] = { juce::Colour (0xff050608), juce::Colour (0xff1b1f6b), juce::Colour (0xff7a1f8c),
                                                  juce::Colour (0xffe0602a), juce::Colour (0xfff6d860), juce::Colour (0xfffffff0) };
            const float pos = v * 5.0f;
            const int i = juce::jmin (4, (int) pos);
            return stops[i].interpolatedWith (stops[i + 1], pos - (float) i);
        };

        for (int f = 0; f < frames; ++f)
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            const int start = f * hop - fftSize / 2;

            for (int i = 0; i < fftSize; ++i)
                if (const int s = start + i; s >= 0 && s < n)
                {
                    float v = 0.0f;

                    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                        v += audio.getSample (ch, s);

                    buffer[(size_t) i] = v / (float) audio.getNumChannels() * window[(size_t) i];
                }

            fft.performFrequencyOnlyForwardTransform (buffer.data());

            for (int y = 0; y < height; ++y)
            {
                const float hz = minHz * std::pow (maxHz / minHz, 1.0f - (float) y / (float) (height - 1));
                const int bin = juce::jlimit (0, fftSize / 2, juce::roundToInt (hz * fftSize / rate));
                const float magnitude = buffer[(size_t) bin] / (fftSize * 0.25f);
                image.setPixelAt (f, y, colour (juce::Decibels::gainToDecibels (magnitude, -120.0f)));
            }
        }

        return image;
    }

    class SpectralComponent : public juce::Component
    {
    public:
        explicit SpectralComponent (te::AudioClipBase& c) : clip (&c)
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            const auto file = c.getSourceFileReference().getFile();

            if (std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (file) })
            {
                rate = reader->sampleRate;
                const auto start = (juce::int64) (c.getPosition().getOffset().inSeconds() * rate);
                const auto length = juce::jmin ((juce::int64) (c.getPosition().getLength().inSeconds() * rate), reader->lengthInSamples - start);
                original.setSize ((int) reader->numChannels, (int) juce::jmax ((juce::int64) 1, length));
                reader->read (&original, 0, original.getNumSamples(), start, true, true);
            }

            edited = original;
            refreshImage();

            for (auto* b : { &attenuateButton, &removeButton, &boostButton, &undoButton, &applyButton, &cancelButton })
            {
                addAndMakeVisible (b);
                b->setWantsKeyboardFocus (false);
            }

            addAndMakeVisible (amount);
            amount.setRange (-60.0, 0.0, 1.0);
            amount.setValue (-20.0, juce::dontSendNotification);
            amount.setTextValueSuffix (" dB");
            amount.setSliderStyle (juce::Slider::LinearHorizontal);
            amount.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 60, 22);

            attenuateButton.onClick = [this] { applyBox ((float) amount.getValue()); };
            removeButton.onClick = [this] { applyBox (-80.0f); };
            boostButton.onClick = [this] { applyBox (6.0f); };
            undoButton.onClick = [this] { undo(); };
            applyButton.onClick = [this] { commit(); };
            cancelButton.onClick = [this] { if (onClose) onClose(); };
            applyButton.setColour (juce::TextButton::buttonColourId, PT::toolSelected);
            updateButtons();
            setSize (1100, 560);
        }

        std::function<void()> onClose;

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            auto area = spectrumArea().toFloat();
            g.drawImage (image, area, juce::RectanglePlacement::stretchToFit);

            // Frequency labels, log scale.
            g.setFont (juce::FontOptions (10.5f));

            for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            {
                const float y = yOf (hz);
                g.setColour (juce::Colours::white.withAlpha (0.12f));
                g.drawHorizontalLine ((int) y, area.getX(), area.getRight());
                g.setColour (PT::textSecondary);
                g.drawText (hz >= 1000.0f ? juce::String (hz / 1000.0f, 0) + "k" : juce::String ((int) hz), 2, (int) y - 7, 36, 14, juce::Justification::centredRight);
            }

            // Time labels.
            const double length = edited.getNumSamples() / rate;

            for (double t = 0.0; t <= length; t += length > 20.0 ? 5.0 : 1.0)
            {
                const float x = xOf (t);
                g.setColour (PT::textSecondary);
                g.drawText (juce::String (t, 0) + " s", (int) x - 20, (int) area.getBottom() + 2, 40, 14, juce::Justification::centred);
            }

            // Applied boxes (faint) and the current selection.
            for (auto& b : applied)
            {
                g.setColour (juce::Colours::white.withAlpha (0.35f));
                g.drawRect (boxRect (b), 1.0f);
            }

            if (! selection.isEmpty())
            {
                g.setColour (juce::Colour (0xff58a6f5).withAlpha (0.18f));
                g.fillRect (selection);
                g.setColour (juce::Colour (0xff58a6f5));
                g.drawRect (selection, 1.5f);
            }

            g.setColour (PT::textSecondary);
            g.drawText ("Drag a box around a sound, then turn it down, remove it or boost it. Apply writes a new file for the clip.",
                        getLocalBounds().removeFromTop (34).withTrimmedLeft (560).reduced (6, 0), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto bar = getLocalBounds().removeFromTop (34).reduced (6, 5);
            amount.setBounds (bar.removeFromLeft (190));
            bar.removeFromLeft (6);
            attenuateButton.setBounds (bar.removeFromLeft (84));
            removeButton.setBounds (bar.removeFromLeft (76).translated (4, 0));
            boostButton.setBounds (bar.removeFromLeft (76).translated (8, 0));
            undoButton.setBounds (bar.removeFromLeft (64).translated (12, 0));

            auto bottom = getLocalBounds().removeFromBottom (36).reduced (8, 5);
            cancelButton.setBounds (bottom.removeFromRight (90));
            bottom.removeFromRight (8);
            applyButton.setBounds (bottom.removeFromRight (160));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            dragStart = e.position;
            selection = {};
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            selection = juce::Rectangle<float> (dragStart, e.position).getIntersection (spectrumArea().toFloat());
            updateButtons();
            repaint();
        }

    private:
        te::AudioClipBase::Ptr clip;
        double rate = 44100.0;
        juce::AudioBuffer<float> original, edited;
        std::vector<Box> applied;
        std::vector<juce::AudioBuffer<float>> history;
        juce::Image image;
        juce::Rectangle<float> selection;
        juce::Point<float> dragStart;
        juce::Slider amount;
        juce::TextButton attenuateButton { "Turn Down" }, removeButton { "Remove" }, boostButton { "Boost +6" }, undoButton { "Undo" },
                         applyButton { "Apply to Clip" }, cancelButton { "Close" };

        static constexpr float minHz = 20.0f;
        float maxHz() const   { return (float) juce::jmin (20000.0, rate * 0.5); }

        juce::Rectangle<int> spectrumArea() const   { return getLocalBounds().withTrimmedTop (38).withTrimmedBottom (54).withTrimmedLeft (40).withTrimmedRight (8); }

        float yOf (float hz) const
        {
            auto a = spectrumArea().toFloat();
            return a.getY() + a.getHeight() * (1.0f - std::log (hz / minHz) / std::log (maxHz() / minHz));
        }

        float hzAt (float y) const
        {
            auto a = spectrumArea().toFloat();
            return minHz * std::pow (maxHz() / minHz, 1.0f - (y - a.getY()) / a.getHeight());
        }

        float xOf (double t) const
        {
            auto a = spectrumArea().toFloat();
            return a.getX() + a.getWidth() * (float) (t / juce::jmax (0.001, edited.getNumSamples() / rate));
        }

        double timeAt (float x) const
        {
            auto a = spectrumArea().toFloat();
            return (x - a.getX()) / a.getWidth() * (edited.getNumSamples() / rate);
        }

        juce::Rectangle<float> boxRect (const Box& b) const
        {
            return juce::Rectangle<float>::leftTopRightBottom (xOf (b.startSeconds), yOf (b.highHz), xOf (b.endSeconds), yOf (b.lowHz));
        }

        void refreshImage()   { image = makeSpectrogram (edited, rate, 256); }

        void updateButtons()
        {
            for (auto* b : { &attenuateButton, &removeButton, &boostButton })
                b->setEnabled (! selection.isEmpty());

            undoButton.setEnabled (! history.empty());
            applyButton.setEnabled (! applied.empty());
        }

        void applyBox (float gainDb)
        {
            if (selection.isEmpty())
                return;

            Box b { timeAt (selection.getX()), timeAt (selection.getRight()), hzAt (selection.getBottom()), hzAt (selection.getY()), gainDb };
            history.push_back (edited);
            process (edited, rate, { b });
            applied.push_back (b);
            selection = {};
            refreshImage();
            updateButtons();
            repaint();
        }

        void undo()
        {
            if (history.empty())
                return;

            edited = history.back();
            history.pop_back();

            if (! applied.empty())
                applied.pop_back();

            refreshImage();
            updateButtons();
            repaint();
        }

        void commit()
        {
            if (clip == nullptr || applied.empty())
                return;

            auto& edit = clip->edit;
            auto sessionFile = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();
            auto source = clip->getSourceFileReference().getFile();
            auto folder = sessionFile != juce::File() ? SessionFiles::getAudioFolder (sessionFile) : source.getParentDirectory();
            folder.createDirectory();
            auto dest = folder.getNonexistentChildFile (source.getFileNameWithoutExtension() + " (spectral)", ".wav", false);

            {
                std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream().release());
                auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (edited.getNumChannels()).withBitsPerSample (24);
                auto writer = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, options) : nullptr;

                if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (edited, 0, edited.getNumSamples()))
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Spectral Edit", "Couldn't write " + dest.getFullPathName());
                    return;
                }
            }

            // The clip plays the new file from its start (it holds just the clip's part).
            edit.getUndoManager().beginNewTransaction ("Spectral Edit");
            const auto position = clip->getPosition();
            clip->getSourceFileReference().setToFile (dest, te::SourceFileReference::PathStyle::alwaysAbsolute, false);   // (absolute: relative ones resolve a folder too high)
            clip->setPosition ({ position.time, te::TimeDuration() });
            clip->setName (clip->getName().upToFirstOccurrenceOf (" (spectral)", false, false) + " (spectral)");

            if (onClose)
                onClose();
        }
    };

    class SpectralWindow : public juce::DocumentWindow
    {
    public:
        explicit SpectralWindow (te::AudioClipBase& clip)
            : DocumentWindow ("Spectral Edit - " + clip.getName(), PT::panelBg, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* content = new SpectralComponent (clip);
            content->onClose = [this] { closeButtonPressed(); };
            setContentOwned (content, true);
            setResizable (true, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override;
    };

    juce::OwnedArray<SpectralWindow>& windows()
    {
        static juce::OwnedArray<SpectralWindow> w;
        return w;
    }

    void SpectralWindow::closeButtonPressed()
    {
        auto* self = this;
        juce::MessageManager::callAsync ([self] { windows().removeObject (self); });
    }
}

void show (te::AudioClipBase& clip)
{
    // Docked under the tracks when the main window has a place for it (LowerZone.h).
    if (LowerZone::isShowing (&clip))
        return LowerZone::focus();

    if (! LowerZone::canDock())
    {
        windows().add (new SpectralWindow (clip));
        return;
    }

    auto view = std::make_unique<SpectralComponent> (clip);
    view->onClose = [] { juce::MessageManager::callAsync ([] { LowerZone::close(); }); };   // (after Apply)
    LowerZone::Content content;
    content.title = "Spectral Edit - " + clip.getName();
    content.view = std::move (view);
    content.key = &clip;
    content.floatOut = [c = te::Clip::Ptr (&clip)]
    {
        if (auto* a = dynamic_cast<te::AudioClipBase*> (c.get()))
            windows().add (new SpectralWindow (*a));
    };
    content.stillValid = [c = te::Clip::Ptr (&clip)] { return c->getTrack() != nullptr; };
    LowerZone::show (std::move (content));
}

juce::Image renderEditor (te::AudioClipBase& clip)
{
    SpectralComponent c (clip);
    c.resized();
    return c.createComponentSnapshot (c.getLocalBounds());
}
void closeAll()                       { windows().clear(); }

//==============================================================================
juce::String test (const juce::File& outFolder)
{
    juce::String report;
    const double rate = 48000.0;
    juce::AudioBuffer<float> audio (2, (int) (rate * 3.0));

    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        const double t = i / rate;
        const float v = 0.3f * (float) std::sin (juce::MathConstants<double>::twoPi * 200.0 * t)
                      + 0.3f * (float) std::sin (juce::MathConstants<double>::twoPi * 3000.0 * t);
        audio.setSample (0, i, v);
        audio.setSample (1, i, v);
    }

    // The level of one frequency over a stretch of time (Goertzel).
    auto level = [&audio, rate] (double hz, double from, double to)
    {
        const int a = (int) (from * rate), b = (int) (to * rate);
        const double w = juce::MathConstants<double>::twoPi * hz / rate, k = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;

        for (int i = a; i < b; ++i)
        {
            const double s0 = audio.getSample (0, i) + k * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const double power = s1 * s1 + s2 * s2 - k * s1 * s2;
        return juce::Decibels::gainToDecibels ((float) (std::sqrt (power) / ((b - a) * 0.5)), -150.0f);
    };

    report << "before: 3 kHz in 1-2 s " << juce::String (level (3000.0, 1.2, 1.8), 1) << " dB, 200 Hz " << juce::String (level (200.0, 1.2, 1.8), 1)
           << " dB, 3 kHz at 0-0.8 s " << juce::String (level (3000.0, 0.1, 0.7), 1) << " dB" << juce::newLine;

    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    process (audio, rate, { { 1.0, 2.0, 1500.0f, 6000.0f, -40.0f } });
    report << "a -40 dB box over 1-2 s, 1.5-6 kHz (" << juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) << " ms for 3 s of stereo)" << juce::newLine;
    report << "after:  3 kHz in 1-2 s " << juce::String (level (3000.0, 1.2, 1.8), 1) << " dB, 200 Hz " << juce::String (level (200.0, 1.2, 1.8), 1)
           << " dB, 3 kHz at 0-0.8 s " << juce::String (level (3000.0, 0.1, 0.7), 1) << " dB" << juce::newLine;

    outFolder.createDirectory();
    auto image = makeSpectrogram (audio, rate, 256);
    juce::FileOutputStream out (outFolder.getChildFile ("spectrogram.png"));
    juce::PNGImageFormat().writeImageToStream (image.rescaled (900, 256), out);
    return report;
}
}
