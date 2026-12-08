#include "NoiseReduction.h"
#include "ClipProcess.h"
#include "pt/PTColours.h"

namespace NoiseReduction
{
namespace
{
    constexpr int fftOrder = 11, fftSize = 1 << fftOrder, hop = fftSize / 4, numBins = fftSize / 2 + 1;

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

    // Power per bin of each frame (frames hop apart), averaged over the channels -- each
    // channel's own, since process() works on them one by one.
    template <typename Callback>
    void forEachFramePower (const juce::AudioBuffer<float>& audio, int start, int length, Callback&& callback)
    {
        juce::dsp::FFT fft (fftOrder);
        std::vector<float> buffer ((size_t) fftSize * 2);
        const auto& window = hann();
        const int channels = audio.getNumChannels();

        for (int frameStart = start; frameStart + fftSize <= start + length; frameStart += hop)
        {
            std::vector<float> power ((size_t) numBins, 0.0f);

            for (int ch = 0; ch < channels; ++ch)
            {
                const float* in = audio.getReadPointer (ch);

                for (int i = 0; i < fftSize; ++i)
                    buffer[(size_t) i] = in[frameStart + i] * window[(size_t) i];

                std::fill (buffer.begin() + fftSize, buffer.end(), 0.0f);
                fft.performRealOnlyForwardTransform (buffer.data());

                for (int bin = 0; bin < numBins; ++bin)
                    power[(size_t) bin] += (buffer[(size_t) bin * 2] * buffer[(size_t) bin * 2]
                                             + buffer[(size_t) bin * 2 + 1] * buffer[(size_t) bin * 2 + 1]) / (float) channels;
            }

            callback (power);
        }
    }
}

Profile learn (const juce::AudioBuffer<float>& audio, int start, int length)
{
    start = juce::jlimit (0, audio.getNumSamples(), start);
    length = juce::jlimit (0, audio.getNumSamples() - start, length);
    Profile sum ((size_t) numBins, 0.0f);
    int frames = 0;

    forEachFramePower (audio, start, length, [&] (const std::vector<float>& power)
    {
        for (int bin = 0; bin < numBins; ++bin)
            sum[(size_t) bin] += power[(size_t) bin];

        ++frames;
    });

    if (frames == 0)
        return {};

    for (auto& v : sum)
        v /= (float) frames;

    return sum;
}

Profile learnFromQuietest (const juce::AudioBuffer<float>& audio, double fraction)
{
    // Every frame's power, then the average of the quietest ones (by total energy).
    std::vector<std::vector<float>> frames;
    forEachFramePower (audio, 0, audio.getNumSamples(), [&] (const std::vector<float>& power) { frames.push_back (power); });

    if (frames.empty())
        return {};

    std::vector<std::pair<double, size_t>> energy;

    for (size_t i = 0; i < frames.size(); ++i)
    {
        double e = 0.0;

        for (auto p : frames[i])
            e += p;

        if (e > 1.0e-12)   // (digital silence isn't the noise)
            energy.push_back ({ e, i });
    }

    if (energy.empty())
        return {};

    std::sort (energy.begin(), energy.end());
    const size_t count = juce::jmax ((size_t) 1, (size_t) (energy.size() * fraction));
    Profile sum ((size_t) numBins, 0.0f);

    for (size_t k = 0; k < count; ++k)
        for (int bin = 0; bin < numBins; ++bin)
            sum[(size_t) bin] += frames[energy[k].second][(size_t) bin];

    for (auto& v : sum)
        v /= (float) count;

    return sum;
}

void process (juce::AudioBuffer<float>& audio, const Profile& noise, const Settings& settings)
{
    if ((int) noise.size() != numBins || audio.getNumSamples() == 0)
        return;

    juce::dsp::FFT fft (fftOrder);
    const auto& window = hann();
    const int n = audio.getNumSamples();
    const int frames = n / hop + 3;
    const float floorGain = juce::Decibels::decibelsToGain (-std::abs (settings.reductionDb));
    const float alpha = juce::jmax (0.1f, settings.sensitivity);

    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
    {
        std::vector<float> out ((size_t) (n + 3 * fftSize), 0.0f), norm ((size_t) (n + 3 * fftSize), 0.0f);
        std::vector<float> buffer ((size_t) fftSize * 2), gains ((size_t) numBins), previous ((size_t) numBins, 1.0f);
        const float* in = audio.getReadPointer (ch);

        for (int f = 0; f < frames; ++f)
        {
            const int start = f * hop - fftSize / 2;
            std::fill (buffer.begin(), buffer.end(), 0.0f);

            for (int i = 0; i < fftSize; ++i)
                if (const int s = start + i; s >= 0 && s < n)
                    buffer[(size_t) i] = in[s] * window[(size_t) i];

            fft.performRealOnlyForwardTransform (buffer.data());

            // A Wiener gain per bin from its signal-to-noise ratio, estimated the
            // "decision-directed" way (Ephraim & Malah): mostly from what the last
            // frame kept, so the noise's own random peaks don't open it up -- the
            // usual cause of watery "musical noise".
            for (int bin = 0; bin < numBins; ++bin)
            {
                const float re = buffer[(size_t) bin * 2], im = buffer[(size_t) bin * 2 + 1];
                const float noisePower = juce::jmax (1.0e-20f, alpha * noise[(size_t) bin]);
                const float post = (re * re + im * im) / noisePower;   // this frame's SNR
                const float prior = 0.98f * previous[(size_t) bin] + 0.02f * juce::jmax (0.0f, post - 1.0f);
                const float g = juce::jmax (floorGain, prior / (1.0f + prior));
                gains[(size_t) bin] = g;
                previous[(size_t) bin] = g * g * post;   // (what was kept, for the next frame)
            }

            // A little smoothing across neighbouring bins.
            for (int bin = 0; bin < numBins; ++bin)
            {
                const float g = 0.25f * gains[(size_t) juce::jmax (0, bin - 1)] + 0.5f * gains[(size_t) bin]
                                + 0.25f * gains[(size_t) juce::jmin (numBins - 1, bin + 1)];
                buffer[(size_t) bin * 2] *= g;
                buffer[(size_t) bin * 2 + 1] *= g;
            }

            fft.performRealOnlyInverseTransform (buffer.data());

            for (int i = 0; i < fftSize; ++i)
            {
                const int s = start + i + fftSize;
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
juce::String apply (te::AudioClipBase& clip, std::optional<te::TimeRange> noiseInSession, const Settings& settings)
{
    juce::AudioBuffer<float> audio;
    double rate = 44100.0;

    if (! ClipProcess::readAudio (clip, audio, rate))
        return "Couldn't read the clip's audio file.";

    Profile profile;

    if (noiseInSession)
    {
        const auto overlap = noiseInSession->getIntersectionWith (clip.getPosition().time);
        const int start = (int) ((overlap.getStart() - clip.getPosition().getStart()).inSeconds() * rate);
        profile = learn (audio, start, (int) (overlap.getLength().inSeconds() * rate));

        if (profile.empty())
            return "The selection over this clip is too short to learn the noise from -- select at least a tenth of a second of noise alone.";
    }
    else
    {
        profile = learnFromQuietest (audio);

        if (profile.empty())
            return "The clip is silent -- there's no noise to learn.";
    }

    process (audio, profile, settings);
    return ClipProcess::replaceAudio (clip, audio, rate, "denoised", "Reduce Noise");
}

//==============================================================================
void showDialog (te::AudioClipBase& clip, te::TimeRange selection)
{
    const auto overlap = selection.getIntersectionWith (clip.getPosition().time);
    const bool canUseSelection = overlap.getLength().inSeconds() >= 0.1;

    auto* w = new juce::AlertWindow ("Reduce Noise - " + clip.getName(),
                                     canUseSelection ? "The noise is learnt from the time selection over this clip ("
                                                         + juce::String (overlap.getLength().inSeconds(), 2) + " s) -- it should hold only noise "
                                                         "(a gap before the singing, the amp humming between takes)."
                                                     : "No time selection over this clip, so the noise is learnt from its quietest moments. "
                                                       "For the best result, select a stretch of noise alone first.",
                                     juce::MessageBoxIconType::NoIcon);
    w->addComboBox ("reduction", { "6 dB (gentle)", "12 dB", "18 dB", "24 dB", "36 dB (strong)" }, "Reduction");
    w->getComboBoxComponent ("reduction")->setSelectedItemIndex (1);
    w->addComboBox ("sensitivity", { "Low (only what's clearly noise)", "Medium", "High (more taken out)" }, "Sensitivity");
    w->getComboBoxComponent ("sensitivity")->setSelectedItemIndex (1);
    w->addButton ("Reduce", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    te::Clip::Ptr clipPtr (&clip);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, clipPtr, canUseSelection, overlap] (int r)
    {
        auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get());

        if (r == 0 || ac == nullptr)
            return;

        const float reductions[] = { 6.0f, 12.0f, 18.0f, 24.0f, 36.0f };
        const float sensitivities[] = { 1.0f, 1.5f, 2.5f };
        Settings s;
        s.reductionDb = reductions[juce::jlimit (0, 4, w->getComboBoxComponent ("reduction")->getSelectedItemIndex())];
        s.sensitivity = sensitivities[juce::jlimit (0, 2, w->getComboBoxComponent ("sensitivity")->getSelectedItemIndex())];

        if (auto error = apply (*ac, canUseSelection ? std::optional<te::TimeRange> (overlap) : std::nullopt, s); error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Reduce Noise", error);
    }), true);
}

//==============================================================================
juce::String test()
{
    juce::String r;
    const double rate = 48000.0;
    const int n = (int) (rate * 3.0);
    juce::AudioBuffer<float> original (2, n);
    juce::Random random (42);

    // 1 s of hiss alone (about -40 dB RMS), then 2 s of a -12 dB tone in the same hiss.
    for (int i = 0; i < n; ++i)
    {
        const float hiss = (random.nextFloat() * 2.0f - 1.0f) * 0.0173f;
        const float tone = i >= (int) rate ? 0.25f * std::sin (juce::MathConstants<float>::twoPi * 440.0f * (float) i / (float) rate) : 0.0f;
        original.setSample (0, i, tone + hiss);
        original.setSample (1, i, tone + (random.nextFloat() * 2.0f - 1.0f) * 0.0173f);
    }

    auto rmsDb = [] (const juce::AudioBuffer<float>& b, double from, double to, double sr)
    {
        return juce::Decibels::gainToDecibels (b.getRMSLevel (0, (int) (from * sr), (int) ((to - from) * sr)), -150.0f);
    };

    // The tone's level alone (to see it's kept): a narrow measure, its own amplitude.
    auto toneDb = [] (const juce::AudioBuffer<float>& b, double sr)
    {
        double re = 0.0, im = 0.0;
        const int from = (int) (1.5 * sr), count = (int) sr;

        for (int i = 0; i < count; ++i)
        {
            const double ph = juce::MathConstants<double>::twoPi * 440.0 * (from + i) / sr;
            re += b.getSample (0, from + i) * std::cos (ph);
            im += b.getSample (0, from + i) * std::sin (ph);
        }

        return juce::Decibels::gainToDecibels ((float) (2.0 * std::sqrt (re * re + im * im) / count), -150.0f);
    };

    r << "before: hiss alone " << juce::String (rmsDb (original, 0.2, 0.9, rate), 1) << " dB, tone " << juce::String (toneDb (original, rate), 2) << " dB"
      << ", tone + hiss " << juce::String (rmsDb (original, 1.5, 2.5, rate), 1) << " dB" << juce::newLine;

    for (auto [name, fromNoise] : { std::pair { "learnt from the first second", true }, std::pair { "learnt from the quietest parts", false } })
    {
        for (float reduction : { 12.0f, 24.0f })
        {
            auto audio = original;
            auto profile = fromNoise ? learn (audio, 0, (int) rate) : learnFromQuietest (audio);
            Settings s;
            s.reductionDb = reduction;
            process (audio, profile, s);

            r << name << ", " << (int) reduction << " dB: hiss alone " << juce::String (rmsDb (audio, 0.2, 0.9, rate), 1)
              << " dB, tone " << juce::String (toneDb (audio, rate), 2) << " dB, tone + what's left " << juce::String (rmsDb (audio, 1.5, 2.5, rate), 1) << " dB" << juce::newLine;
        }
    }

    return r;
}
}
