#pragma once

#include <JuceHeader.h>
#include "pt/PTColours.h"

namespace te = tracktion;

// PT's Undo History / Reaper's Undo History / Logic's Undo History: every
// step since the session was opened, oldest first, with the steps you've
// undone (and could redo) dimmed below the current one. Click any step
// to go back to just after it -- or forward again.
class UndoHistoryWindow : public juce::DocumentWindow
{
public:
    explicit UndoHistoryWindow (te::Edit& edit)
        : juce::DocumentWindow ("Undo History", PT::panelBg, juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Content (edit), true);
        setResizable (true, false);
        setAlwaysOnTop (true);
        centreWithSize (340, 420);
    }

    void closeButtonPressed() override   { setVisible (false); }

private:
    struct Content : public juce::Component, private juce::ListBoxModel, private juce::Timer
    {
        explicit Content (te::Edit& e) : edit (e)
        {
            addAndMakeVisible (list);
            list.setModel (this);
            list.setRowHeight (22);
            list.setColour (juce::ListBox::backgroundColourId, PT::recessedBg);
            refresh();
            startTimerHz (4);
        }

        void resized() override   { list.setBounds (getLocalBounds().reduced (8)); }

        // Row 0 is the session as opened; then each step, oldest first.
        int getNumRows() override   { return 1 + done.size() + undone.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
        {
            const int current = done.size(); // the row we're at
            const bool isUndone = row > current;

            if (row == current)
                g.fillAll (PT::toolSelected.withAlpha (0.45f));

            auto name = row == 0 ? juce::String ("(session opened)")
                      : row <= done.size() ? done[row - 1]
                                           : undone[row - current - 1];

            g.setColour (isUndone ? PT::textSecondary.withAlpha (0.6f) : PT::textPrimary);
            g.setFont (juce::Font (juce::FontOptions (13.0f, isUndone ? juce::Font::italic : juce::Font::plain)));
            g.drawText (juce::String (row) + "   " + name, 8, 0, w - 16, h, juce::Justification::centredLeft, true);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent&) override
        {
            auto& um = edit.getUndoManager();
            const int current = done.size();

            for (int i = current; i > row; --i)  um.undo();
            for (int i = current; i < row; ++i)  um.redo();

            refresh();
        }

    private:
        te::Edit& edit;
        juce::ListBox list;
        juce::StringArray done, undone; // done: oldest first; undone: next redo first
        juce::String signature;

        static juce::String nameOf (const juce::String& d)   { return d.isEmpty() ? juce::String ("Edit") : d; }

        void refresh()
        {
            auto& um = edit.getUndoManager();
            done.clear();
            undone.clear();

            auto undos = um.getUndoDescriptions(); // most recent first

            for (int i = undos.size(); --i >= 0;)
                done.add (nameOf (undos[i]));

            for (auto& d : um.getRedoDescriptions())
                undone.add (nameOf (d));

            list.updateContent();
            list.repaint();
            list.scrollToEnsureRowIsOnscreen (done.size());
        }

        void timerCallback() override
        {
            auto& um = edit.getUndoManager();
            auto sig = um.getUndoDescriptions().joinIntoString ("|") + "#" + um.getRedoDescriptions().joinIntoString ("|");

            if (sig != signature)
            {
                signature = sig;
                refresh();
            }
        }
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UndoHistoryWindow)
};
