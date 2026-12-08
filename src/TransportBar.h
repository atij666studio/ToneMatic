#pragma once

#include <JuceHeader.h>
#include "ui/HardwareStyle.h"
#include "LoudnessReadout.h"
#include "CpuReadout.h"
#include "EditState.h"

namespace te = tracktion;

// Pro Tools' transport: tape-style buttons (return-to-start, rewind,
// play/stop, forward, record) on the left, a big black Bars|Beats|Ticks
// counter, then the session's tempo and meter (double-click to type a new
// value), and Loop / Click toggles.
//
// Rewind/Forward do a fixed 2-second jump per click rather than PT's
// continuous press-and-hold scrub -- an honest approximation, not the
// real behaviour, until there's a reason to build true scrubbing.
//
// Loop plays the Select tool's time selection round and round (PT's Loop
// Playback); with no selection there's nothing to loop, so it stays off.
// Tempo and meter edit the first (and so far only) tempo/time-signature
// point -- there's no tempo map editing yet.
//
// Count (PT's Count Off) plays a click count-in before recording starts;
// Punch (PT's punch recording) records only inside the time selection --
// playback still starts wherever the playhead is, so you get a run-up.
class TransportBar : public juce::Component,
                      private juce::ChangeListener,
                      private juce::Timer
{
public:
    TransportBar (te::Edit& editToControl, AtijEdit::State& editStateToShare);
    ~TransportBar() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // The width its shown controls need (ToolbarLayout.h), the counter still readable.
    int getMinimumWidth() const;

    // Also bound to Ctrl/Cmd+Shift+L (PT's Loop Playback shortcut).
    void toggleLoop();

    // What the counter shows (PT's main counter): click it to cycle, or
    // right-click to pick. Shared by every transport (the docked one and
    // the floating window); onCounterFormatChanged lets the app save it.
    enum CounterFormat { barsBeats = 0, minSecs, samples, timecode, numCounterFormats };
    static inline int counterFormat = barsBeats;
    static inline std::function<void()> onCounterFormatChanged;
    void mouseDown (const juce::MouseEvent&) override;
    void toggleClick();

    // Also in the Transport menu.
    void togglePunch();
    void togglePrePostRoll();
    void updateButtonStates();

private:
    te::Edit& edit;
    AtijEdit::State& state;

    // ASCII for return/rewind/forward -- the fancier single-codepoint tape
    // icons (e.g. U+23EE) silently fell back to "..." on this machine's
    // default font. Play/record's simple triangle/circle glyphs did
    // render correctly, so those stay as Unicode.
    HardwareStyle::KeysLookAndFeel keysLook;   // (declared before the buttons that use it)
    LoudnessReadout loudness;
    CpuReadout cpu { edit.engine };
    juce::TextButton returnButton  { "|<<" };
    juce::TextButton rewindButton  { "<<" };
    juce::TextButton stopButton    { "Stop" };   // (drawn as a square)
    juce::TextButton playButton    { juce::CharPointer_UTF8 ("\xe2\x96\xb6") };  // solid right triangle
    juce::TextButton forwardButton { ">>" };
    juce::TextButton recordButton  { juce::CharPointer_UTF8 ("\xe2\x97\x8f") };  // solid circle

    juce::Label tempoCaption { {}, "Tempo" };
    juce::Label tempoValue;
    juce::Label meterCaption { {}, "Meter" };
    juce::Label meterValue;
    juce::TextButton keyButton;   // the song key (SongKey.h)

    juce::TextButton loopButton  { "Loop" };
    juce::TextButton clickButton { "Click" };
    juce::TextButton countButton { "Count" };
    juce::TextButton punchButton { "Punch" };
    juce::TextButton prePostButton { "Pre/Post" }; // pre/post-roll (PrePostRoll.h); right-click for amounts
    void showPrePostMenu();
    juce::TextButton speedButton { "100%" };   // Varispeed (Varispeed.h)
    void showSpeedMenu();
    int speedTicks = 0;
    void showClickMenu();   // metronome level, accent, recording-only (right-click Click)

    void showCountMenu();

    juce::Rectangle<int> counterArea;
    double lastCounterPosition = -1.0;
    int lastButtonState = -1;
    int lastCounterFormat = -1;
    juce::String formatCounter (te::TimePosition) const;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void refreshTempoAndMeter();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransportBar)
};
