#pragma once

#include <JuceHeader.h>
#include "TimelineMetrics.h"
#include "TrackStacks.h"
#include "EngineHelpers.h"
#include "pt/PTColours.h"

namespace te = tracktion;

// The overview strip above the ruler (Cubase's Project Overview, Studio One's
// overview, PT's Universe): the whole session in miniature -- one thin band per
// shown track with its clips in their colours, the playhead, and a box around
// the part on screen. Click anywhere to jump there (the box centres on it), or
// drag the box to scroll; the wheel zooms around the mouse, as on the timeline.
class SessionOverview : public juce::Component,
                        private juce::Timer
{
public:
    SessionOverview (te::Edit& e, TimelineMetrics::TimelineView& v) : edit (e), view (v)
    {
        startTimerHz (5);
    }

    static constexpr int preferredHeight = 34;

    // The timeline's width on screen (the track list's lane width), for the box.
    std::function<int()> getTimelineWidth;
    std::function<void()> onViewChanged;   // scrolled from here: the timeline repaints

    void paint (juce::Graphics& g) override
    {
        g.fillAll (PT::rulerBg);
        auto label = getLocalBounds().withWidth (mapLeft());
        g.setColour (PT::textSecondary);
        g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        g.drawText ("Overview", label.withTrimmedRight (10), juce::Justification::centredRight);

        auto map = mapArea();
        g.setColour (PT::timelineBg.darker (0.3f));
        g.fillRect (map);

        // One band per shown track, its clips as blocks.
        auto tracks = shownTracks();
        const auto total = totalSeconds();

        if (! tracks.isEmpty())
        {
            const float band = (float) (map.getHeight() - 2) / (float) tracks.size();

            for (int i = 0; i < tracks.size(); ++i)
            {
                auto* t = tracks[i];
                const float y = (float) map.getY() + 1.0f + band * (float) i;
                g.setColour (PT::trackColourFor (t->getColour(), AtijEngine::trackColourSeed (*t)).withAlpha (0.85f));

                if (auto* ct = dynamic_cast<te::ClipTrack*> (t))
                    for (auto* c : ct->getClips())
                    {
                        const auto x1 = timeToX (c->getPosition().getStart().inSeconds(), total);
                        const auto x2 = timeToX (c->getPosition().getEnd().inSeconds(), total);
                        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x1, y, juce::jmax (x1 + 1.0f, x2), y + juce::jmax (1.0f, band - (band > 3.0f ? 1.0f : 0.0f))));
                    }
            }
        }

        // Markers: thin lines.
        g.setColour (PT::markerColour.withAlpha (0.8f));

        for (auto* m : edit.getMarkerManager().getMarkers())
            g.drawVerticalLine ((int) timeToX (m->getPosition().getStart().inSeconds(), total), (float) map.getY(), (float) map.getBottom());

        // What's on screen.
        auto box = visibleBox (total);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.fillRect (box);
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.drawRect (box, 1.0f);

        // The playhead.
        g.setColour (juce::Colours::yellow);
        g.drawVerticalLine ((int) timeToX (edit.getTransport().getPosition().inSeconds(), total), (float) map.getY(), (float) map.getBottom());

        g.setColour (PT::barLine.withAlpha (0.6f));
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto total = totalSeconds();
        auto box = visibleBox (total);

        // On the box: drag it. Elsewhere: centre the view there, then drag from it.
        if (! box.contains (e.position))
            centreOn (xToTime ((float) e.x, total));

        dragStartScroll = view.scrollSeconds;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto total = totalSeconds();
        const auto perPixel = total / juce::jmax (1, mapArea().getWidth());
        setScroll (dragStartScroll + e.getDistanceFromDragStartX() * perPixel);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        // Zoom around the time under the mouse.
        const auto t = xToTime ((float) e.x, totalSeconds());
        const auto factor = w.deltaY > 0 ? 1.25 : 0.8;
        const auto width = (double) timelineWidth();
        view.pixelsPerSecond = juce::jlimit (TimelineMetrics::minPixelsPerSecond, TimelineMetrics::maxPixelsPerSecond, view.pixelsPerSecond * factor);
        setScroll (t - width / view.pixelsPerSecond * 0.5);
    }

    juce::MouseCursor getMouseCursor() override   { return juce::MouseCursor::DraggingHandCursor; }

    // A click at this fraction of the strip's width (--batch overview): returns
    // the time at the centre of the view after it.
    double testClickAt (double fraction)
    {
        const auto map = mapArea();
        centreOn (xToTime ((float) map.getX() + (float) map.getWidth() * (float) fraction, totalSeconds()));
        return view.scrollSeconds + timelineWidth() / view.pixelsPerSecond * 0.5;
    }

    double totalSeconds() const
    {
        // The session (or one screenful, if that's longer) and a little room past
        // it -- not where the view is, so the strip doesn't rescale as you scroll.
        const auto end = juce::jmax (edit.getLength().inSeconds(), timelineWidth() / view.pixelsPerSecond);
        return juce::jmax (10.0, end * 1.1);
    }

