#pragma once

#include <JuceHeader.h>
#include "EditState.h"

namespace te = tracktion;

// Pro Tools' (and SoundCraft's) side lists beside the Edit window:
//
// TracksSidebar -- TRACKS: every track with its colour; click to select it,
// click its dot to show or hide it (hidden tracks leave the Edit window and
// the mixer). GROUPS: <ALL> and the session's groups; double-click one to
// edit it.
//
// ClipsSidebar -- CLIPS: the session's audio files ("Kick (1ch)") and then
// every clip in track order, in its track's colour; click a clip to select it.
class TracksSidebar : public juce::Component,
                      private juce::Timer
{
public:
    TracksSidebar (te::Edit&, AtijEdit::State&);

    std::function<void()> onSelectionChanged;
    std::function<void()> onClose;   // the header's x
    std::function<void (te::Track&)> onTrackPicked;   // clicked in the list: bring it into view

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    // The search box's text, as typed (for tests).
    void setSearchText (const juce::String&);
    juce::StringArray getListedNames() const;

private:
    te::Edit& edit;
    AtijEdit::State& state;
    juce::String signature;
    static constexpr int rowHeight = 22, headerHeight = 24, searchHeight = 26;

    // Find a track: the list shows only the tracks whose names have this in them
    // (Enter picks the first; Esc clears it).
    juce::TextEditor search;
    int listTop() const   { return headerHeight + searchHeight; }

    juce::Array<te::Track*> tracks() const;
    int groupsTop() const;
    juce::String makeSignature() const;
    void timerCallback() override;
};

class ClipsSidebar : public juce::Component,
                     private juce::Timer
{
public:
    ClipsSidebar (te::Edit&, AtijEdit::State&);

    std::function<void()> onSelectionChanged;
    std::function<void()> onClose;   // the header's x

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    te::Edit& edit;
    AtijEdit::State& state;
    juce::String signature;
    int scroll = 0;
    static constexpr int rowHeight = 22, headerHeight = 24;

    struct Row { juce::String text; juce::Colour colour; te::EditItemID clipID, trackID; bool isFile; };
    std::vector<Row> rows() const;
    juce::String makeSignature() const;
    void timerCallback() override;
};
