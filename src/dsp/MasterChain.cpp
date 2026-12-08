#include "MasterChain.h"

namespace tonematic::dsp
{
    void MasterChain::prepare (double rate)
    {
        sampleRate = rate;
        lookahead = juce::jmax (8, juce::roundToInt (sampleRate * 0.0015)); // 1.5 ms

        for (auto& d : delay)
            d.assign ((size_t) lookahead + 1, 0.0f);

        needed.assign ((size_t) lookahead + 1, 1.0f);
        box.assign ((size_t) lookahead, 1.0f);

        // A low-pass at the original Nyquist for 4x upsampling (as BS.1770's true peak).
        const int total = tpPhases * tpTaps;

        for (int i = 0; i < total; ++i)
        {
            const double n = i - (total - 1) / 2.0;
            const double x = n / tpPhases;
            const double pi = juce::MathConstants<double>::pi;
            const double sinc = std::abs (x) < 1e-9 ? 1.0 : std::sin (pi * x) / (pi * x);
            const double window = 0.5 - 0.5 * std::cos (2.0 * pi * (i + 0.5) / total);
            tpCoeffs[(size_t) (i % tpPhases)][(size_t) (i / tpPhases)] = (float) (sinc * window);
        }

        filtersValid = false;
        reset();
    }

    void MasterChain::reset()
    {
        for (auto* f : { &hp, &dcBlock, &exciteHp[0], &exciteHp[1] })
            f->clear();

        for (auto& f : tone)   f.clear();
        for (auto& f : match)  f.clear();

        for (auto* f : { &lowLp, &lowHp, &highLp, &highHp, &allpassLp, &allpassHp })
            f->clear();

        for (auto& b : bands)
            b.clear();

        for (auto& d : delay)
            std::fill (d.begin(), d.end(), 0.0f);

        std::fill (needed.begin(), needed.end(), 1.0f);
        std::fill (box.begin(), box.end(), 1.0f);
        boxSum = (double) box.size();
        released = 1.0f;
        writePos = boxPos = tpPos = preDelayPos = 0;
        std::memset (tpHistory, 0, sizeof (tpHistory));
        std::memset (preDelay, 0, sizeof (preDelay));

        for (auto* s : { &inputGain, &width, &warmth, &excite })
            s->reset (sampleRate, 0.05);
    }

    void MasterChain::updateFilters (const Settings& s)
    {
        float now[std::size (lastFilters)];
        now[0] = s.lowCutHz;

        for (int i = 0; i < 4; ++i)
            now[1 + i] = s.tone[i];

        for (int i = 0; i < matchBands; ++i)
            now[5 + i] = s.match[i];

        now[5 + matchBands] = s.matchAmount;

        if (filtersValid && std::equal (std::begin (now), std::end (now), std::begin (lastFilters)))
            return;

        const bool first = ! filtersValid;
        std::copy (std::begin (now), std::end (now), std::begin (lastFilters));
        filtersValid = true;

        using C = juce::dsp::IIR::ArrayCoefficients<float>;
        const auto g = [] (float db) { return juce::Decibels::decibelsToGain (db); };
        const float nyquistSafe = (float) sampleRate * 0.45f;

        hp.set (C::makeHighPass (sampleRate, s.lowCutHz, 0.7071f));
        tone[0].set (C::makeLowShelf (sampleRate, 100.0f, 0.7f, g (s.tone[0])));
        tone[1].set (C::makePeakFilter (sampleRate, 300.0f, 0.8f, g (s.tone[1])));
        tone[2].set (C::makePeakFilter (sampleRate, 3000.0f, 0.8f, g (s.tone[2])));
        tone[3].set (C::makeHighShelf (sampleRate, juce::jmin (12000.0f, nyquistSafe), 0.7f, g (s.tone[3])));

        // An octave apart, Q 1.41 (one octave wide): neighbours sum smoothly.
        for (int i = 0; i < matchBands; ++i)
            match[i].set (C::makePeakFilter (sampleRate, juce::jmin (matchFrequencies[i], nyquistSafe), 1.41f,
                                             g (s.match[i] * juce::jlimit (0.0f, 1.0f, s.matchAmount))));

        if (first)
        {
            lowLp.a.set (C::makeLowPass (sampleRate, 200.0f, 0.7071f));      lowLp.b = lowLp.a;
            lowHp.a.set (C::makeHighPass (sampleRate, 200.0f, 0.7071f));     lowHp.b = lowHp.a;
            highLp.a.set (C::makeLowPass (sampleRate, 3000.0f, 0.7071f));    highLp.b = highLp.a;
            highHp.a.set (C::makeHighPass (sampleRate, 3000.0f, 0.7071f));   highHp.b = highHp.a;
            allpassLp = highLp;
            allpassHp = highHp;

            for (auto& f : exciteHp)
                f.set (C::makeHighPass (sampleRate, 4000.0f, 0.7071f));

            dcBlock.set (C::makeHighPass (sampleRate, 8.0f, 0.7071f));

            for (auto* f : { &lowLp, &lowHp, &highLp, &highHp, &allpassLp, &allpassHp })
                f->clear();
        }
    }

