#pragma once

#include <JuceHeader.h>
#include "pt/PTColours.h"

// Themes: the colours every panel draws from (PT:: in pt/PTColours.h), how
// its elements are drawn (buttons, faders, knobs, meters, clips, the font)
// and parts of the layout (track headers, the transport's place, the side
// lists, the mixer strips' order, the track buttons' order). The built-in
// ones are in the spirit of the DAW each is named after -- drawn here, not
// anyone's artwork. Users make their own in the Theme Editor (View > Theme >
// Theme Editor...): each is a .tonematic-theme file (XML) in
// %APPDATA%/Tonematic/Themes, to share, import and export. The choice is
// kept in %APPDATA%/Tonematic/theme.txt (read at startup, before any window
// is built).
namespace Themes
{
    struct Palette
    {
        juce::uint32 windowBg, panelBg, headerBg, recessedBg;
        juce::uint32 timelineBg, rulerBg, gridLine, barLine;
        juce::uint32 textPrimary, textSecondary, textDimmed;
        juce::uint32 counterBg, counterText;
        juce::uint32 buttonFace, buttonFaceLit, toolSelected;
        juce::uint32 recordLit, recordDim, soloLit, soloDim, muteLit, muteDim, monitorLit, monitorDim;
        juce::uint32 insertActive, insertBypassed, fxLit, clipOffline, selectionFill, loopRange;
        juce::uint32 markerColour, meterColour, tempoColour, chordColour, automationLine;
    };

    struct Elements
    {
        PT::ButtonLook buttons = PT::ButtonLook::flat;
        float cornerRadius = 2.0f;
        PT::FaderLook fader = PT::FaderLook::console;
        PT::KnobLook knobs = PT::KnobLook::console;
        PT::MeterLook meters = PT::MeterLook::led;
        PT::ClipLook clips = PT::ClipLook::pale;
        juce::String font;   // empty: the system's
        PT::KeyLook keys = PT::KeyLook::hardware;
    };

    struct Layout
    {
        bool compactHeaders = false, transportAtBottom = false, tracksListRight = false,
             mixerInsertsFirst = false, muteSoloFirst = false;
    };

    struct Theme
    {
        juce::String name, description;
        Palette palette {};
        Elements elements;
        Layout layout;
        juce::File file;   // a user theme's file; none for the built-in ones

        bool isBuiltIn() const   { return file == juce::File(); }
    };

    // The palette's colours by name: for theme files and the Theme Editor.
    struct ColourField { const char* id; const char* label; const char* group; juce::uint32 Palette::* member; };
    extern const ColourField colourFields[];
    extern const int numColourFields;

    // The choices for each element, as the Theme Editor and theme files name them.
    extern const juce::StringArray buttonLooks, faderLooks, knobLooks, meterLooks, clipLooks, keyLooks;

    const std::vector<Theme>& builtIns();
    const std::vector<Theme>& userThemes();
    void reloadUserThemes();                       // (re-reads the Themes folder)
    std::vector<Theme> all();                      // built-in first, then the user's
    const Theme* find (const juce::String& name);   // built-in or the user's; nullptr if neither

    juce::File getThemesFolder();
    juce::String fileExtension();                  // ".tonematic-theme"

    juce::ValueTree toValueTree (const Theme&);
    Theme fromValueTree (const juce::ValueTree&); // what's missing comes from the default theme
    bool writeToFile (const Theme&, const juce::File&);
    std::optional<Theme> readFromFile (const juce::File&);

    // Saves a user theme into the Themes folder (a new file when it has none
    // yet) and re-reads the folder; false if it couldn't be written.
    bool saveUserTheme (Theme&);
    bool deleteUserTheme (const Theme&);
    juce::String uniqueName (const juce::String& wanted);   // "Mine", "Mine 2"...

    juce::String& currentName();

    // Sets the palette, elements and layout (doesn't repaint anything -- see MainComponent::applyTheme).
    void apply (const Theme&);
    void apply (const juce::String& name);         // an unknown name: the default theme

    // The saved choice, applied -- at startup, before any window exists.
    void loadSaved();
    void save (const juce::String& name);
    juce::String defaultThemeName();
}
