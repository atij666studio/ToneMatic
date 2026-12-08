#pragma once

#include <JuceHeader.h>
#include "InsertChainStrip.h"
#include <unordered_map>
#include <optional>
#include "TimelineMetrics.h"
#include "EditState.h"
#include "TrackComments.h"

namespace te = tracktion;

// A vertical list of tracks styled after Pro Tools' Edit-window track
// headers: a per-track colour strip, name, volume, record/solo/mute/
// input-monitor buttons, plus buttons to add a track or auto-route every
// input device to a fresh one. Clips render with a real waveform (via
// Tracktion Engine's own SmartThumbnail), showing the correct trimmed
// region once trimmed rather than always the whole source file. What a
// click/drag in a clip lane does follows the edit tool and mode in the
// shared AtijEdit::State (see EditToolbar): Grab moves/trims clips, Trim
// trims, Select makes a time selection, Zoom zooms; Grid mode snaps.
// Mouse-wheel
// scrolls the timeline horizontally, Ctrl/Cmd+wheel zooms (both shared
// with RulerBar via the TimelineView reference).
class TrackListPanel : public juce::Component,
                        public juce::FileDragAndDropTarget,
                        public juce::DragAndDropTarget, // files dragged from the Workspace browser
                        private juce::ScrollBar::Listener,
                        private juce::ValueTree::Listener,
                        private juce::Timer
{
public:
    TrackListPanel (te::Edit& editToShow, TimelineMetrics::TimelineView& viewToShare, AtijEdit::State& editStateToShare);
    ~TrackListPanel() override;

    void paint (juce::Graphics&) override;
    void visibilityChanged() override;
    void resized() override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;   // below the last track: New Tracks (Reaper)

    // Drop audio files from Explorer/Finder: onto a track's lane to place
    // them there at the drop point (snapped in Grid mode), or below the
    // last track to put each on a new track. Multiple files stack onto
    // consecutive tracks. Files are copied into the session, like Import.
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

    // The same drop, from the Workspace browser (MediaBrowser).
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    // For callers (e.g. the menu bar) that change the track list from
    // outside this component's own Add Track / Auto-Route buttons.
    void tracksChangedExternally() { rebuildRows(); }

    // Deletes whichever track was last clicked (AtijEdit::State's
    // selectedTrackID); does nothing if no track is selected.
    void deleteSelectedTrack();

private:
    class TrackRow : public juce::Component
    {
    public:
        TrackRow (te::Edit& e, te::AudioTrack& t, TimelineMetrics::TimelineView& viewToShare,
                   AtijEdit::State& editStateToShare, std::function<void()> onDeleteRequested);

        ~TrackRow() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void refresh();
        te::EditItemID getTrackID() const noexcept  { return track.itemID; }

        // The header's level meter (PT shows one per track in the Edit
        // window): called at the panel's timer rate.
        void updateMeter();
        juce::ValueTree getTrackState() const       { return track.state; }
        te::AudioTrack& getTrack() const noexcept   { return track; }

        // Tool-dependent clicks/drags in the clip lane -- see the class
        // comment above.
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        te::EditItemID hoveredClip;   // the clip under the mouse (its gain badge shows)
        void setHoveredClip (te::EditItemID);
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;

        // Dragging a track's header moves it (with the other picked tracks):
        // the panel shows where and how it would land as it moves, and does
        // it on release (see TrackListPanel::DropTarget).
        std::function<void (te::AudioTrack&, std::optional<juce::Point<int>> screenPos)> onTrackDragOver;   // (no position: the drag ended)
        std::function<void (te::AudioTrack&, juce::Point<int> screenPos)> onTrackDrop;
        int rowIndex = 0;

    private:
        te::Edit& edit;
        te::AudioTrack& track;
        TrackComments::Box commentsBox { track };   // on tall rows, under the controls (once there's a comment)
        juce::Rectangle<int> commentsArea;
        void updateCommentsVisibility();
        TimelineMetrics::TimelineView& view;
        AtijEdit::State& state;

        // This row's colour seed (the track's own ID) -- see PT::getTrackColour.
        uint64_t colourSeed;

        juce::Rectangle<int> timelineArea;
        juce::Rectangle<int> groupBadgeArea; // the track's group letters, after its name

        // Level meter (peak, falls back slowly) with a clip light that stays
        // lit after a 0 dBFS hit until the meter is clicked.
        juce::Rectangle<int> meterArea;
        te::LevelMeasurer::Client meterClient;
        float meterDb = -100.0f;
        bool clipped = false;
        juce::Rectangle<int> takeLanesArea; // under the clip lane, while a take folder is open

        // Take folders (TakeFolders.h): one lane per take, swipe to comp.
        std::map<juce::String, std::unique_ptr<te::SmartThumbnail>> takeThumbnails; // by take source
        juce::ValueTree swipeFolder;
        int swipeTake = -1;
        double swipeFrom = 0.0, swipeTo = 0.0;
        void paintTakeLanes (juce::Graphics&);
        bool takeLaneMouseDown (const juce::MouseEvent&);

        juce::Label      nameLabel;
        juce::Slider     volumeSlider;
        juce::TextButton armButton     { "R" };
        juce::TextButton soloButton    { "S" };
        juce::TextButton muteButton    { "M" };
        juce::TextButton monitorButton { "I" };
        std::function<void()> deleteTrack;   // asks, then deletes this track (the panel's)
        juce::TextButton viewButton    { "Vol" }; // waveform <-> volume automation view
        juce::TextButton inputButton   { "In" };  // input selector (tooltip shows the input)
        juce::TextButton outputButton  { "Out" }; // tall rows: where the track goes (PT's I/O view)
        juce::TextButton fxButton      { "FX" };  // the track's inserts, Reaper-style -- see showFxMenu()

        // Click FX: add a plugin straight away if there are none, otherwise
        // list the inserts (open / bypass / remove each) plus "Add FX...".
        void showFxMenu();

        // The Inserts column (InsertChainStrip.h).
        InsertChainStrip insertStrip { track };

        // One SmartThumbnail per clip, kept alive across paints (each one
        // registers with the engine for background waveform generation --
        // recreating them every frame would be wasteful and would keep
        // restarting that work). Synced with the track's actual clip list
        // in refresh(). Drawn against the clip's actual offset/length so
        // a trimmed clip shows the right slice of the source waveform.
        std::unordered_map<te::Clip*, std::unique_ptr<te::SmartThumbnail>> thumbnails;

        void syncThumbnails();

        // Clips are drawn, not components: for screen readers each one has an
        // invisible stand-in over it (its name, position, length; press selects
        // it and moves the playhead there, the menu action opens its menu).
        // Synced in refresh(). The mouse goes through them to the lane.
        class ClipItem;
        std::vector<std::unique_ptr<ClipItem>> clipItems;
        void syncClipItems();

        // Drag/trim state, valid only between mouseDown and the matching
        // mouseUp. Which one a click starts depends on how close it lands
        // to a clip's edge -- see edgeHitZonePixels in the .cpp.
        enum class DragMode { none, move, trimLeft, trimRight, selectRange, fadeIn, fadeOut, automationPoint, automationCurve, warpMarker, gainPoint, reorderTrack, clipGain, scrub, takeSwipe };
        DragMode dragMode = DragMode::none;
        te::Clip* draggedClip = nullptr;
        bool dragTransactionNamed = false;

        // The dragged clip's edit-group partners and where they started.
        struct DragPartner { te::Clip::Ptr clip; te::TimePosition start, end; te::TimeDuration offset; float gainDb; };
        std::vector<DragPartner> dragPartners;
        int dragStartMouseX = 0;
        te::TimePosition dragStartClipStart, dragStartClipEnd;
        te::TimeDuration dragStartClipOffset;
        double selectAnchorSeconds = 0.0;
        int selectAnchorY = 0;   // in the parent's coordinates: which rows a select drag covers
        int draggedPointIndex = -1;
        int warpMarkerIndex = -1;
        juce::ValueTree draggedGainPoint;     // gainPoint: the clip gain line point being dragged
        bool tceTrim = false;                 // Alt+trim: stretch the audio to the new length (PT's TCE)             // warpMarker: the marker being dragged
        int bentSegment = -1;                 // automationCurve: the segment after this point
        float curveAtDown = 0.0f, curveSign = 1.0f;
        bool keepSelectionUntilUp = false;   // a plain click on one of several picked tracks
        float dragStartGainDb = 0.0f;

        // PT10-style clip gain: a small "x.x dB" badge in a clip's
        // bottom-left corner -- drag it up/down to change the clip's gain,
        // double-click it to reset to 0 dB. Empty if the clip is too narrow.
        juce::Rectangle<int> gainBadgeBounds (te::Clip&) const;


        // Right-click a track's name/header: rename, colour, duplicate,
        // new track below, delete (PT's track name menu).
        void showTrackMenu();
        void showClipMenu (te::Clip&);
        void showSpotDialog (te::Clip&);

        // Volume automation (volume view): the track's VolumeAndPan volume
        // parameter's curve, drawn over the lane with its breakpoints.
        // Click adds a point, drag moves one, Alt+click deletes one.
        te::AutomatableParameter* getVolumeParam() const; // whichever parameter the lane shows
        juce::String getLaneName() const;
        void showLaneMenu();
        float yToParamValue (int y) const;
        int paramValueToY (float value) const;
        int findAutomationPointAt (juce::Point<int>) const;
        void paintVolumeAutomation (juce::Graphics&);
        bool automationMouseDown (const juce::MouseEvent&);

        te::Clip* findClipAt (juce::Point<int> localPos) const;
        juce::Rectangle<int> boundsForClip (te::Clip&) const;
        DragMode hitTestEdge (te::Clip&, juce::Point<int> localPos) const;
        AtijEdit::Tool smartToolAt (juce::Point<int> localPos) const;   // the tool in play there (the Smart Tool picks by position)


        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackRow)
    };

    // A Track Stack's header (see TrackStacks.h): fold triangle, name,
    // the stack's own volume, solo and mute. Its lane shows the clips of
    // every track inside it, so a folded stack still shows where things
    // are. Right-click the header for rename/colour/unstack/delete.
    class StackRow : public juce::Component
    {
    public:
        StackRow (te::Edit&, te::FolderTrack&, TimelineMetrics::TimelineView&, AtijEdit::State&);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void refresh();

        te::FolderTrack& getStack() const noexcept  { return stack; }
        std::function<void()> onLayoutChanged; // folded/unfolded, unstacked, deleted

    private:
        te::Edit& edit;
        te::FolderTrack& stack;
        TimelineMetrics::TimelineView& view;
        AtijEdit::State& state;
        juce::Rectangle<int> timelineArea;

        juce::TextButton foldButton;
        juce::Label      nameLabel;
        juce::Slider     volumeSlider;
        juce::TextButton soloButton { "S" };
        juce::TextButton muteButton { "M" };
        InsertChainStrip insertStrip { stack }; // a stack's own inserts (it's a submix)

        void showStackMenu();

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StackRow)
    };

    te::Edit& edit;
    TimelineMetrics::TimelineView& view;
    AtijEdit::State& state;

    juce::TextButton addTrackButton  { "+ Add Track" };
