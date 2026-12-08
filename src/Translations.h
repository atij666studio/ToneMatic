#pragma once

#include <JuceHeader.h>

// The built-in languages (Language.h; resources/languages), in JUCE's
// translation format, and the texts outside the menus that are translated
// (for the template).
namespace Translations
{
    juce::StringArray builtIn();
    extern const char* const otherTexts[25];
}
