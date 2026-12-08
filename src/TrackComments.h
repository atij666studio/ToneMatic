#pragma once

#include <JuceHeader.h>
#include "pt/PTColours.h"

namespace te = tracktion;

// PT's track Comments: a note per track ("SM57 on the grille", "comp 2 is
// the keeper"), kept in the session. Typed straight into the box on a tall
// track's header (Edit window) or at the bottom of its strip (Mix window,
// View > Mix Window Views > Comments); also Comments... on the track's menu.
namespace TrackComments
{
    inline const juce::Identifier property { "tonematicComments" };

    inline juce::String get (const te::Track& t)   { return t.state[property].toString(); }

    inline void set (te::Track& t, const juce::String& text)
    {
        if (text != get (t))
        {
            t.edit.getUndoManager().beginNewTransaction ("Track Comments");
            t.state.setProperty (property, text, &t.edit.getUndoManager());
        }
    }

    // A text box bound to a track's comments: saves when you press Return
    // (Shift+Return for a new line) or click away, and follows changes made
    // elsewhere (undo, the other window) while you're not typing in it.
    struct Box : public juce::TextEditor
    {
        explicit Box (te::Track& t) : track (t)
        {
            setTitle ("Comments");
            setMultiLine (true, true);
            setReturnKeyStartsNewLine (false);
            setScrollbarsShown (false);
            setFont (juce::FontOptions (11.5f));
            setTextToShowWhenEmpty ("Comments", PT::textDimmed);
            setColour (juce::TextEditor::backgroundColourId, PT::recessedBg.withAlpha (0.6f));
            setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
            setColour (juce::TextEditor::focusedOutlineColourId, PT::toolSelected);
            setColour (juce::TextEditor::textColourId, PT::textPrimary);
            setTooltip ("Comments -- type a note for this track (Return saves, Shift+Return for a new line)");
            setText (get (track), false);

            onReturnKey = [this] { commit(); giveAwayKeyboardFocus(); };
            onEscapeKey = [this] { setText (get (track), false); giveAwayKeyboardFocus(); };
            onFocusLost = [this] { commit(); };
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0))
            {
                insertTextAtCaret ("\n");
                return true;
            }

            return juce::TextEditor::keyPressed (k);
        }

        void commit()   { set (track, getText()); }

        // Call from the owner's refresh timer.
        void follow()
        {
            if (! hasKeyboardFocus (true) && getText() != get (track))
                setText (get (track), false);
        }

        te::Track& track;
    };

    inline void showDialog (te::Track& track)
    {
        auto* w = new juce::AlertWindow ("Comments: " + track.getName(), {}, juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("text", get (track));

        if (auto* ed = w->getTextEditor ("text"))
        {
            ed->setMultiLine (true, true);
            ed->setReturnKeyStartsNewLine (true);
            ed->setSize (360, 110);
        }

        w->addButton ("OK", 1);
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        te::Track::Ptr ptr (&track);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, ptr] (int r)
        {
            if (r == 1)
                set (*ptr, w->getTextEditorContents ("text").trim());
        }), true);
    }
}
