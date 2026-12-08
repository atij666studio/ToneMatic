#pragma once

#include <JuceHeader.h>
#include "Actions.h"
#include "pt/PTColours.h"

// Reaper's Actions window: type to filter every command, run one
// (double-click / Enter / Run), and change its shortcuts -- Add Shortcut
// then press the keys (a key already in use is offered for reassigning),
// Clear, or Reset All to the defaults.
class ActionsWindow : public juce::DocumentWindow
{
public:
    ActionsWindow (ActionList& list)
        : juce::DocumentWindow ("Actions & Shortcuts", PT::panelBg, juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Content (list), true);
        setResizable (true, false);
        centreWithSize (640, 520);
    }

    void closeButtonPressed() override   { setVisible (false); }

    // Shows the window ready to type into its search box (Reaper's action
    // list opens like that).
    void showAndFocus()
    {
        setVisible (true);
        toFront (true);

        if (auto* c = dynamic_cast<Content*> (getContentComponent()))
            juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<Content> (c)]
            {
                if (sp != nullptr) sp->focusSearch();
            });
    }

private:
    //==============================================================================
    // Captures the next key pressed (ignoring lone modifier keys).
    struct KeyCatcher : public juce::Component
    {
        std::function<void (juce::KeyPress)> onKey;
        std::function<void()> onCancel;

        KeyCatcher()  { setWantsKeyboardFocus (true); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::recessedBg.withAlpha (0.95f));
            g.setColour (PT::textPrimary);
            g.setFont (juce::Font (juce::FontOptions (16.0f)));
            g.drawFittedText ("Press the shortcut keys now...\n(Esc twice to cancel)", getLocalBounds(), juce::Justification::centred, 2);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && lastWasEscape) { if (onCancel) onCancel(); return true; }

            lastWasEscape = k == juce::KeyPress::escapeKey;

            if (! lastWasEscape && onKey)
                onKey (k);

            return true;
        }

        bool lastWasEscape = false;
    };

    //==============================================================================
    struct Content : public juce::Component, private juce::ListBoxModel
    {
        Content (ActionList& l) : list (l)
        {
            addAndMakeVisible (search);
            search.setTextToShowWhenEmpty ("Type to find an action...", PT::textSecondary);
            search.setTitle ("Find an action");
            search.onTextChange = [this] { refilter(); };
            search.onReturnKey = [this] { runSelected(); };

            addAndMakeVisible (listBox);
            listBox.setModel (this);
            listBox.setRowHeight (22);
            listBox.setColour (juce::ListBox::backgroundColourId, PT::recessedBg);

            for (auto* b : { &runButton, &addKeyButton, &clearKeysButton, &resetButton })
                addAndMakeVisible (b);

            runButton.onClick = [this] { runSelected(); };
            addKeyButton.onClick = [this] { captureKey(); };
            clearKeysButton.onClick = [this]
            {
                if (auto* a = selectedAction())
                    list.setKeys (a->id, {});

                listBox.repaint();
            };
            resetButton.onClick = [this]
            {
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Reset All Shortcuts",
                                                    "Put every shortcut back to its default?", "Reset", "Cancel", nullptr,
                                                    juce::ModalCallbackFunction::create ([this, sp = juce::Component::SafePointer<Content> (this)] (int r)
                                                    {
                                                        if (r == 1 && sp != nullptr) { list.resetAll(); listBox.repaint(); }
                                                    }));
            };

            addChildComponent (catcher);
            refilter();
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            search.setBounds (r.removeFromTop (26));
            r.removeFromTop (6);
            auto buttons = r.removeFromBottom (28);
            r.removeFromBottom (6);
            listBox.setBounds (r);
            catcher.setBounds (getLocalBounds());

            runButton.setBounds (buttons.removeFromLeft (80));
            buttons.removeFromLeft (6);
            addKeyButton.setBounds (buttons.removeFromLeft (120));
            buttons.removeFromLeft (6);
            clearKeysButton.setBounds (buttons.removeFromLeft (120));
            resetButton.setBounds (buttons.removeFromRight (150));
        }

        int getNumRows() override   { return (int) filtered.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, (int) filtered.size()))
                return;

            auto& a = list.getAll()[filtered[(size_t) row]];

            if (selected)
                g.fillAll (PT::toolSelected.withAlpha (0.5f));

            g.setFont (juce::Font (juce::FontOptions (13.0f)));
            g.setColour (PT::textPrimary);
            g.drawText (a.name, 6, 0, w / 2 - 6, h, juce::Justification::centredLeft, true);
            g.setColour (PT::textSecondary);
            g.drawText (a.category, w / 2, 0, w / 5, h, juce::Justification::centredLeft, true);
            g.setColour (PT::counterText);
            g.drawText (list.getKeysDescription (a.id), w / 2 + w / 5, 0, w - (w / 2 + w / 5) - 6, h, juce::Justification::centredRight, true);
        }

        void focusSearch()   { search.grabKeyboardFocus(); search.selectAll(); }

        void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override  { runSelected(); }
        void returnKeyPressed (int) override                                    { runSelected(); }

    private:
        ActionList& list;
        juce::TextEditor search;
        juce::ListBox listBox;
        juce::TextButton runButton { "Run" }, addKeyButton { "Add Shortcut..." },
                         clearKeysButton { "Clear Shortcuts" }, resetButton { "Reset All to Defaults" };
        KeyCatcher catcher;
        std::vector<size_t> filtered;

        void refilter()
        {
            filtered.clear();
            auto words = juce::StringArray::fromTokens (search.getText().toLowerCase(), " ", {});
            auto& all = list.getAll();

            for (size_t i = 0; i < all.size(); ++i)
            {
                auto hay = (all[i].name + " " + all[i].category).toLowerCase();
                bool match = true;

                for (auto& w : words)
                    match = match && hay.contains (w);

                if (match)
                    filtered.push_back (i);
            }

            listBox.updateContent();
            listBox.selectRow (0);
            listBox.repaint();
        }

        const ActionList::Action* selectedAction() const
        {
            auto row = listBox.getSelectedRow();
            return juce::isPositiveAndBelow (row, (int) filtered.size()) ? &list.getAll()[filtered[(size_t) row]] : nullptr;
        }

        void runSelected()
        {
            if (auto* a = selectedAction())
                list.run (a->id);
        }

        void captureKey()
        {
            auto* a = selectedAction();

            if (a == nullptr)
                return;

            auto id = a->id;
            catcher.setVisible (true);
            catcher.toFront (true);
            catcher.grabKeyboardFocus();

            catcher.onCancel = [this] { catcher.setVisible (false); };
            catcher.onKey = [this, id] (juce::KeyPress key)
            {
                catcher.setVisible (false);
                auto* other = list.findForKey (key);

                if (other == nullptr || other->id == id)
                {
                    list.assign (id, key);
                    listBox.repaint();
                    return;
                }

                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Shortcut in Use",
                    key.getTextDescriptionWithIcons() + " is already \"" + other->name + "\". Use it for \""
                      + list.find (id)->name + "\" instead?", "Reassign", "Cancel", nullptr,
                    juce::ModalCallbackFunction::create ([this, id, key, sp = juce::Component::SafePointer<Content> (this)] (int r)
                    {
                        if (r == 1 && sp != nullptr) { list.assign (id, key); listBox.repaint(); }
                    }));
            };
        }
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ActionsWindow)
};
