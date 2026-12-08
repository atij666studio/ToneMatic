#pragma once

#include <JuceHeader.h>
#include <atomic>

namespace tonematic::dsp
{
// De-click and de-clip (RX's De-click and De-clip, Audition's Click/Pop
// Eliminator), for the "ToneMatic Repair" plugin and Clip > Repair Clicks
// and Clipping. Knows nothing of the engine.
//
// The audio is modelled as it goes (a 24-pole linear predictor, fitted to
// every 43 ms or so): a click is a short burst that neither the samples
// before it nor the ones after it can predict. Clipping is a run of
// identical samples at the top of the wave (or, with a set clip level,
// everything at or above it). Either way the damaged samples are thrown
// away and rebuilt from the predictor and the good samples on both sides
// (least-squares AR interpolation) -- a clipped peak is rebuilt above where
// it was cut off, so Output may need turning down. Anything longer than a
// couple of milliseconds (a drum hit, a consonant) isn't a click and is
// left alone.
//
// Streaming, with a fixed latency (getLatencySamples) the host compensates.
class AudioRepair
{
public:
    struct Settings
    {
        float clickSensitivity = 50.0f;   // 0 (off) .. 100: how small a click is still found
        bool declip = false;
        float clipLevelDb = 0.0f;         // 0: find the flat tops by themselves; below 0: all at or over it is clipped
        float outputDb = 0.0f;
        bool listenToRemoved = false;     // hear only what's taken out (to check nothing musical goes)
    };

    static constexpr int hop = 1024, context = 512, window = hop + 2 * context, order = 24, maxRegion = 256;

    void prepare (double sampleRate, int numChannels);
    void reset();
    int getLatencySamples() const noexcept   { return hop + context; }

    void process (float* const* channels, int numChannels, int numSamples, const Settings&);

    // A whole buffer at once (Clip > Repair...): the latency taken back out. Repairs counted.
    static void processBuffer (juce::AudioBuffer<float>&, double sampleRate, const Settings&, int* clicks = nullptr, int* clips = nullptr);

    // Repairs since reset (for the panel).
    std::atomic<int> clicksRepaired { 0 }, clipsRepaired { 0 };

private:
    static constexpr int ringSize = 4096, ringMask = ringSize - 1;
    static_assert (ringSize > window + hop);

    struct Channel
    {
        std::vector<float> input, repaired;   // rings: as it came in, and as it's being repaired
    };

    std::vector<Channel> channels;
    juce::int64 written = 0;
    int sinceProcess = 0, maxClickLength = 96;
    double rate = 48000.0;
    juce::LinearSmoothedValue<float> gain;

    // Working space for one window of one channel (sized once, in prepare).
    std::vector<double> x, taper, ar, arAuto, forward, backward, detect, matrix, rhs;
    std::vector<double> magnitudes;

    void processWindow (Channel&, const Settings&);
    bool fitPredictor();                  // `ar` from `x`; false if it's silence
    void computeResiduals();
    bool rebuild (int start, int length); // least-squares AR interpolation of x[start, start + length)
    void declip (const Settings&);
    void declick (const Settings&);
};
}
