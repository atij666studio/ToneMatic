#pragma once

#include <JuceHeader.h>
#include "Loudness.h"
#include "MasterTap.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

// The transport's loudness readout, always in view while you mix: the
// master's short-term loudness (3 s) large, the integrated loudness since
// the last reset small, in LUFS, measured as streaming services do
// (Loudness.h, BS.1770 / EBU R128). The integrated value turns green within
// 1 LU of the target, amber above it (it'll be turned down), and resets
// with a click; the Master tab has the full meter. Reads MasterTap's own
// glance feed, so it never takes audio from the Master tab's meters.
class LoudnessReadout : public juce::Component,
                        public juce::SettableTooltipClient,
                        private juce::Timer
{
public:
    float targetLufs = -14.0f;   // Spotify / YouTube

    LoudnessReadout()
    {
        setTooltip ("Master loudness: short-term (3 s) and integrated since the last reset, in LUFS -- click to reset. "
                    "Green: within 1 LU of " + juce::String (targetLufs, 0) + " LUFS (streaming). Full meter: the Master tab.");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    ~LoudnessReadout() override   { MasterTap::setGlancing (false); }

    void visibilityChanged() override
    {
        const bool on = isShowing();
        MasterTap::setGlancing (on);

        if (on) startTimerHz (10);
        else    stopTimer();
    }

    void parentHierarchyChanged() override   { visibilityChanged(); }

    void mouseDown (const juce::MouseEvent&) override
    {
        meter.reset();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f, 4.0f);
        HardwareStyle::drawDisplayWindow (g, r, PT::counterBg);

        const auto st = meter.getShortTerm(), integrated = meter.getIntegrated();
        auto text = r.reduced (6.0f, 1.0f);
        auto top = text.removeFromTop (text.getHeight() * 0.62f);

        // Nothing measured yet (stopped, silence): the whole readout dimmed.
        const bool hearing = st > LoudnessMeter::silence + 1.0f;

        g.setColour (PT::counterText.withAlpha (0.6f));
        g.setFont (juce::Font (juce::FontOptions (8.5f)));
        g.drawText ("LUFS", top, juce::Justification::topLeft, false);

        g.setColour (PT::counterText.withAlpha (hearing ? 1.0f : 0.3f));
        g.setFont (juce::Font (juce::FontOptions (juce::jmin (17.0f, top.getHeight() * 0.95f), juce::Font::bold)));
        g.drawText (format (st), top, juce::Justification::bottomRight, false);

        const bool measured = integrated > LoudnessMeter::silence + 1.0f;
        const auto colour = ! measured ? PT::counterText.withAlpha (0.3f)
                          : std::abs (integrated - targetLufs) <= 1.0f ? juce::Colour (0xff4bea6a)
                          : integrated > targetLufs ? juce::Colour (0xffffb02e) : PT::counterText.withAlpha (0.8f);
        g.setColour (colour);
        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        g.drawText ("INT " + format (integrated), text, juce::Justification::centredRight, false);
    }

private:
    LoudnessMeter meter;
    double preparedRate = 0.0;
    std::vector<float> frames = std::vector<float> (8192 * 2);
    std::vector<float> left = std::vector<float> (8192), right = std::vector<float> (8192);

    static juce::String format (float lufs)
    {
        return lufs <= LoudnessMeter::silence + 1.0f ? juce::String ("--.-") : juce::String (lufs, 1);
    }

    void timerCallback() override
    {
        const auto rate = MasterTap::getSampleRate();

        if (rate != preparedRate)
        {
            meter.prepare (rate);
            preparedRate = rate;
        }

        for (int n; (n = MasterTap::readGlanceFrames (frames.data(), 8192)) > 0;)
        {
            for (int i = 0; i < n; ++i)
            {
                left[(size_t) i] = frames[(size_t) i * 2];
                right[(size_t) i] = frames[(size_t) i * 2 + 1];
            }

            meter.process (left.data(), right.data(), n);
        }

        repaint();
    }
};
