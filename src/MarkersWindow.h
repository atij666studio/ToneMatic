#pragma once

#include <JuceHeader.h>
#include "Dialogs.h"
#include "pt/PTColours.h"

namespace te = tracktion;

// PT's Memory Locations window / Logic's marker list / Reaper's marker
// manager: every marker with its number, name and position. Click one to
// go there, double-click to rename; Add puts a new one at the playhead,
// Delete removes the selected one. Keeps itself up to date.
class MarkersWindow : public juce::DocumentWindow
{
public:
    MarkersWindow (te::Edit& edit, std::function<void()> addMarkerAtPlayhead)
        : juce::DocumentWindow ("Markers", PT::panelBg, juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Content (edit, std::move (addMarkerAtPlayhead)), true);
        setResizable (true, false);
        setAlwaysOnTop (true);
        centreWithSize (420, 360);
    }

    void closeButtonPressed() override   { setVisible (false); }

    // Markers in time order (the marker manager keeps them by creation).
    static juce::Array<te::MarkerClip*> getSortedMarkers (te::Edit& edit)
    {
        juce::Array<te::MarkerClip*> markers;

        for (auto* m : edit.getMarkerManager().getMarkers())
            markers.add (m);

        std::sort (markers.begin(), markers.end(), [] (auto* a, auto* b)
                   { return a->getPosition().getStart() < b->getPosition().getStart(); });
        return markers;
    }

private:
    struct Content : public juce::Component, private juce::ListBoxModel, private juce::Timer
    {
        Content (te::Edit& e, std::function<void()> addMarker) : edit (e), addMarkerAtPlayhead (std::move (addMarker))
        {
            addAndMakeVisible (list);
            list.setModel (this);
            list.setRowHeight (24);
            list.setColour (juce::ListBox::backgroundColourId, PT::recessedBg);

            for (auto* b : { &addButton, &deleteButton })
                addAndMakeVisible (b);

            addButton.onClick = [this]
            {
                if (addMarkerAtPlayhead) addMarkerAtPlayhead();
                refresh();
            };

            deleteButton.onClick = [this]
            {
                if (auto* m = markers[list.getSelectedRow()])
                    m->removeFromParent();

                refresh();
            };

            refresh();
            startTimerHz (4);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto buttons = r.removeFromBottom (28);
            r.removeFromBottom (6);
            list.setBounds (r);
            addButton.setBounds (buttons.removeFromLeft (130));
            buttons.removeFromLeft (6);
            deleteButton.setBounds (buttons.removeFromLeft (80));
        }

        int getNumRows() override   { return markers.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            auto* m = markers[row];

            if (m == nullptr)
                return;

            if (selected)
                g.fillAll (PT::toolSelected.withAlpha (0.5f));

            auto pos = m->getPosition().getStart();
            auto bb = edit.tempoSequence.toBarsAndBeats (pos);
            auto where = juce::String::formatted ("%03d|%02d", bb.bars + 1, bb.getWholeBeats() + 1)
                         + "   " + juce::String (pos.inSeconds(), 3) + " s";

            g.setColour (PT::markerColour);
            g.fillRect (4, 4, 4, h - 8);
            g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
            g.drawText (juce::String (row + 1), 12, 0, 26, h, juce::Justification::centredLeft);
            g.setColour (PT::textPrimary);
            g.setFont (juce::Font (juce::FontOptions (13.0f)));
            g.drawText (m->getName(), 40, 0, w / 2 - 40, h, juce::Justification::centredLeft, true);
            g.setColour (PT::textSecondary);
            g.drawText (where, w / 2, 0, w / 2 - 6, h, juce::Justification::centredRight);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent&) override
        {
            if (auto* m = markers[row])
                edit.getTransport().setPosition (m->getPosition().getStart());
        }

        void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
        {
            auto* m = markers[row];

            if (m == nullptr)
                return;

            te::Clip::Ptr markerPtr (m);
            auto* w = new juce::AlertWindow ("Rename Marker", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", m->getName());
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, markerPtr] (int r)
            {
                if (r == 1 && w->getTextEditorContents ("name").isNotEmpty())
                    markerPtr->setName (w->getTextEditorContents ("name"));
            }), true);
            focusAlertTextField (*w, "name");
        }

        void deleteKeyPressed (int) override    { deleteButton.triggerClick(); }

        // Delete only with a marker picked.
        void selectedRowsChanged (int row) override   { deleteButton.setEnabled (markers[row] != nullptr); }

        // No markers yet: how to add them.
        void paintOverChildren (juce::Graphics& g) override
        {
            if (markers.isEmpty())
            {
                g.setColour (PT::textDimmed);
                g.setFont (juce::FontOptions (13.0f));
                g.drawFittedText ("No markers yet. Add at Playhead (or press M) to mark a spot; "
                                  "click one here to jump to it, double-click to rename it.",
                                  list.getBounds().reduced (20), juce::Justification::centred, 4);
            }
        }

    private:
        te::Edit& edit;
        std::function<void()> addMarkerAtPlayhead;
        juce::ListBox list;
        juce::TextButton addButton { "Add at Playhead" }, deleteButton { "Delete" };
        juce::Array<te::MarkerClip*> markers;
        juce::String lastSignature;

        void refresh()
        {
            markers = getSortedMarkers (edit);
            list.updateContent();
            list.repaint();
            deleteButton.setEnabled (markers[list.getSelectedRow()] != nullptr);
            repaint();
        }

        // Markers change from elsewhere too (Enter, the ruler, undo).
        void timerCallback() override
        {
            juce::String sig;

            for (auto* m : getSortedMarkers (edit))
                sig << m->itemID.toString() << m->getName() << m->getPosition().getStart().inSeconds() << ";";

            if (sig != lastSignature)
            {
                lastSignature = sig;
                refresh();
            }
        }
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MarkersWindow)
};
