#include "AudioRepair.h"

namespace tonematic::dsp
{
void AudioRepair::prepare (double sampleRate, int numChannels)
{
    rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxClickLength = juce::jlimit (16, maxRegion, juce::roundToInt (rate * 0.002));   // 2 ms

    channels.assign ((size_t) juce::jmax (1, numChannels), {});

    for (auto& c : channels)
    {
        c.input.assign (ringSize, 0.0f);
        c.repaired.assign (ringSize, 0.0f);
    }

    x.assign (window, 0.0);
    taper.resize (window);

    for (int i = 0; i < window; ++i)
        taper[(size_t) i] = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (i + 0.5) / window);

    ar.assign (order + 1, 0.0);
    arAuto.assign (order + 1, 0.0);
    forward.assign (window, 0.0);
    backward.assign (window, 0.0);
    detect.assign (window, 0.0);
    magnitudes.reserve (window);
    matrix.assign ((size_t) (maxRegion * maxRegion), 0.0);
    rhs.assign (maxRegion, 0.0);

    gain.reset (rate, 0.05);
    gain.setCurrentAndTargetValue (1.0f);
    reset();
}

void AudioRepair::reset()
{
    for (auto& c : channels)
    {
        std::fill (c.input.begin(), c.input.end(), 0.0f);
        std::fill (c.repaired.begin(), c.repaired.end(), 0.0f);
    }

    written = 0;
    sinceProcess = 0;
    clicksRepaired = 0;
    clipsRepaired = 0;
}

void AudioRepair::process (float* const* data, int numChannels, int numSamples, const Settings& settings)
{
    const int used = juce::jmin (numChannels, (int) channels.size());
    const bool active = settings.clickSensitivity > 0.0f || settings.declip;
    const int latency = getLatencySamples();
    gain.setTargetValue (juce::Decibels::decibelsToGain (settings.outputDb));

    if (written == 0)
        gain.setCurrentAndTargetValue (gain.getTargetValue());   // (no fade in from where it was)

    for (int i = 0; i < numSamples; ++i)
    {
        const auto index = (size_t) (written & ringMask);

        for (int ch = 0; ch < used; ++ch)
            channels[(size_t) ch].input[index] = channels[(size_t) ch].repaired[index] = data[ch][i];

        ++written;

        if (++sinceProcess == hop)
        {
            sinceProcess = 0;

            if (active && written >= window)
                for (int ch = 0; ch < used; ++ch)
                    processWindow (channels[(size_t) ch], settings);
        }

        const auto out = written - 1 - latency;
        const float g = gain.getNextValue();

        for (int ch = 0; ch < used; ++ch)
        {
            if (out < 0)
            {
                data[ch][i] = 0.0f;
                continue;
            }

            auto& c = channels[(size_t) ch];
            const auto o = (size_t) (out & ringMask);
            data[ch][i] = g * (settings.listenToRemoved ? c.input[o] - c.repaired[o] : c.repaired[o]);
        }
    }
}

void AudioRepair::processBuffer (juce::AudioBuffer<float>& audio, double sampleRate, const Settings& settings, int* clicks, int* clips)
{
    AudioRepair repair;
    repair.prepare (sampleRate, audio.getNumChannels());
    const int latency = repair.getLatencySamples(), length = audio.getNumSamples();

    juce::AudioBuffer<float> work (audio.getNumChannels(), length + latency);
    work.clear();

    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        work.copyFrom (ch, 0, audio, ch, 0, length);

    for (int start = 0; start < work.getNumSamples(); start += 512)
    {
        std::vector<float*> pointers;

        for (int ch = 0; ch < work.getNumChannels(); ++ch)
            pointers.push_back (work.getWritePointer (ch, start));

        repair.process (pointers.data(), work.getNumChannels(), juce::jmin (512, work.getNumSamples() - start), settings);
    }

    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        audio.copyFrom (ch, 0, work, ch, latency, length);

    if (clicks != nullptr) *clicks = repair.clicksRepaired.load();
    if (clips != nullptr)  *clips = repair.clipsRepaired.load();
}

//==============================================================================
// One window: [context already played | hop to repair | context still to come].
// Only the part not yet played (from `context` on) is ever changed.
void AudioRepair::processWindow (Channel& c, const Settings& settings)
{
    const auto start = written - window;

    for (int i = 0; i < window; ++i)
        x[(size_t) i] = c.repaired[(size_t) ((start + i) & ringMask)];

    if (! fitPredictor())
        return;

    if (settings.declip)
        declip (settings);

    if (settings.clickSensitivity > 0.0f)
        declick (settings);

    for (int i = context; i < window; ++i)
        c.repaired[(size_t) ((start + i) & ringMask)] = (float) x[(size_t) i];
}