    float MasterChain::truePeak (int ch, float x)
    {
        tpHistory[ch][tpPos] = x;
        float peak = std::abs (x);

        for (int p = 0; p < tpPhases; ++p)
        {
            float acc = 0.0f;

            for (int t = 0; t < tpTaps; ++t)
                acc += tpCoeffs[(size_t) p][(size_t) t] * tpHistory[ch][(tpPos - t) & 15];

            peak = juce::jmax (peak, std::abs (acc));
        }

        return peak;
    }

    float MasterChain::saturate (Character c, float x, float drive)
    {
        switch (c)
        {
            case Character::clean:
                // Barely there: a very soft knee only on the loudest peaks.
                return std::tanh (x * (0.5f + 0.5f * drive)) / (0.5f + 0.5f * drive);

            case Character::tube:
            {
                // Asymmetric: even harmonics, the "valve" thickness (the DC it makes is removed after).
                constexpr float bias = 0.25f;
                return (std::tanh (drive * (x + bias)) - std::tanh (drive * bias)) / drive;
            }

            case Character::transistor:
            {
                // A firmer knee: more odd harmonics, edge and bite.
                const float u = juce::jlimit (-1.0f, 1.0f, x * drive);
                return (u - u * u * u / 3.0f) / drive;
            }

            case Character::tape:
            default:
                return std::tanh (x * drive) / drive;
        }
    }