public:
    std::function<void()> onAddTracks;   // "+ Add Track": MainComponent's New Tracks dialog (one audio track if unset)
private:
    juce::TextButton autoRouteButton { "Auto-Route Inputs" };
    juce::OwnedArray<TrackRow> rows;      // every audio track, in order (rowIndex = position here)
    juce::OwnedArray<StackRow> stackRows;

    // Everything shown, top to bottom: stack headers and track rows, with
    // tracks inside a folded stack hidden (height 0).
    struct Entry { juce::Component* component; te::Track* track; bool hidden; };
    std::vector<Entry> entries;
    int getEntryHeight (const Entry&) const;
    juce::String layoutSignature; // what rebuildRows() last built -- see timerCallback
    juce::String getLayoutSignature() const;

    // Rows live inside rowArea (which clips them) and scroll vertically
    // when there are more than fit -- the scrollbar only appears then.
    juce::Component rowArea;
    juce::ScrollBar verticalScrollBar { true };

    // The timeline's horizontal scroll bar (bottom right, under the clip
    // lanes): the session's length plus room to work past its end.
    juce::ScrollBar horizontalScrollBar { false };
    void updateHorizontalScrollBar();
    int scrollY = 0;
    int pinnedArea = 0;   // the pinned tracks' band at the top of rowArea

    void layoutRows();

