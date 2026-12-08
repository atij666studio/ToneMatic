#pragma once

#include <JuceHeader.h>
#include <vector>
#include <array>

// Loudness metering to ITU-R BS.1770-4 / EBU R128, the way streaming
// services measure a master:
//  - Momentary (400 ms), Short-term (3 s) and Integrated loudness in LUFS,
//    the integrated one gated (-70 LUFS absolute, -10 LU relative)
//  - Loudness Range (LRA, EBU Tech 3342: 10th..95th percentile of the
//    gated short-term values)
//  - True peak (4x oversampled, dBTP) and sample peak, as running maxima
// Stereo (or mono, by passing the same channel twice -- which counts it
// once, as the standard does for a mono file). Used live by the Master
// tab and offline to measure a reference track or a rendered mix.
class LoudnessMeter
{
public:
    static constexpr float silence = -100.0f;

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        hopSize = juce::jmax (1, juce::roundToInt (sampleRate * 0.1)); // 100 ms
        makeKWeighting();
        prepareTruePeak();
        reset();
    }

    // Clears everything, including the integrated value and the maxima.
    void reset()
    {
        for (auto& c : channels)
            c = {};

        hopPower.fill (0.0);
        hopIndex = hopCount = samplesInHop = 0;
        gatedBlocks.clear();
        shortTermValues.clear();
        momentaryLufs = shortTermLufs = silence;
        truePeakMax = samplePeakMax = 0.0f;
        hopAccumulator = 0.0;
    }

    void process (const float* left, const float* right, int numSamples, bool isMono = false)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float l = left[i], r = right[i];
            samplePeakMax = juce::jmax (samplePeakMax, std::abs (l), std::abs (r));
            truePeakMax = juce::jmax (truePeakMax, truePeak (0, l), isMono ? 0.0f : truePeak (1, r));

            auto kl = kWeight (0, l);
            auto kr = isMono ? 0.0 : kWeight (1, r);
            hopAccumulator += kl * kl + kr * kr;

            if (++samplesInHop >= hopSize)
                finishHop();
        }
    }

    float getMomentary() const noexcept    { return momentaryLufs; }
    float getShortTerm() const noexcept    { return shortTermLufs; }
    float getIntegrated() const            { return gatedLoudness (gatedBlocks, -10.0); }

    float getLoudnessRange() const
    {
        // Short-term values above -70 LUFS and above (their integrated - 20 LU).
        std::vector<double> powers;

        for (auto v : shortTermValues)
            if (v > -70.0f)
                powers.push_back (std::pow (10.0, (v + 0.691) / 10.0));

        if (powers.size() < 2)
            return 0.0f;

        double mean = 0.0;
        for (auto p : powers) mean += p;
        auto threshold = toLufs (mean / (double) powers.size()) - 20.0;

        std::vector<float> kept;

        for (auto v : shortTermValues)
            if (v > -70.0f && v > threshold)
                kept.push_back (v);

        if (kept.size() < 2)
            return 0.0f;

        std::sort (kept.begin(), kept.end());
        auto at = [&kept] (double q) { return kept[(size_t) juce::jlimit (0, (int) kept.size() - 1, (int) std::round (q * (double) (kept.size() - 1)))]; };
        return at (0.95) - at (0.10);
    }

    float getTruePeakDb() const noexcept    { return juce::Decibels::gainToDecibels (truePeakMax, silence); }
    float getSamplePeakDb() const noexcept  { return juce::Decibels::gainToDecibels (samplePeakMax, silence); }

    // How much programme has been measured (seconds), for "is this enough
    // to judge?" decisions.
    double getMeasuredSeconds() const noexcept   { return (double) hopCount * 0.1; }

    // A whole file, offline (the Master tab's reference track, the
    // assistant's analysis). Returns integrated LUFS (or silence).
    static float measureIntegrated (const juce::AudioBuffer<float>& audio, double rate, float* truePeakDb = nullptr)
    {
        LoudnessMeter m;
        m.prepare (rate);
        auto* l = audio.getReadPointer (0);
        auto* r = audio.getReadPointer (juce::jmin (1, audio.getNumChannels() - 1));
        m.process (l, r, audio.getNumSamples(), audio.getNumChannels() == 1);

        if (truePeakDb != nullptr)
            *truePeakDb = m.getTruePeakDb();

        return m.getIntegrated();
    }

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    };

    struct ChannelState
    {
        double z1[2] {}, z2[2] {};       // the two K-weighting stages
        std::array<float, 16> history {}; // true-peak interpolation input
        int historyPos = 0;
    };

    double sampleRate = 48000.0;
    int hopSize = 4800;
    Biquad stage[2];
    std::array<ChannelState, 2> channels;

    // 100 ms hops: 4 make a momentary (400 ms) block, 30 a short-term (3 s) one.
    std::array<double, 30> hopPower {};
    int hopIndex = 0, hopCount = 0, samplesInHop = 0;
    double hopAccumulator = 0.0;

    std::vector<double> gatedBlocks;   // 400 ms block powers over -70 LUFS
    std::vector<float> shortTermValues;
    float momentaryLufs = silence, shortTermLufs = silence;
    float truePeakMax = 0.0f, samplePeakMax = 0.0f;

    // 4x oversampling FIR (windowed sinc), split into 4 phases of 12 taps.
    static constexpr int tpPhases = 4, tpTaps = 12;
    std::array<std::array<float, tpTaps>, tpPhases> tpCoeffs {};

    static double toLufs (double power)   { return power > 0.0 ? -0.691 + 10.0 * std::log10 (power) : (double) silence; }

    static float gatedLoudness (const std::vector<double>& blocks, double relativeGate)
    {
        if (blocks.empty())
            return silence;

        double sum = 0.0;
        for (auto p : blocks) sum += p;
        auto threshold = toLufs (sum / (double) blocks.size()) + relativeGate;

        double gatedSum = 0.0;
        int n = 0;

        for (auto p : blocks)
            if (toLufs (p) > threshold)
                gatedSum += p, ++n;

        return n > 0 ? (float) toLufs (gatedSum / n) : silence;
    }

    void makeKWeighting()
    {
        // BS.1770's two filters, recomputed for any sample rate.
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (juce::MathConstants<double>::pi * f0 / sampleRate);
            const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            stage[0] = { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                         2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
        }
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (juce::MathConstants<double>::pi * f0 / sampleRate);
            const double a0 = 1.0 + K / Q + K * K;
            stage[1] = { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
        }
    }

    double kWeight (int ch, float x)
    {
        auto& c = channels[(size_t) ch];
        double v = x;

        for (int s = 0; s < 2; ++s)
        {
            auto& f = stage[s];
            auto y = f.b0 * v + c.z1[s];
            c.z1[s] = f.b1 * v - f.a1 * y + c.z2[s];
            c.z2[s] = f.b2 * v - f.a2 * y;
            v = y;
        }

        return v;
    }

    void prepareTruePeak()
    {
        // A low-pass at the original Nyquist for 4x upsampling.
        const int total = tpPhases * tpTaps;

        for (int i = 0; i < total; ++i)
        {
            const double n = i - (total - 1) / 2.0;
            const double x = n / tpPhases;
            const double sinc = std::abs (x) < 1e-9 ? 1.0 : std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x);
            const double window = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * (i + 0.5) / total);
            tpCoeffs[(size_t) (i % tpPhases)][(size_t) (i / tpPhases)] = (float) (sinc * window);
        }
    }

    float truePeak (int ch, float x)
    {
        auto& c = channels[(size_t) ch];
        c.history[(size_t) c.historyPos] = x;
        c.historyPos = (c.historyPos + 1) & 15;

        float peak = std::abs (x);

        for (int p = 0; p < tpPhases; ++p)
        {
            float acc = 0.0f;

            for (int t = 0; t < tpTaps; ++t)
                acc += tpCoeffs[(size_t) p][(size_t) t] * c.history[(size_t) ((c.historyPos - 1 - t) & 15)];

            peak = juce::jmax (peak, std::abs (acc));
        }

        return peak;
    }

    void finishHop()
    {
        hopPower[(size_t) hopIndex] = hopAccumulator / (double) samplesInHop;
        hopIndex = (hopIndex + 1) % (int) hopPower.size();
        ++hopCount;
        hopAccumulator = 0.0;
        samplesInHop = 0;

        auto average = [this] (int hops)
        {
            hops = juce::jmin (hops, hopCount);
            double sum = 0.0;

            for (int i = 1; i <= hops; ++i)
                sum += hopPower[(size_t) ((hopIndex - i + (int) hopPower.size()) % (int) hopPower.size())];

            return hops > 0 ? sum / hops : 0.0;
        };

        auto momentaryPower = average (4);
        momentaryLufs = (float) toLufs (momentaryPower);

        if (hopCount >= 4 && momentaryLufs > -70.0f)
            gatedBlocks.push_back (momentaryPower);

        shortTermLufs = (float) toLufs (average (30));

        if (hopCount >= 30)
            shortTermValues.push_back (shortTermLufs);
    }
};
