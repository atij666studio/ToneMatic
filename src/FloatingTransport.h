#pragma once

#include <JuceHeader.h>
#include "TransportBar.h"
#include "pt/PTColours.h"

// PT's Transport window (Ctrl+1), Reaper's undocked transport, Logic's
// floating control bar: the same transport in its own small window that
// stays on top, so it can sit on a second screen or over the mixer.
// Closing it just hides it; MainComponent remembers where it was and
// whether it was open.
class FloatingTransport : public juce::DocumentWindow
{
public:
    FloatingTransport (te::Edit& edit, AtijEdit::State& state, std::function<void()> onClosed)
        : juce::DocumentWindow ("Transport", PT::headerBg, juce::DocumentWindow::closeButton),
          closed (std::move (onClosed))
    {
        setUsingNativeTitleBar (true);
        setAlwaysOnTop (true);
        setContentOwned (new TransportBar (edit, state), false);
        setResizable (true, false);
        setResizeLimits (420, 52, 2000, 140);
        centreWithSize (900, 52);
    }

    // Keys pressed while this window has focus go to the main window's
    // shortcuts (Space to play, Ctrl+1 to close it...).
    std::function<bool (const juce::KeyPress&)> onKey;
    bool keyPressed (const juce::KeyPress& k) override   { return onKey != nullptr && onKey (k); }

    void closeButtonPressed() override
    {
        setVisible (false);
        if (closed) closed();
    }

private:
    std::function<void()> closed;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FloatingTransport)
};
