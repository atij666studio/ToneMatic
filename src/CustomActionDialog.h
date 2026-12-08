#pragma once

#include <JuceHeader.h>
#include "Actions.h"
#include "Scripting.h"
#include "pt/PTColours.h"

// Reaper's custom actions: pick existing actions into a list, in order,
// name it, and it becomes one action (a script in the Scripts folder) that
// runs them all -- with its own shortcut if you give it one.
class CustomActionDialog : public juce::Component,
                           private juce::TextEditor::Listener
{
public:
    std::function<void (const juce::File& made)> onSaved;

    explicit CustomActionDialog (const ActionList& list) : actions (list)
    {
        for (auto& a : actions.getAll())
            if (! a.id.startsWith ("script:"))
                all.add ({ a.id, a.category + ": " + a.name });

        for (auto* c : std::initializer_list<juce::Component*> { &search, &available, &chosen, &addButton, &removeButton, &upButton,
                                                                  &downButton, &nameEditor, &saveButton, &cancelButton, &nameLabel })
            addAndMakeVisible (c);

        search.setTextToShowWhenEmpty ("Search actions...", PT::textDimmed);
        search.setTitle ("Search actions");
        search.addListener (this);
        nameEditor.setTextToShowWhenEmpty ("Name, e.g. \"Bounce and play\"", PT::textDimmed);
        nameEditor.setTitle ("Action name");
        nameLabel.setText ("Name", juce::dontSendNotification);

        available.setModel (&availableModel);
        chosen.setModel (&chosenModel);
        addButton.onClick = [this] { addSelected(); };
        removeButton.onClick = [this] { if (auto r = chosen.getSelectedRow(); r >= 0) { sequence.remove (r); chosen.updateContent(); repaint(); } };
        upButton.onClick = [this] { move (-1); };
        downButton.onClick = [this] { move (1); };
        saveButton.onClick = [this] { save(); };
        cancelButton.onClick = [this] { close(); };
        saveButton.setColour (juce::TextButton::buttonColourId, PT::toolSelected);

        filter();
        setSize (760, 460);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto bottom = r.removeFromBottom (30);
        cancelButton.setBounds (bottom.removeFromRight (90));
        bottom.removeFromRight (8);
        saveButton.setBounds (bottom.removeFromRight (120));
        nameLabel.setBounds (bottom.removeFromLeft (44));
        nameEditor.setBounds (bottom.reduced (0, 2));
        r.removeFromBottom (10);

        auto left = r.removeFromLeft ((r.getWidth() - 100) / 2);
        search.setBounds (left.removeFromTop (26));
        left.removeFromTop (6);
        available.setBounds (left);

        auto middle = r.removeFromLeft (100).reduced (8, 0);
        middle.removeFromTop (60);
        for (auto* b : { &addButton, &removeButton, &upButton, &downButton })
        {
            b->setBounds (middle.removeFromTop (28));
            middle.removeFromTop (6);
        }

        r.removeFromTop (32);
        chosen.setBounds (r);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (PT::panelBg);
        g.setColour (PT::textSecondary);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Runs, in this order:", chosen.getBounds().withY (chosen.getY() - 24).withHeight (20), juce::Justification::centredLeft);
    }

private:
    const ActionList& actions;
    juce::Array<std::pair<juce::String, juce::String>> all, shown, sequence;   // id, label
    juce::TextEditor search, nameEditor;
    juce::Label nameLabel;
    juce::TextButton addButton { "Add >" }, removeButton { "< Remove" }, upButton { "Up" }, downButton { "Down" },
                     saveButton { "Save Action" }, cancelButton { "Cancel" };

    struct Model : juce::ListBoxModel
    {
        Model (CustomActionDialog& o, bool c) : owner (o), isChosen (c) {}
        CustomActionDialog& owner;
        bool isChosen;

        juce::Array<std::pair<juce::String, juce::String>>& items() { return isChosen ? owner.sequence : owner.shown; }
        int getNumRows() override   { return items().size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, items().size()))
                return;

            if (selected)
                g.fillAll (PT::toolSelected);

            g.setColour (PT::textPrimary);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText ((isChosen ? juce::String (row + 1) + ".  " : juce::String()) + items()[row].second, 6, 0, w - 8, h,
                        juce::Justification::centredLeft, true);
        }

        void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override
        {
            if (! isChosen)
                owner.addSelected();
        }
    };

    Model availableModel { *this, false }, chosenModel { *this, true };
    juce::ListBox available { "Actions", nullptr }, chosen { "Custom action", nullptr };

    void textEditorTextChanged (juce::TextEditor&) override   { filter(); }

    void filter()
    {
        shown.clear();

        for (auto& a : all)
            if (search.isEmpty() || a.second.containsIgnoreCase (search.getText()))
                shown.add (a);

        available.updateContent();
        available.repaint();
    }

    void addSelected()
    {
        if (auto r = available.getSelectedRow(); juce::isPositiveAndBelow (r, shown.size()))
        {
            sequence.add (shown[r]);
            chosen.updateContent();
            chosen.selectRow (sequence.size() - 1);
        }
    }

    void move (int by)
    {
        const int r = chosen.getSelectedRow();

        if (r < 0 || ! juce::isPositiveAndBelow (r + by, sequence.size()))
            return;

        sequence.swap (r, r + by);
        chosen.updateContent();
        chosen.selectRow (r + by);
    }

    void save()
    {
        if (sequence.isEmpty() || nameEditor.isEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Custom Action", "Give it a name and at least one action.");
            return;
        }

        juce::StringArray ids;

        for (auto& s : sequence)
            ids.add (s.first);

        auto file = Scripting::makeCustomAction (nameEditor.getText().trim(), ids);

        if (onSaved)
            onSaved (file);

        close();
    }

    void close()
    {
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState (0);
    }
};
