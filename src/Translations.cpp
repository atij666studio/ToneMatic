#include "Translations.h"
#include "BinaryData_Languages.h"

namespace Translations
{
const char* const otherTexts[] =
{
    // The Start window.
    "Start", "Pick up where you left off, or start something new.", "RECENT SESSIONS", "Open", "New Empty Session",
    "New from Template...", "New from Template (none yet)", "Open Session...", "Open Another DAW's Project...",
    "When ToneMatic starts:", "Show this Start window", "Open the last session", "Start a new empty session",
    "No sessions yet. Start a new one -- its first Save asks where it goes.",
    // Options > Language.
    "Language", "Some windows change language the next time they open; restart ToneMatic for all of them.",
    // JUCE's own message boxes.
    "OK", "Cancel", "Yes", "No",
    // Check for Updates.
    "Check for Updates", "You have the latest version", "Download", "Later", "Skip This Version",
};

juce::StringArray builtIn()
{
    return { juce::String::fromUTF8 (BinaryData_Languages::es_txt, BinaryData_Languages::es_txtSize),
             juce::String::fromUTF8 (BinaryData_Languages::id_txt, BinaryData_Languages::id_txtSize) };
}
}
