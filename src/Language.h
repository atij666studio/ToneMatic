#pragma once

#include <JuceHeader.h>

// Options > Language: the menus, the Start window and the everyday buttons
// in another language. Built in: English, Español, Bahasa Indonesia; more
// are text files in %APPDATA%/Tonematic/Languages (JUCE's translation
// format -- a "language:" line, then "English" = "Translated" lines; start
// one from `ToneMatic --write-translation-template <file>`, which lists
// every menu text; tools/ui-strings.py lists the button, label and tooltip
// texts a language file still lacks). Unknown texts stay in English. The choice is kept in
// %APPDATA%/Tonematic/language.txt (read at startup, before any window).
namespace Language
{
    juce::StringArray available();          // "English" first
    juce::String current();
    void apply (const juce::String& name);  // an unknown name: English
    void loadSaved();
    void save (const juce::String& name);
    juce::File getFolder();

    // A text in the current language: exact; else "<text>..." or "<text> (<detail>)" with the text translated.
    juce::String translate (const juce::String&);

    // translate(), remembered: for text drawn on screen (buttons, labels, list
    // items, tooltips -- PTLookAndFeel), which asks again at every repaint.
    // Message thread only.
    const juce::String& display (const juce::String&);

    void translateMenu (juce::PopupMenu&);  // every item and submenu, in place

    // Every text in these menus, once each (for a translation template).
    void collectTexts (const juce::PopupMenu&, juce::StringArray& into);
}
