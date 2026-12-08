#pragma once

#include <JuceHeader.h>

// The mastering chain behind "ToneMatic Mastering" -- plain DSP with no
// Tracktion Engine in it, so the same class can be wrapped as a VST3 later.
// In order:
//   low cut -> match EQ (ten octave bands, from the Mastering Assistant's
//   analysis) -> tone EQ (low shelf 100 Hz, low-mid 300 Hz, presence 3 kHz,
//   air shelf 12 kHz) -> 3-band glue compressor (crossovers 200 Hz, 3 kHz;
//   punch = slower attack, faster release) -> stereo width -> character
//   (clean, tape, tube or transistor saturation) -> exciter (harmonics
//   above 4 kHz) -> loudness drive into a true-peak look-ahead limiter.
// "Compare" plays the input instead, at the given level, through the same
// limiter, so the master can be judged on its sound, not its level.
namespace tonematic::dsp
{
    class MasterChain
    {
    public:
        static constexpr int matchBands = 10;               // 31.5 Hz .. 16 kHz, an octave apart
        static constexpr float matchFrequencies[matchBands] = { 31.5f, 63.0f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f };

        enum class Character { clean, tape, tube, transistor };
        static constexpr const char* characterNames[] = { "Clean", "Tape", "Tube", "Transistor" };

        struct Settings
        {
            float lowCutHz = 20.0f;
            float tone[4] {};                                // dB: low, low-mid, presence, air
            float match[matchBands] {};                      // dB per octave band
            float matchAmount = 1.0f;                        // 0..1
            float glue = 0.0f;                               // 0..1
            float glueBand[3] { 1.0f, 1.0f, 1.0f };          // per-band multipliers, 0..2
            float punch = 0.0f;                              // 0..1
            float widthPercent = 100.0f;
            Character character = Character::tape;
            float warmth = 0.0f, excite = 0.0f;              // 0..1
            float loudnessDb = 0.0f, ceilingDb = -1.0f;
            bool compare = false;
            float compareGainDb = 0.0f;
        };

        void prepare (double sampleRate);
        void reset();
        int getLatencySamples() const   { return lookahead + tpDelay; }

        // Settings are read once per block; gains glide, filters are recalculated when they change.
        void process (float* left, float* right, int numSamples, const Settings&);

        // The last block's peaks in and out and the limiter's deepest gain reduction (dB).
        float inputDb = -100.0f, outputDb = -100.0f, limiterDb = 0.0f;

    private:
        struct Biquad
        {
            float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
            float z1[2] {}, z2[2] {};

            void set (const std::array<float, 6>& k)
            {
                const float a0 = k[3] != 0.0f ? 1.0f / k[3] : 0.0f;
                b0 = k[0] * a0; b1 = k[1] * a0; b2 = k[2] * a0; a1 = k[4] * a0; a2 = k[5] * a0;
            }

            float process (int ch, float x)
            {
                auto y = b0 * x + z1[ch];
                z1[ch] = b1 * x - a1 * y + z2[ch];
                z2[ch] = b2 * x - a2 * y;
                return y;
            }

            void clear()   { z1[0] = z1[1] = z2[0] = z2[1] = 0.0f; }
        };

        // Linkwitz-Riley 4th order: two Butterworth stages.
        struct LR4
        {
            Biquad a, b;
            float process (int ch, float x)   { return b.process (ch, a.process (ch, x)); }
            void clear()                      { a.clear(); b.clear(); }
        };

        struct BandCompressor
        {
            double slowPower = 1.0e-4, envelopeDb = 0.0;
            void clear()   { slowPower = 1.0e-4; envelopeDb = 0.0; }
        };

        double sampleRate = 48000.0;
        Biquad hp, tone[4], match[matchBands], exciteHp[2], dcBlock;
        LR4 lowLp, lowHp, highLp, highHp, allpassLp, allpassHp;
        BandCompressor bands[3];
        float lastFilters[5 + matchBands + 1] {};
        bool filtersValid = false;

        // True-peak detection: 4x windowed-sinc interpolation (12 taps a phase),
        // with the audio held back by its group delay so the two line up.
        static constexpr int tpPhases = 4, tpTaps = 12, tpDelay = 6;
        std::array<std::array<float, tpTaps>, tpPhases> tpCoeffs {};
        float tpHistory[2][16] {};
        int tpPos = 0;
        float preDelay[2][tpDelay] {};
        int preDelayPos = 0;

        // Limiter: look-ahead delay, a sliding minimum of the gain each sample
        // needs, a release, then a box filter as long as the look-ahead.
        int lookahead = 64;
        std::vector<float> delay[2];
        std::vector<float> needed, box;
        int writePos = 0, boxPos = 0;
        float released = 1.0f;
        double boxSum = 0.0;

        juce::LinearSmoothedValue<float> inputGain { 1.0f }, width { 1.0f }, warmth { 0.0f }, excite { 0.0f };

        void updateFilters (const Settings&);
        float truePeak (int ch, float x);
        static float saturate (Character, float x, float drive);
    };
}