// Linear prediction (autocorrelation method, Levinson-Durbin): ar is the
// prediction-error filter, e[n] = sum ar[k] x[n - k], ar[0] = 1.
bool AudioRepair::fitPredictor()
{
    double r[order + 1] {};

    for (int lag = 0; lag <= order; ++lag)
        for (int i = lag; i < window; ++i)
            r[lag] += x[(size_t) i] * taper[(size_t) i] * x[(size_t) (i - lag)] * taper[(size_t) (i - lag)];

    if (r[0] < 1.0e-10)
        return false;   // silence: nothing to find

    r[0] *= 1.0 + 1.0e-6;   // (a touch of white noise: well conditioned)

    std::fill (ar.begin(), ar.end(), 0.0);
    ar[0] = 1.0;
    double error = r[0];

    for (int i = 1; i <= order; ++i)
    {
        double acc = r[i];

        for (int j = 1; j < i; ++j)
            acc += ar[(size_t) j] * r[i - j];

        const double k = -acc / error;
        double previous[order + 1];
        std::copy (ar.begin(), ar.end(), previous);

        for (int j = 1; j < i; ++j)
            ar[(size_t) j] = previous[j] + k * previous[i - j];

        ar[(size_t) i] = k;
        error *= juce::jmax (1.0e-9, 1.0 - k * k);
    }

    // The filter's own autocorrelation: the interpolation's matrix.
    for (int m = 0; m <= order; ++m)
    {
        double sum = 0.0;

        for (int k = 0; k + m <= order; ++k)
            sum += ar[(size_t) k] * ar[(size_t) (k + m)];

        arAuto[(size_t) m] = sum;
    }

    return true;
}

// Forward and backward prediction errors; a click is where both are large
// (one alone is large for a while after or before it, too).
void AudioRepair::computeResiduals()
{
    std::fill (detect.begin(), detect.end(), 0.0);

    for (int n = order; n < window - order; ++n)
    {
        double f = 0.0, b = 0.0;

        for (int k = 0; k <= order; ++k)
        {
            f += ar[(size_t) k] * x[(size_t) (n - k)];
            b += ar[(size_t) k] * x[(size_t) (n + k)];
        }

        forward[(size_t) n] = f;
        backward[(size_t) n] = b;
        detect[(size_t) n] = juce::jmin (std::abs (f), std::abs (b));
    }
}

bool AudioRepair::rebuild (int start, int length)
{
    if (length <= 0 || length > maxRegion || start - order < 0 || start + length + order > window)
        return false;

    // Minimise the prediction error over the region and its surroundings:
    // M y = -(the known samples' pull), M[i][j] = arAuto[|i - j|] (banded).
    const int n = length;
    auto at = [this, n] (int i, int j) -> double& { return matrix[(size_t) (i * n + j)]; };

    for (int i = 0; i < n; ++i)
    {
        double pull = 0.0;
        const int u = start + i;

        for (int j = u - order; j <= u + order; ++j)
            if (j < start || j >= start + length)
                pull += arAuto[(size_t) std::abs (u - j)] * x[(size_t) j];

        rhs[(size_t) i] = -pull;
    }

    // Banded Cholesky (half-bandwidth = order), in place in the lower triangle.
    for (int i = 0; i < n; ++i)
    {
        for (int j = juce::jmax (0, i - order); j <= i; ++j)
        {
            double sum = std::abs (i - j) <= order ? arAuto[(size_t) std::abs (i - j)] : 0.0;

            if (i == j)
                sum += 1.0e-9 * arAuto[0];

            for (int k = juce::jmax (0, i - order); k < j; ++k)
                sum -= at (i, k) * at (j, k);

            if (i == j)
            {
                if (sum <= 0.0)
                    return false;

                at (i, i) = std::sqrt (sum);
            }
            else
            {
                at (i, j) = sum / at (j, j);
            }
        }
    }

    // L z = rhs, then L^T y = z.
    for (int i = 0; i < n; ++i)
    {
        double sum = rhs[(size_t) i];

        for (int k = juce::jmax (0, i - order); k < i; ++k)
            sum -= at (i, k) * rhs[(size_t) k];

        rhs[(size_t) i] = sum / at (i, i);
    }

    for (int i = n; --i >= 0;)
    {
        double sum = rhs[(size_t) i];

        for (int k = i + 1; k <= juce::jmin (n - 1, i + order); ++k)
            sum -= at (k, i) * rhs[(size_t) k];

        rhs[(size_t) i] = sum / at (i, i);
    }

    for (int i = 0; i < n; ++i)
        if (! std::isfinite (rhs[(size_t) i]))
            return false;

    for (int i = 0; i < n; ++i)
        x[(size_t) (start + i)] = rhs[(size_t) i];

    return true;
}

