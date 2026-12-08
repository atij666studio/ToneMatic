#pragma once

#include <JuceHeader.h>
#include "TimelineMetrics.h"
#include "Arranger.h"

namespace te = tracktion;

// PT's rulers above the track list, aligned to the same
// TimelineMetrics::TimelineView (scroll + zoom) as each track's clip lane
// so a bar line here lines up with the clips below it:
//  - Bars|Beats: bar numbers, markers, the loop range and the playhead
//    (a small marker here; TrackListPanel draws the full vertical line
//    through the tracks themselves). Click to seek.
//  - Arranger (Arranger.h): song sections -- drag one to move the music,
//    right-click to duplicate or delete it, double-click to add or rename.
//  - Chords (Logic's Chord Track, see ChordTrack.h): chord symbols. Click
//    "+" (or double-click the lane) to type one at the playhead / that
//    beat; click one to locate there, drag it to move it (by beats),
//    double-click to change it, right-click to change or delete it.
//  - Meter and Tempo: the song's time-signature and tempo changes. Click
//    "+" in a ruler's name (or double-click the ruler) to add one;
//    double-click a change to edit it, right-click it to edit or delete,
//    drag a tempo change to move it. Clips stay on their bars throughout
//    (see TempoMap.h).
// Mouse-wheel scrolls horizontally and Ctrl/Cmd+wheel zooms (shared with
// TrackListPanel via the TimelineView reference both are given).
//
// Markers (PT's Memory Locations) show as numbered flags: click one to
// jump the playhead to it, right-click it to rename or delete it.
class RulerBar : public juce::Component,
                  public juce::TooltipClient,
                  private juce::ChangeListener,
                  private juce::Timer
{
public:
    RulerBar (te::Edit& editToShow, TimelineMetrics::TimelineView& viewToShare);
    ~RulerBar() override;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    // The "Inserts" switch in the ruler's corner: shows/hides the Edit
    // window's Inserts column.
    std::function<void()> onToggleInserts;
    std::function<void (bool quick)> onAddTracks;   // the "+" by Inserts: New Tracks (Ctrl+click: one audio track now)
    juce::String getTooltip() override;
    std::function<void()> onRulersMenu;   // right-click a ruler's name: show/hide rows

    // PT's "add tempo/meter change" at the playhead -- the same dialogs
    // as the rulers' "+" buttons.
    void addTempoChangeAtPlayhead();
    void addMeterChangeAtPlayhead();
    void addChordAtPlayhead();

    Arranger::Lane& getArrangerLane()   { return arrangerLane; }

private:
    te::Edit& edit;
    TimelineMetrics::TimelineView& view;

    TimelineMetrics::ChangeDetector changeDetector;

    enum class Lane { bars, arranger, meter, tempo, chords };
    static constexpr int barsLaneHeight = 22, arrangerLaneHeight = 20, meterLaneHeight = 16, tempoLaneHeight = 16, chordsLaneHeight = 16;
    static int arrangerHeight()   { return TimelineMetrics::showArrangerRuler ? arrangerLaneHeight : 0; }
    static int meterHeight()   { return TimelineMetrics::showMeterRuler ? meterLaneHeight : 0; }
    static int tempoHeight()   { return TimelineMetrics::showTempoRuler ? tempoLaneHeight : 0; }
    juce::Rectangle<int> getLaneBounds (Lane) const;
    Lane laneAt (int y) const;
    juce::Rectangle<int> getInsertsToggleBounds() const;
    juce::Rectangle<int> getAddButtonBounds (Lane) const; // the "+" in the lane's name

    int draggedTempoIndex = -1;
    Arranger::Lane arrangerLane { edit, view };
    bool arrangerMouse = false;   // a press in the arranger lane: its drag and release go there too

    // Logic's cycle: drag across the bar ruler to set the loop (or drag one
    // of its ends); a click without a drag moves the playhead.
    enum class CycleDrag { none, pending, range, start, end, move, pendingMove };
    CycleDrag cycleDrag = CycleDrag::none;
    double cycleAnchorSeconds = 0.0, pendingClickSeconds = 0.0, moveGrabSeconds = 0.0;
    te::TimeRange moveStartRange;
    double cycleTimeAt (int x, bool snap) const;
    double draggedChordBeat = -1.0;

    te::MarkerClip* findMarkerAt (int x) const;
    int findTempoAt (int x) const;   // index into the tempo sequence, or -1
    int findMeterAt (int x) const;
    double findChordAt (int x) const; // its beat, or -1
    void showChordMenu (double beat);
    void askForChord (double beat, const juce::String& initial, bool existing);
    void showMarkerMenu (te::MarkerClip&);
    void showTempoMenu (int index);
    void showMeterMenu (int index);

    void askForTempo (te::BeatPosition, double initialBpm, int existingIndex);
    void askForMeter (int barIndex, const juce::String& initial, int existingIndex);
    int nearestBarAt (double seconds) const;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); } // markers changed

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RulerBar)
};
