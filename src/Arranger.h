#pragma once

#include <JuceHeader.h>
#include "TimelineMetrics.h"

namespace te = tracktion;

// The arranger track (Logic's Arrangement track, Studio One's Arranger,
// Cubase's Arranger): named song sections -- Intro, Verse, Chorus -- in a
// lane above the tracks. A section is a handle on that stretch of the whole
// song: drag it before another section to move the music (every track's
// clips and automation, and the chords), Alt+drag to copy it there,
// Duplicate to repeat it, Delete to take it out and close the gap. The
// sections are Tracktion's arranger clips, so they move with the music.
namespace Arranger
{
    struct Section
    {
        te::EditItemID id;
        juce::String name;
        te::TimeRange range;
        juce::Colour colour;
    };

    std::vector<Section> getSections (te::Edit&);   // in time order
    std::optional<Section> findSection (te::Edit&, te::EditItemID);
    std::optional<Section> sectionAt (te::Edit&, te::TimePosition);

    // A new section over a range (named for where it falls in the song unless given a name).
    te::EditItemID addSection (te::Edit&, te::TimeRange, juce::String name = {});
    void rename (te::Edit&, te::EditItemID, const juce::String&);
    void setColour (te::Edit&, te::EditItemID, juce::Colour);
    void resize (te::Edit&, te::EditItemID, te::TimeRange);        // just the section, not the music
    void removeSectionOnly (te::Edit&, te::EditItemID);            // the music stays

    // The music: each one undo step.
    te::EditItemID duplicate (te::Edit&, te::EditItemID);                       // a copy straight after it; the copy's id
    void remove (te::Edit&, te::EditItemID);                                    // its music too, and the gap closed
    void moveTo (te::Edit&, te::EditItemID, te::TimePosition destination, bool copy);   // to a section boundary

    // The steps those are made of (every track, its automation, the chords).
    void insertSpace (te::Edit&, te::TimeRange);
    void copyMusic (te::Edit&, te::TimeRange source, te::TimePosition destination);   // into space already made
    void deleteMusic (te::Edit&, te::TimeRange);                                     // and close the gap

    // Alternatives (scratch pads): other versions of a section's music, kept aside by name and swapped in
    // (what was there becomes an alternative itself). One undo step each.
    juce::StringArray alternativesOf (te::Edit&, te::EditItemID);
    void saveAlternative (te::Edit&, te::EditItemID, const juce::String& name);
    void swapInAlternative (te::Edit&, te::EditItemID, int index);

    juce::Colour colourFor (const juce::String& name);
    juce::String nextName (te::Edit&, te::TimePosition);   // Intro, Verse, Chorus...

    // The ruler's arranger lane.
    class Lane
    {
    public:
        Lane (te::Edit&, TimelineMetrics::TimelineView&);

        void paint (juce::Graphics&, juce::Rectangle<int> lane, int timelineLeft);
        void mouseDown (const juce::MouseEvent&, juce::Rectangle<int> lane);
        void mouseDrag (const juce::MouseEvent&, juce::Rectangle<int> lane);
        void mouseUp (const juce::MouseEvent&, juce::Rectangle<int> lane);
        void mouseDoubleClick (const juce::MouseEvent&, juce::Rectangle<int> lane);
        void addAtPlayheadOrSelection();
        juce::String getTooltip (juce::Point<int>, juce::Rectangle<int> lane);

        double signature() const;   // changes when anything shown changes

        std::function<void()> repaint;
        std::function<void (te::TimeRange)> onSelectRange;   // a section clicked: its range becomes the selection
        std::function<te::TimeRange()> getSelection;

    private:
        te::Edit& edit;
        TimelineMetrics::TimelineView& view;

        enum class Drag { none, pending, move, startEdge, endEdge };
        Drag drag = Drag::none;
        te::EditItemID dragged;
        te::TimeRange draggedRange;
        int dragX = 0;
        bool dragCopies = false;

        std::optional<Section> sectionAtX (int x) const;
        te::TimePosition dropTarget (int x) const;   // the boundary nearest the pointer
        te::TimePosition barAt (double seconds) const;
        void showMenu (std::optional<Section>, te::TimePosition at);
        void askName (te::EditItemID, const juce::String& current);
    };

    // --batch arranger: sections added; one duplicated, moved, copied, deleted -- the music and chords follow.
    juce::String test (te::Edit&);
}
