#pragma once

#include <JuceHeader.h>
#include <array>

// The latest audio, summed to mono, for a plugin window that looks at it (the
// Analyzer's FFT, the Tuner's pitch detector). The audio thread writes; the
// window copies the newest stretch out, oldest first.
class MonoTap
{
public:
    static constexpr int size = 8192;

    void capture (const juce::AudioBuffer<float>& buffer, int start, int numSamples)
    {
        const int channels = buffer.getNumChannels();
        int pos = writePos.load();

        for (int i = 0; i < numSamples; ++i)
        {
            float sum = 0.0f;

            for (int ch = 0; ch < channels; ++ch)
                sum += buffer.getSample (ch, start + i);

            ring[(size_t) pos] = channels > 0 ? sum / (float) channels : 0.0f;
            pos = (pos + 1) % size;
        }

        writePos = pos;
    }

    void push (const float* mono, int numSamples)
    {
        int pos = writePos.load();

        for (int i = 0; i < numSamples; ++i)
        {
            ring[(size_t) pos] = mono[i];
            pos = (pos + 1) % size;
        }

        writePos = pos;
    }

    void copyLatest (float* dest, int numSamples) const
    {
        numSamples = juce::jmin (numSamples, size);
        const int end = writePos.load();

        for (int i = 0; i < numSamples; ++i)
            dest[i] = ring[(size_t) ((end - numSamples + i + size) % size)];
    }

private:
    std::array<float, size> ring {};
    std::atomic<int> writePos { 0 };
};