    void MasterChain::process (float* left, float* right, int numSamples, const Settings& s)
    {
        if (numSamples <= 0 || delay[0].empty())
            return;

        juce::ScopedNoDenormals noDenormals;
        updateFilters (s);
        const bool stereo = right != nullptr && right != left;

        auto peakOf = [&]
        {
            float p = 0.0f;
            for (int i = 0; i < numSamples; ++i)
                p = juce::jmax (p, std::abs (left[i]), stereo ? std::abs (right[i]) : 0.0f);
            return p;
        };

        inputDb = juce::Decibels::gainToDecibels (peakOf(), -100.0f);
        float minLimiterGain = 1.0f;

        const float compareLevel = juce::Decibels::decibelsToGain (s.compareGainDb);

        // Glue: per band, a stereo-linked compressor whose threshold follows
        // that band's own level (so "amount" means the same on any mix).
        float amount[3];
        bool anyGlue = false;

        for (int b = 0; b < 3; ++b)
        {
            amount[b] = juce::jlimit (0.0f, 1.0f, s.glue * s.glueBand[b]);
            anyGlue = anyGlue || amount[b] > 0.001f;
        }

        const double attackMs = 30.0 + 40.0 * s.punch, releaseMs = 180.0 - 90.0 * s.punch;
        const double attack = std::exp (-1.0 / (attackMs * 0.001 * sampleRate)), release = std::exp (-1.0 / (releaseMs * 0.001 * sampleRate));
        const double slow = std::exp (-1.0 / (2.0 * sampleRate));

        width.setTargetValue (s.widthPercent / 100.0f);
        warmth.setTargetValue (s.warmth);
        excite.setTargetValue (s.excite);
        inputGain.setTargetValue (juce::Decibels::decibelsToGain (s.loudnessDb));
        const float ceilingGain = juce::Decibels::decibelsToGain (s.ceilingDb);
        const float releaseCoef = (float) (1.0 - std::exp (-1.0 / (0.080 * sampleRate)));
        const int size = lookahead + 1;

        auto compress = [&] (int b, float& l, float& r)
        {
            auto& c = bands[b];
            const double p = 0.5 * ((double) l * l + (double) r * r);
            c.slowPower = slow * c.slowPower + (1.0 - slow) * p;

            if (amount[b] <= 0.001f)
            {
                c.envelopeDb *= release;
            }
            else
            {
                const double ratio = 1.5 + 2.5 * amount[b];
                const double thresholdDb = 10.0 * std::log10 (c.slowPower + 1.0e-12) + 9.0 - 9.0 * amount[b];
                const double levelDb = 20.0 * std::log10 (juce::jmax (std::abs (l), std::abs (r)) + 1.0e-9);
                const double target = juce::jmax (0.0, levelDb - thresholdDb) * (1.0 - 1.0 / ratio);
                c.envelopeDb = target > c.envelopeDb ? attack * c.envelopeDb + (1.0 - attack) * target
                                                     : release * c.envelopeDb + (1.0 - release) * target;
            }

            const float g = juce::Decibels::decibelsToGain ((float) -c.envelopeDb);
            l *= g;
            r *= g;
        };

        for (int i = 0; i < numSamples; ++i)
        {
            float l = left[i], r = stereo ? right[i] : left[i];
            const float widthAmount = width.getNextValue();
            const float warmthAmount = warmth.getNextValue();
            const float exciteAmount = excite.getNextValue();
            const float gain = inputGain.getNextValue();

            if (s.compare)
            {
                l *= compareLevel;
                r *= compareLevel;
            }
            else
            {
                l = hp.process (0, l);
                r = hp.process (1, r);

                for (auto& f : match)
                {
                    l = f.process (0, l);
                    r = f.process (1, r);
                }

                for (auto& f : tone)
                {
                    l = f.process (0, l);
                    r = f.process (1, r);
                }

                // Three bands that sum back flat (the low band through the
                // upper crossover's all-pass, so the phases match). Always
                // split, so turning Glue on or off never clicks.
                float lL = lowLp.process (0, l), lR = lowLp.process (1, r);
                float restL = lowHp.process (0, l), restR = lowHp.process (1, r);
                float mL = highLp.process (0, restL), mR = highLp.process (1, restR);
                float hL = highHp.process (0, restL), hR = highHp.process (1, restR);
                lL = allpassLp.process (0, lL) + allpassHp.process (0, lL);
                lR = allpassLp.process (1, lR) + allpassHp.process (1, lR);

                if (anyGlue || bands[0].envelopeDb + bands[1].envelopeDb + bands[2].envelopeDb > 0.001)
                {
                    compress (0, lL, lR);
                    compress (1, mL, mR);
                    compress (2, hL, hR);
                }

                l = lL + mL + hL;
                r = lR + mR + hR;

                if (std::abs (widthAmount - 1.0f) > 0.001f)
                {
                    const float m = 0.5f * (l + r), side = 0.5f * (l - r) * widthAmount;
                    l = m + side;
                    r = m - side;
                }

                if (warmthAmount > 0.001f)
                {
                    const float drive = 1.0f + 3.0f * warmthAmount;
                    l += warmthAmount * (saturate (s.character, l, drive) - l);
                    r += warmthAmount * (saturate (s.character, r, drive) - r);
                }

                if (s.character == Character::tube)
                {
                    l = dcBlock.process (0, l);
                    r = dcBlock.process (1, r);
                }

                if (exciteAmount > 0.001f)
                {
                    // Harmonics made from the top end only, added back in.
                    const float hiL = exciteHp[0].process (0, l), hiR = exciteHp[0].process (1, r);
                    const float harmL = exciteHp[1].process (0, std::tanh (3.0f * hiL)), harmR = exciteHp[1].process (1, std::tanh (3.0f * hiR));
                    l += exciteAmount * 0.15f * harmL;
                    r += exciteAmount * 0.15f * harmR;
                }

                l *= gain;
                r *= gain;
            }

            // True-peak look-ahead limiter (in Compare too, so the timing
            // never changes; there it only ever catches overs).
            const float peak = juce::jmax (truePeak (0, l), truePeak (1, r));
            tpPos = (tpPos + 1) & 15;

            float dl = preDelay[0][preDelayPos], dr = preDelay[1][preDelayPos];
            preDelay[0][preDelayPos] = l;
            preDelay[1][preDelayPos] = r;
            preDelayPos = (preDelayPos + 1) % tpDelay;

            needed[(size_t) writePos] = peak > ceilingGain ? ceilingGain / peak : 1.0f;
            float minimum = 1.0f;

            for (float v : needed)
                minimum = juce::jmin (minimum, v);

            released = minimum < released ? minimum : released + (minimum - released) * releaseCoef;

            boxSum += released - box[(size_t) boxPos];
            box[(size_t) boxPos] = released;
            boxPos = (boxPos + 1) % lookahead;
            const float limitGain = juce::jmin (1.0f, (float) (boxSum / lookahead));
            minLimiterGain = juce::jmin (minLimiterGain, limitGain);

            delay[0][(size_t) writePos] = dl;
            delay[1][(size_t) writePos] = dr;
            const int readPos = (writePos + 1) % size; // the oldest: lookahead samples ago
            float outL = delay[0][(size_t) readPos] * limitGain;
            float outR = delay[1][(size_t) readPos] * limitGain;
            writePos = readPos;

            // Last line of defence against the box filter's rounding.
            left[i] = juce::jlimit (-ceilingGain, ceilingGain, outL);

            if (stereo)
                right[i] = juce::jlimit (-ceilingGain, ceilingGain, outR);
        }

        outputDb = juce::Decibels::gainToDecibels (peakOf(), -100.0f);
        limiterDb = juce::Decibels::gainToDecibels (minLimiterGain, -100.0f);
    }
}
