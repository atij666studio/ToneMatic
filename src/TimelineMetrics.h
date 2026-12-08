#pragma once

#include <JuceHeader.h>
#include "TakeFolders.h"
#include "pt/PTColours.h"

// Shared layout constants -- and shared *state* -- for the timeline area,
// so the ruler and the track clip lanes always agree on where a given
// moment in time lands on screen.
namespace TimelineMetrics
{
    // Repainting on a fixed timer whether or not anything changed costs
    // real CPU at idle (measured: the Edit window's timers alone were a
    // large share of an idle session's CPU). Components feed whatever
    // they display into one of these each tick and only repaint when the
    // combined value actually changes.
    struct ChangeDetector
    {
        bool changed (std::initializer_list<double> values)
        {
            juce::int64 h = 17;

            for (auto v : values)
                h = h * 31 + (juce::int64) std::hash<double>{} (v);

            const bool different = ! hasValue || h != last;
            last = h;
            hasValue = true;
            return different;
        }

        void reset() noexcept   { hasValue = false; }

    private:
        juce::int64 last = 0;
        bool hasValue = false;
    };

    // Width reserved for each track's header cluster (colour strip, name,
    // volume, view/input/FX, mute/solo/arm/monitor/delete) before the clip lane starts.
    // The ruler's blank corner and every track row both use this so their
    // clip lanes line up in the same horizontal position.
    // The SoundCraft look's headers are narrower: its tall rows stack the
    // controls on two lines, and its Medium rows show only the essentials.
    inline int baseTrackHeaderWidth()   { return PT::compactHeaders ? 290 : 402; }

    // The Edit window's Inserts column (each track's insert chain, left to
    // right, between its controls and its lane). Whether it's switched on,
    // and its current width: up to insertsColumnMaxWidth, narrower in a
    // small window so some timeline stays visible, and 0 when it's off or
    // there's no room for it at all (fitInsertsColumn).
    constexpr int insertsColumnMaxWidth = 280;
    inline bool insertsColumnOn = true;
    inline int insertsColumnWidth = 0;

    // Returns true if the width changed.
    inline bool fitInsertsColumn (int editAreaWidth)
    {
        constexpr int minTimeline = 140, minColumn = 100;
        auto w = insertsColumnOn ? juce::jmin (insertsColumnMaxWidth, editAreaWidth - baseTrackHeaderWidth() - minTimeline) : 0;

        if (w < minColumn)
            w = 0;

        auto changed = w != insertsColumnWidth;
        insertsColumnWidth = w;
        return changed;
    }

    // Each track's number beside its colour strip (View > Track Numbers).
    inline bool showTrackNumbers = true;
    constexpr int trackNumberWidth = 20;

    inline int trackHeaderWidth()   { return baseTrackHeaderWidth() + insertsColumnWidth; }

    // The ruler's rows (see RulerBar): Bars|Beats always, the others as
    // View > Rulers has them (PT's ruler show/hide).
    inline bool showMeterRuler = true, showTempoRuler = true, showChordsRuler = true, showArrangerRuler = true;
    inline int rulerHeight()   { return 22 + (showArrangerRuler ? 20 : 0) + (showMeterRuler ? 16 : 0) + (showTempoRuler ? 16 : 0) + (showChordsRuler ? 16 : 0); }
    constexpr int trackRowHeight = 44; // "Medium", the default track height

    // PT-style track heights (right-click a track > Height, or Ctrl+Up/Down
    // on the selected track). Stored per track in the session.
    struct TrackHeight { const char* name; int pixels; };
    inline constexpr TrackHeight trackHeights[] = { { "Medium", 44 }, { "Large", 80 }, { "Tall", 104 }, { "Jumbo", 140 }, { "Extreme", 240 } };

    // A track's height until it's set: Medium, or Tall under the SoundCraft look
    // (room for its two-line header and a big waveform).
    inline int defaultTrackHeight()   { return PT::compactHeaders ? 104 : trackRowHeight; }
    inline const juce::Identifier trackHeightProperty { "tonematicTrackHeight" };