public:
    // After the Inserts column is shown or hidden (TimelineMetrics::insertsColumnWidth).
    void headerWidthChanged();
    // View > Fit Tracks to Window: every shown track the same height, so they
    // all fit the window (no shorter than Medium -- then they scroll). Returns that height.
    int fitTracksToWindow();
    void repaintAllRows()   { for (auto* r : rows) r->repaint(); repaint(); }   // (a view setting changed, e.g. waveform zoom)

    // (Tests) where a track's row is in the track area, and scrolling it.
    juce::Rectangle<int> rowBoundsOf (const te::Track&) const;
    void scrollToY (int y)   { scrollY = y; layoutRows(); }
    // Scrolls so the track is in view (from the Tracks list's search, say); false if it isn't shown.
    bool scrollToTrack (te::EditItemID);

    // The track whose row is under a point of this panel, or nullptr.
    te::AudioTrack* trackAt (juce::Point<int>) const;

private:

    // Where a dragged track would land, by the row under the pointer (Logic,
    // Reaper): a track row's top or bottom edge -- above or below it, at its
    // level (so between a stack's tracks is inside the stack); its middle --
    // a new summing stack with it, or into its stack if it's in one; a
    // stack's header -- into the stack (its top edge: just above it); below
    // every row -- the end, at the top level.
    struct DropTarget
    {
        enum Kind { none, before, after, onto, intoStack, atEnd };
        Kind kind = none;
        te::Track* target = nullptr;
        juce::Component* row = nullptr;   // the row it's shown on
    };

    DropTarget findDropTarget (juce::Point<int> screenPos, const juce::Array<te::AudioTrack*>& moving) const;
    juce::String describe (const DropTarget&, const juce::Array<te::AudioTrack*>& moving) const;
    void applyDrop (const DropTarget&, juce::Array<te::AudioTrack*> moving);

    DropTarget dropTarget;                 // while a header drag is over the rows
    juce::Point<int> dropPointer;          // (where, in this component)
    juce::Array<te::AudioTrack*> dragging;
    void paintOverChildren (juce::Graphics&) override;
    juce::Array<te::AudioTrack*> tracksToMoveWith (te::AudioTrack&) const;     // it, or every picked track if it's one of them
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;

    // The timer runs fast enough for a smooth playhead (just a repaint --
    // each row reads the live transport position itself in paint()), but
    // only does the heavier per-row refresh (arm/mute/solo state, name,
    // volume, thumbnail sync) every few ticks -- that doesn't need to run
    // at animation rate.
    int refreshCounter = 0;

    // Page scrolling while the transport runs (the playhead reaches the right
    // edge: the next page); a hand scroll while playing pauses it until the
    // next start.
    bool wasRunning = false, wasRecording = false, followSuspended = false;

    // Rows are only repainted when something they show has changed: the
    // playhead, scroll/zoom, selections (via changeDetector), or anything
    // in the Edit itself -- clips, fades, names... (via this listener).
    TimelineMetrics::ChangeDetector changeDetector;
    bool editChanged = true;

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier& id) override
    {
        editChanged = true;

        if (id == TimelineMetrics::trackHeightProperty || id == TakeFolders::expandedProp)
            heightsChanged = true;
    }

    bool heightsChanged = false;
    int getContentHeight() const;
    int getRowTop (int index) const; // index == rows.size() gives the bottom of the last row
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree& c) override
    {
        editChanged = true;
        heightsChanged = heightsChanged || c.hasType (TakeFolders::folderType) || c.hasType (TakeFolders::takeType);
    }

    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree& c, int) override
    {
        editChanged = true;
        heightsChanged = heightsChanged || c.hasType (TakeFolders::folderType) || c.hasType (TakeFolders::takeType);
    }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override              { editChanged = true; }

    void rebuildRows();
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackListPanel)
};
