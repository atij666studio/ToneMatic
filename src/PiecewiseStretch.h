#pragma once

#include <JuceHeader.h>
#include "../third_party/tracktion_engine/modules/tracktion_engine/3rd_party/signalsmith-stretch/signalsmith-stretch.h"

// Lays audio out on a new timeline through a piecewise-linear time map:
// map[k] = (input seconds, output seconds), increasing. Between anchors the
// audio is stretched or squeezed to fit (Signalsmith Stretch, pitch kept;
// stretches that keep their length are copied as they are); neighbours
// crossfade over 5 ms. The output is map.back().second long. Shared by the
// Pitch Editor's note timing and warp markers.
namespace PiecewiseStretch
{
    inline void apply (const juce::AudioBuffer<float>& pitched, double rate, const std::vector<std::pair<double, double>>& map,
                       juce::AudioBuffer<float>& out)
    {
        const int channels = pitched.getNumChannels(), inLength = pitched.getNumSamples();
        const int outLength = juce::roundToInt (map.back().second * rate);
        out.setSize (channels, outLength);
        out.clear();
        const int fade = (int) (0.005 * rate), pad = (int) (0.05 * rate);

        for (size_t k = 1; k < map.size(); ++k)
        {
            const int inA = juce::roundToInt (map[k - 1].first * rate), inB = juce::roundToInt (map[k].first * rate);
            const int outA = juce::roundToInt (map[k - 1].second * rate), outB = juce::roundToInt (map[k].second * rate);

            if (inB <= inA || outB <= outA)
                continue;

            const double ratio = (double) (outB - outA) / (double) (inB - inA);

            // This stretch on the played timeline, `fade` beyond each end: a
            // buffer `seg` whose sample 0 lands at out position segStart.
            const int segStart = juce::jmax (0, outA - fade), segEnd = juce::jmin (outLength, outB + fade);
            juce::AudioBuffer<float> seg (channels, segEnd - segStart);
            seg.clear();

            if (std::abs (ratio - 1.0) < 1.0e-4)
            {
                for (int i = 0; i < seg.getNumSamples(); ++i)
                {
                    const int src = inA + (segStart + i - outA);
                    if (src >= 0 && src < inLength)
                        for (int ch = 0; ch < channels; ++ch)
                            seg.setSample (ch, i, pitched.getSample (ch, src));
                }
            }
            else
            {
                const int srcA = juce::jmax (0, inA - pad), srcB = juce::jmin (inLength, inB + pad);
                const int stretchedLength = juce::roundToInt ((srcB - srcA) * ratio);
                juce::AudioBuffer<float> stretched (channels, stretchedLength);
                stretched.clear();

                std::vector<const float*> inPtrs;

                for (int ch = 0; ch < channels; ++ch)
                    inPtrs.push_back (pitched.getReadPointer (ch, srcA));

                signalsmith::stretch::SignalsmithStretch<float> stretch;
                stretch.presetDefault (channels, (float) rate);
                stretch.exact (inPtrs.data(), srcB - srcA, stretched.getArrayOfWritePointers(), stretchedLength);

                // stretched[j] is sung position srcA + j / ratio.
                for (int i = 0; i < seg.getNumSamples(); ++i)
                {
                    const int j = juce::roundToInt ((inA - srcA) * ratio) + (segStart + i - outA);
                    if (j >= 0 && j < stretchedLength)
                        for (int ch = 0; ch < channels; ++ch)
                            seg.setSample (ch, i, stretched.getSample (ch, j));
                }
            }

            // Fade in over [outA - fade, outA + fade] and out over [outB - fade, outB + fade]
            // (none at the very start or end), so neighbours sum to one.
            for (int i = 0; i < seg.getNumSamples(); ++i)
            {
                const int at = segStart + i;
                float w = 1.0f;

                if (k > 1 && at < outA + fade)                   w = juce::jlimit (0.0f, 1.0f, (float) (at - (outA - fade)) / (2.0f * fade));
                if (k + 1 < map.size() && at > outB - fade)     w *= juce::jlimit (0.0f, 1.0f, (float) ((outB + fade) - at) / (2.0f * fade));

                for (int ch = 0; ch < channels; ++ch)
                    out.addSample (ch, at, seg.getSample (ch, i) * w);
            }
        }
    }
}