void AudioRepair::declip (const Settings& settings)
{
    double peak = 0.0;

    for (auto v : x)
        peak = juce::jmax (peak, std::abs (v));

    // Clipped: at or over the set level; or (found by itself) identical samples
    // in the top half of the wave -- (peaks already rebuilt can be higher than the cut).
    const bool manual = settings.clipLevelDb < -0.01f;
    const double level = manual ? juce::Decibels::decibelsToGain ((double) settings.clipLevelDb) : juce::jmax (0.05, 0.5 * peak);

    auto clipped = [&] (int i)
    {
        const double v = x[(size_t) i];

        if (manual)
            return std::abs (v) >= level * 0.999;

        return std::abs (v) >= level && std::abs (v - x[(size_t) (i - 1)]) <= 1.0e-6 * juce::jmax (1.0, std::abs (v));
    };

    struct Run { int first, last, regionStart, regionLength; std::vector<double> original; };
    std::vector<Run> runs;
    const int minimumRun = manual ? 2 : 3;

    for (int i = context; i < context + hop; ++i)
    {
        if (! clipped (i))
            continue;

        int last = i;

        while (last + 1 < window - order - 1 && clipped (last + 1) && (x[(size_t) (last + 1)] > 0) == (x[(size_t) i] > 0))
            ++last;

        // (Found by itself, the run starts one before the first identical sample -- if that's not played yet.)
        const int first = juce::jmax (context, manual ? i : i - 1);

        if (last - first + 1 >= minimumRun)
        {
            const int regionStart = juce::jmax (context, first - 1), regionLength = last + 2 - regionStart;

            if (regionLength <= maxRegion && regionStart + regionLength + order <= window)
                runs.push_back ({ first, last, regionStart, regionLength,
                                  std::vector<double> (x.begin() + regionStart, x.begin() + regionStart + regionLength) });
        }

        i = last + 1;
    }

    if (runs.empty())
        return;

    // Twice: the second time with the predictor fitted to the rebuilt wave, not the flattened one.
    bool rebuilt = false;

    for (int pass = 0; pass < 2; ++pass)
    {
        if (pass == 1 && ! fitPredictor())
            break;

        for (auto& run : runs)
        {
            if (! rebuild (run.regionStart, run.regionLength))
                continue;

            // A clipped peak was at least as big as where it was cut: never smaller, never the other way.
            for (int k = run.first; k <= run.last; ++k)
            {
                const double was = run.original[(size_t) (k - run.regionStart)];
                auto& now = x[(size_t) k];

                if ((now > 0) != (was > 0) || std::abs (now) < std::abs (was))
                    now = was;
            }

            rebuilt = rebuilt || pass == 1;

            if (pass == 1)
                ++clipsRepaired;
        }
    }

    if (rebuilt)
        fitPredictor();   // (for the de-click after it)
}

void AudioRepair::declick (const Settings& settings)
{
    computeResiduals();

    // The predictor's usual error (median, robust to the clicks themselves).
    magnitudes.clear();

    for (int n = order; n < window - order; ++n)
        magnitudes.push_back (std::abs (forward[(size_t) n]));

    auto middle = magnitudes.begin() + (std::ptrdiff_t) (magnitudes.size() / 2);
    std::nth_element (magnitudes.begin(), middle, magnitudes.end());
    const double typical = 1.4826 * *middle;

    // Sensitivity 0..100: a click must stand out 16x .. 4x the usual error.
    const double factor = juce::jmap ((double) juce::jlimit (1.0f, 100.0f, settings.clickSensitivity), 1.0, 100.0, 16.0, 4.0);
    const double threshold = juce::jmax (factor * typical, 3.0e-5);
    const int join = 4;   // detections this close are one click

    // The typical prediction error over [from, to) (mean magnitude, as a standard deviation).
    constexpr int localSpan = 64;
    auto localError = [] (const std::vector<double>& e, int from, int to)
    {
        from = juce::jlimit (order, window - order, from);
        to = juce::jlimit (from, window - order, to);
        double sum = 0.0;

        for (int m = from; m < to; ++m)
            sum += std::abs (e[(size_t) m]);

        return to > from ? 1.2533 * sum / (to - from) : 0.0;
    };

    for (int n = context; n < context + hop; ++n)
    {
        if (detect[(size_t) n] <= threshold)
            continue;

        int last = n;

        for (int m = n + 1; m < window - order && m <= last + join; ++m)
            if (detect[(size_t) m] > threshold)
                last = m;

        const int regionStart = juce::jmax (context, n - 2), regionEnd = last + 3;

        // A click stands out from the audio right around it too; the start of
        // a drum hit or a consonant doesn't (what follows is just as
        // unpredictable) -- and anything longer than a click isn't one.
        double peakDetect = 0.0;

        for (int m = n; m <= last; ++m)
            peakDetect = juce::jmax (peakDetect, detect[(size_t) m]);

        const double around = juce::jmax (localError (backward, regionStart - order - localSpan, regionStart - order),
                                          localError (forward, regionEnd + order, regionEnd + order + localSpan));

        if (regionEnd - regionStart <= maxClickLength && peakDetect > factor * around
             && rebuild (regionStart, regionEnd - regionStart))
            ++clicksRepaired;

        n = regionEnd;
    }
}
}
