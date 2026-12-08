#pragma once

#include <JuceHeader.h>

// Puts the caret in an AlertWindow's text field with its text selected, so
// typing replaces it straight away -- JUCE doesn't focus it by itself, and
// without this the first keystrokes typed into a Rename/Spot/Repeat dialog
// went nowhere. Call right after enterModalState().
inline void focusAlertTextField (juce::AlertWindow& window, const juce::String& fieldName)
{
    if (auto* editor = window.getTextEditor (fieldName))
    {
        editor->grabKeyboardFocus();
        editor->selectAll();
    }
}
