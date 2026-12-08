#pragma once

#include <JuceHeader.h>
#include <vector>

// YIN (de Cheveigne & Kawahara) on audio decimated by 2. Used by the Tuner
// (message thread) and ToneMatic Tune (audio thread): prepare() allocates,
// detect() doesn't.
class PitchDetector
{
public:
    void prepare (int maxSamples)
    {
        y.assign ((size_t) maxSamples / 2 + 1, 0.0f);
        d.assign ((size_t) maxSamples / 2 + 2, 0.0f);
    }

    // The fundamental of x[0..n) in Hz, or 0 when there's no clear pitch.
    float detect (const float* x, int n, double rate, float minHz, float maxHz, float threshold = 0.12f)
    {
        if ((size_t) n / 2 > y.size())
            return 0.0f;

        const int size = n / 2;

        for (int i = 0; i < size; ++i)
            y[(size_t) i] = 0.5f * (x[i * 2] + x[i * 2 + 1]);

        const double r = rate / 2.0;
        const int maxTau = juce::jmin (size / 2, (int) (r / minHz));
        const int minTau = juce::jmax (2, (int) (r / maxHz));
        const int window = size - maxTau;

        float energy = 0.0f;
        for (int i = 0; i < size; ++i)
            energy += y[(size_t) i] * y[(size_t) i];

        if (energy / (float) size < 1.0e-7f || window < 64) // silence
            return 0.0f;

        for (int tau = 1; tau <= maxTau; ++tau)
        {
            float sum = 0.0f;

            for (int i = 0; i < window; ++i)
            {
                const float diff = y[(size_t) i] - y[(size_t) (i + tau)];
                sum += diff * diff;
            }

            d[(size_t) tau] = sum;
        }

        // Cumulative mean normalised difference...
        float running = 0.0f;
        d[0] = 1.0f;

        for (int tau = 1; tau <= maxTau; ++tau)
        {
            running += d[(size_t) tau];
            d[(size_t) tau] = running > 0.0f ? d[(size_t) tau] * (float) tau / running : 1.0f;
        }

        // ...and its first dip under the threshold, followed to its bottom.
        int best = -1;

        for (int tau = minTau; tau <= maxTau && best < 0; ++tau)
        {
            if (d[(size_t) tau] < threshold)
            {
                while (tau + 1 <= maxTau && d[(size_t) tau + 1] < d[(size_t) tau])
                    ++tau;

                best = tau;
            }
        }

        if (best < 1 || best >= maxTau)
            return 0.0f;

        // Parabolic interpolation around the dip.
        const float a = d[(size_t) best - 1], b = d[(size_t) best], c = d[(size_t) best + 1];
        const float denom = a - 2.0f * b + c;
        const float shift = std::abs (denom) > 1.0e-9f ? 0.5f * (a - c) / denom : 0.0f;
        return (float) (r / ((float) best + juce::jlimit (-1.0f, 1.0f, shift)));
    }

private:
    std::vector<float> y, d;
};
