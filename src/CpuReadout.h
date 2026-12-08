#pragma once

#include <JuceHeader.h>
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

namespace te = tracktion;

// The transport's CPU readout (PT's System Usage, Reaper's performance
// meter): how much of each audio buffer's time the engine takes -- green,
// amber from 60 %, red from 85 % -- with a short peak hold, and the
// driver's dropout (xrun) count when it reports any. Click to reset the
// dropouts; when the load climbs, raise the buffer size or freeze tracks.
class CpuReadout : public juce::Component,
                   public juce::SettableTooltipClient,
                   private juce::Timer
{
public:
    explicit CpuReadout (te::Engine& e) : engine (e)
    {
        setTooltip ("Audio CPU: the share of each buffer's time the engine takes (peak held). "
                    "Dropouts: glitches the driver reported -- click to reset. Near the top: raise the buffer size "
                    "(Audio Settings) or freeze heavy tracks.");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        startTimerHz (8);
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        dropoutBase = currentXruns();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f, 4.0f);
        HardwareStyle::drawDisplayWindow (g, r, PT::counterBg);
        auto text = r.reduced (6.0f, 1.0f);
        auto top = text.removeFromTop (text.getHeight() * 0.62f);

        g.setColour (PT::counterText.withAlpha (0.45f));
        g.setFont (juce::Font (juce::FontOptions (8.5f)));
        g.drawText ("CPU", top, juce::Justification::topLeft, false);

        g.setColour (colourFor (shown));
        g.setFont (juce::Font (juce::FontOptions (juce::jmin (17.0f, top.getHeight() * 0.95f), juce::Font::bold)));
        g.drawText (juce::String (juce::roundToInt (shown * 100.0f)) + "%", top, juce::Justification::bottomRight, false);

        // A bar of the load, the peak a tick on it.
        auto bar = text.removeFromTop (4.0f).withTrimmedTop (1.0f);
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.fillRect (bar);
        g.setColour (colourFor (shown));
        g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, shown)));
        g.setColour (colourFor (peak));
        g.fillRect (juce::Rectangle<float> (bar.getX() + bar.getWidth() * juce::jlimit (0.0f, 1.0f, peak) - 1.0f, bar.getY() - 1.0f, 2.0f, bar.getHeight() + 2.0f));

        const int drops = currentXruns() - dropoutBase;

        if (drops > 0)
        {
            g.setColour (juce::Colour (0xffff4436));
            g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
            g.drawText (juce::String (drops) + " DROP" + (drops == 1 ? "" : "S"), text, juce::Justification::centredRight, false);
        }
    }

private:
    te::Engine& engine;
    float shown = 0.0f, peak = 0.0f;
    int peakAge = 0, dropoutBase = 0;

    static juce::Colour colourFor (float load)
    {
        return load >= 0.85f ? juce::Colour (0xffff4436) : load >= 0.6f ? juce::Colour (0xffffb02e) : juce::Colour (0xff4bea6a);
    }

    int currentXruns() const
    {
        auto* device = engine.getDeviceManager().deviceManager.getCurrentAudioDevice();
        const int n = device != nullptr ? device->getXRunCount() : 0;
        return juce::jmax (0, n);
    }

    void timerCallback() override
    {
        const float load = juce::jlimit (0.0f, 1.5f, engine.getDeviceManager().getCpuUsage());
        shown = shown * 0.6f + load * 0.4f;   // (steady enough to read)

        if (load >= peak || ++peakAge > 16)   // a peak holds 2 s
        {
            peak = load;
            peakAge = 0;
        }

        if (currentXruns() < dropoutBase)   // (a new device counts from 0)
            dropoutBase = 0;

        repaint();
    }
};
