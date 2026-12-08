#pragma once

#include <JuceHeader.h>
#include "EditState.h"
#include "InterfaceEditor.h"
#include "ui/HardwareStyle.h"

// The row of controls a Pro Tools user expects directly above the track
// list: an edit-mode selector (Shuffle/Spot/Slip/Grid, as a 2x2 button
// grid) and an edit-tool selector (Zoom/Trim/Select/Grab/Scrub) on the
// left, Grid/Nudge values on the right.
//
// These drive the shared AtijEdit::State the track rows act on: Slip vs.
// Grid decides whether clip moves/trims snap, the tool decides what a
// click in a clip lane does, and Grid/Nudge are clickable menus setting
// the snap size and the +/- nudge amount. Which of these groups show is
// up to the user (ToolbarLayout.h).
class EditToolbar : public juce::Component
{
public:
    explicit EditToolbar (AtijEdit::State&);
    ~EditToolbar() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override; // right-click: customize (ToolbarLayout.h)

    // The width the shown controls need (for sharing a row with the transport).
    int getPreferredWidth() const;

    // Re-reads the shared state (e.g. after a keyboard shortcut changed it).
    void updateButtonStates();

    // The audio interface's own software (left of the edit modes, as Pro
    // Tools 10's Eleven Rack button); MainComponent says which device is in use.
    InterfaceEditor::Button interfaceButton;

private:
    AtijEdit::State& state;
    HardwareStyle::KeysLookAndFeel keysLook;   // (before the buttons that use it)

    juce::OwnedArray<juce::TextButton> editModeButtons;
    juce::OwnedArray<juce::TextButton> editToolButtons;
    juce::TextButton smartButton { "Smart" };

    juce::Label gridLabel  { {}, "Grid" };
    juce::TextButton gridValue;
    juce::Label nudgeLabel { {}, "Nudge" };
    juce::TextButton nudgeValue;

    void selectEditMode (AtijEdit::Mode);
    void selectEditTool (AtijEdit::Tool);
    void showGridMenu (bool forNudge);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditToolbar)
};