private:
    te::Edit& edit;
    TimelineMetrics::TimelineView& view;
    TimelineMetrics::ChangeDetector changes;
    double dragStartScroll = 0.0;

    int mapLeft() const                       { return juce::jmin (TimelineMetrics::trackHeaderWidth(), getWidth() / 3); }
    juce::Rectangle<int> mapArea() const      { return getLocalBounds().withTrimmedLeft (mapLeft()).reduced (0, 3).withTrimmedRight (4); }
    int timelineWidth() const                 { return juce::jmax (1, getTimelineWidth ? getTimelineWidth() : getWidth() - TimelineMetrics::trackHeaderWidth()); }

    float timeToX (double seconds, double total) const
    {
        const auto map = mapArea();
        return (float) map.getX() + (float) (seconds / total) * (float) map.getWidth();
    }

    double xToTime (float x, double total) const
    {
        const auto map = mapArea();
        return juce::jmax (0.0, (double) (x - (float) map.getX()) / juce::jmax (1, map.getWidth()) * total);
    }

    juce::Rectangle<float> visibleBox (double total) const
    {
        const auto map = mapArea().toFloat();
        const auto x1 = timeToX (view.scrollSeconds, total);
        const auto x2 = timeToX (view.scrollSeconds + timelineWidth() / view.pixelsPerSecond, total);
        return juce::Rectangle<float>::leftTopRightBottom (x1, map.getY(), juce::jmax (x1 + 3.0f, x2), map.getBottom());
    }

    void centreOn (double seconds)   { setScroll (seconds - timelineWidth() / view.pixelsPerSecond * 0.5); }

    void setScroll (double seconds)
    {
        view.scrollSeconds = juce::jmax (0.0, seconds);
        repaint();

        if (onViewChanged)
            onViewChanged();
    }

    juce::Array<te::Track*> shownTracks() const
    {
        juce::Array<te::Track*> list;

        for (auto* t : te::getAudioTracks (edit))
            if (! TrackStacks::isHiddenTrack (*t))
                list.add (t);

        return list;
    }

    void timerCallback() override
    {
        // Repaint only when something it shows moved (see ChangeDetector).
        double clips = 0.0;

        for (auto* t : te::getAudioTracks (edit))
            for (auto* c : t->getClips())
                clips += c->getPosition().getStart().inSeconds() * 3.1 + c->getPosition().getLength().inSeconds() + 1.0;

        if (changes.changed ({ view.scrollSeconds, view.pixelsPerSecond, edit.getTransport().getPosition().inSeconds(),
                               edit.getLength().inSeconds(), clips, (double) getWidth(), (double) timelineWidth(),
                               (double) edit.getMarkerManager().getMarkers().size() }))
            repaint();
    }
};