    // A preset's height, or any height between the smallest and largest preset
    // (View > Fit Tracks to Window sets those).
    inline int getTrackHeight (const juce::ValueTree& trackState)
    {
        auto h = (int) trackState.getProperty (trackHeightProperty, defaultTrackHeight());

        if (h >= trackHeights[0].pixels && h <= trackHeights[std::size (trackHeights) - 1].pixels)
            return h;

        return defaultTrackHeight();
    }

    // Steps the height up or down one preset (not undoable -- it's a view setting).
    // The whole row: the track's height plus the lanes of any open take
    // folder (see TakeFolders.h).
    inline int getRowHeight (const juce::ValueTree& trackState)
    {
        return getTrackHeight (trackState) + TakeFolders::getExtraLaneHeight (trackState);
    }

    // PT's Track Pin: a pinned track stays at the top of the Edit window
    // while the others scroll under it. Reaper's spacers: a gap below a track
    // to set groups apart. Both kept on the track (undoable).
    inline const juce::Identifier pinnedProperty { "tonematicPinned" }, spacerProperty { "tonematicSpacerBelow" };
    constexpr int spacerHeight = 18;

    inline bool isPinned (const juce::ValueTree& trackState)      { return (bool) trackState.getProperty (pinnedProperty, false); }
    inline bool hasSpacerBelow (const juce::ValueTree& trackState) { return (bool) trackState.getProperty (spacerProperty, false); }

    inline void stepTrackHeight (juce::ValueTree trackState, int direction)
    {
        // To the next preset up or down (from a fitted height too, which sits between them).
        auto current = getTrackHeight (trackState);
        int next = current;

        if (direction > 0)
        {
            for (auto& t : trackHeights)
                if (t.pixels > current) { next = t.pixels; break; }
        }
        else
        {
            for (auto& t : trackHeights)
                if (t.pixels < current) next = t.pixels;
        }

        trackState.setProperty (trackHeightProperty, next, nullptr);
    }

    // PT's waveform zoom (Ctrl+Alt+] / [): how tall audio waveforms are drawn,
    // to see quiet material. Only the picture -- the audio is untouched.
    inline float waveformZoom = 1.0f;
    constexpr float maxWaveformZoom = 64.0f;

    constexpr double defaultPixelsPerSecond = 40.0;
    constexpr double minPixelsPerSecond = 4.0;
    constexpr double maxPixelsPerSecond = 400.0;

    // The mutable half of the timeline's coordinate system: how far
    // scrolled (in seconds) and how zoomed in (pixels per second) it is.
    // MainComponent owns one instance and passes it by reference to
    // RulerBar and TrackListPanel (which threads it down to each
    // TrackRow), so scrolling/zooming in either place moves both --
    // there's no separate scrollbar/zoom-slider widget, both repaint on
    // their own timers so a shared value just shows up on the next tick.
    struct TimelineView
    {
        double scrollSeconds = 0.0;
        double pixelsPerSecond = defaultPixelsPerSecond;

        int timeToX (double seconds) const noexcept
        {
            return trackHeaderWidth() + juce::roundToInt ((seconds - scrollSeconds) * pixelsPerSecond);
        }

        double xToTime (int x) const noexcept
        {
            return scrollSeconds + (x - trackHeaderWidth()) / pixelsPerSecond;
        }

        // Changes the zoom level while keeping the time under localX
        // fixed on screen -- the standard "zoom to cursor" behaviour,
        // rather than always zooming around the left edge.
        void zoomAroundX (int localX, double factor)
        {
            auto timeUnderCursor = xToTime (localX);
            pixelsPerSecond = juce::jlimit (minPixelsPerSecond, maxPixelsPerSecond, pixelsPerSecond * factor);
            scrollSeconds = juce::jmax (0.0, timeUnderCursor - (localX - trackHeaderWidth()) / pixelsPerSecond);
        }
    };
}
