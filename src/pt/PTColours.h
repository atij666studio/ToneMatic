#pragma once

#include <JuceHeader.h>

// A colour palette modeled on Pro Tools 10.5's classic graphite look --
// not a pixel-exact clone, but close enough that the layout, colours and
// control conventions feel immediately familiar to an ex-Pro-Tools user.
// Grounded in real PT10 screenshots (Sound On Sound's March 2012 PT10
// review: dark charcoal chrome, near-black track lanes, pastel/lavender
// clip colouring with a darker overlay, a black LCD-style counter, amber
// solo / red-orange mute / red record) rather than guessed from memory.
namespace PT
{
    // (Not const: a theme (Themes.h) sets these at startup and on switching.)
    // Chrome / window background
    inline juce::Colour windowBg      { 0xff4a4a4a };
    inline juce::Colour panelBg       { 0xff3d3d3d };
    inline juce::Colour headerBg      { 0xff383838 };
    inline juce::Colour recessedBg    { 0xff2c2c2c };

    // A track's name field (Edit window header, mixer strip): dark, tinted with
    // the track's colour like its clips, so it doesn't outshine everything.
    inline juce::Colour nameFieldFor (juce::Colour trackColour)   { return recessedBg.interpolatedWith (trackColour, 0.3f); }

    // Track lane / timeline
    inline juce::Colour timelineBg    { 0xff14161f };
    inline juce::Colour rulerBg       { 0xff2f2f2f };
    inline juce::Colour gridLine      { 0xff23232b };
    inline juce::Colour barLine       { 0xff45454f };

    // Text
    inline juce::Colour textPrimary   { 0xffe8e8e8 };
    inline juce::Colour textSecondary { 0xffa8a8a8 };
    inline juce::Colour textDimmed    { 0xff707070 };

    // Counter / LCD (the big Bars|Beats readout)
    inline juce::Colour counterBg     { 0xff0a0a0c };
    inline juce::Colour counterText   { 0xffd8f0ea };

    // Buttons / controls
    inline juce::Colour buttonFace    { 0xff5a5a5a };
    inline juce::Colour buttonFaceLit { 0xff6a6a6a };
    inline juce::Colour toolSelected  { 0xff3b7fc4 };

    inline juce::Colour recordLit     { 0xffd0392b };
    inline juce::Colour recordDim     { 0xff5c3330 };
    inline juce::Colour soloLit       { 0xffe8c13b };
    inline juce::Colour soloDim       { 0xff5c5335 };
    inline juce::Colour muteLit       { 0xffd0663b };
    inline juce::Colour muteDim       { 0xff5c4535 };
    inline juce::Colour monitorLit    { 0xff5ba8d0 };
    inline juce::Colour monitorDim    { 0xff35505c };

    // Mix window insert slots: a filled, active insert reads as a raised
    // grey chip; a bypassed one turns blue, as in PT.
    inline juce::Colour insertActive   { 0xff6c6c74 };
    inline juce::Colour insertBypassed { 0xff3a5f96 };

    // A track header's FX button while the track has active inserts.
    inline juce::Colour fxLit          { 0xff4cc38a };

    // A clip whose audio file is missing ("offline" in PT terms).
    inline juce::Colour clipOffline    { 0xff6b2626 };

    //==============================================================================
    // A theme's elements (Themes.h): how things are drawn, not only their colours.
    enum class ButtonLook { flat, raised, glossy };
    enum class FaderLook  { console, rounded, minimal };   // a console cap, a rounded pill (Logic), a slim flat cap (Reaper)
    enum class KnobLook   { console, flat };               // a hardware knob, or a flat disc with a value arc
    enum class MeterLook  { led, smooth };                 // LED segments, or one smooth gradient bar
    enum class ClipLook   { pale, dark, solid };           // pale body (PT), dark body (SoundCraft), the track's colour (Logic, Cubase)
    enum class KeyLook    { hardware, themed };            // transport and toolbar keys: hardware keys, or the theme's buttons

    inline ButtonLook buttonLook = ButtonLook::flat;
    inline float cornerRadius = 2.0f;                      // buttons, fields, clips
    inline FaderLook faderLook = FaderLook::console;
    inline KnobLook knobLook = KnobLook::console;
    inline MeterLook meterLook = MeterLook::led;
    inline ClipLook clipLook = ClipLook::pale;
    inline KeyLook keyLook = KeyLook::hardware;
    inline juce::String fontName;                          // the theme's font; empty: the system's

    // ...and its layout.
    inline bool compactHeaders = false;      // SoundCraft-style track headers and mixer strips: narrower, name fields in the track's colour
    inline bool transportAtBottom = false;   // the transport under the tracks (Reaper, Cubase) rather than beside the tools
    inline bool tracksListRight = false;     // the Tracks list on the right and the Clips list on the left
    inline bool mixerInsertsFirst = false;   // mixer strips: inserts at the top, then I/O (Pro Tools), rather than I/O first
    inline bool muteSoloFirst = false;       // track buttons M S R I (Logic, Cubase) rather than R I S M

    // Record, input, solo and mute buttons in the layout's order.
    template <typename Button>
    std::array<Button*, 4> inTrackButtonOrder (Button* record, Button* input, Button* solo, Button* mute)
    {
        if (muteSoloFirst)
            return { mute, solo, record, input };

        return { record, input, solo, mute };
    }


    struct ClipColours { juce::Colour body, bar, wave; };

    // SoundCraft's recipe (crates/ui-egui/src/theme.rs clip_colors, MIT): the bar
    // at 90% of the colour, the body at 34% (70% when selected), the waveform a
    // 35% tint toward white (near black when selected).
    inline ClipColours darkClipColours (juce::Colour c, bool selected)
    {
        auto shade = [c] (float k) { return juce::Colour::fromFloatRGBA (c.getFloatRed() * k, c.getFloatGreen() * k, c.getFloatBlue() * k, 1.0f); };
        return { shade (selected ? 0.7f : 0.34f), shade (0.9f), selected ? juce::Colour (0xff101012) : c.interpolatedWith (juce::Colours::white, 0.35f) };
    }

    // A clip's body, name bar and waveform in the theme's clip look (the
    // pale look draws no bar).
    inline bool clipHasNameBar()   { return clipLook != ClipLook::pale; }

    inline ClipColours clipColoursFor (juce::Colour trackColour, bool selected)
    {
        switch (clipLook)
        {
            case ClipLook::dark:
                return darkClipColours (trackColour, selected);

            case ClipLook::solid:   // the track's colour itself, a darker bar, a dark waveform
                return { selected ? trackColour.brighter (0.3f) : trackColour.withMultipliedBrightness (0.92f),
                         trackColour.darker (0.45f), juce::Colour (0xff101012).withAlpha (0.78f) };

            case ClipLook::pale:
            default:
                return { trackColour.interpolatedWith (juce::Colours::white, 0.55f), trackColour, trackColour.darker (0.7f) };
        }
    }

    // The Select tool's time-selection band over the track lanes.
    inline juce::Colour selectionFill  { 0x335b8fd6 };

    // The loop range band on the ruler while Loop Playback is on.
    inline juce::Colour loopRange      { 0xff5bb85b };

    // Marker (Memory Location) flags on the ruler.
    inline juce::Colour markerColour   { 0xffe89a3c };
    inline juce::Colour meterColour    { 0xff8fb8e0 }; // Meter ruler changes
    inline juce::Colour tempoColour    { 0xffd8c060 }; // Tempo ruler changes
    inline juce::Colour chordColour    { 0xffb07fd0 }; // Chords ruler

    // Volume automation line and breakpoints.
    inline juce::Colour automationLine { 0xff4fd6a8 };

    // Track colour palette, cycled via a stable per-track seed (a track's
    // own EditItemID -- see AtijEngine::trackColourSeed) rather than its
    // position in the list, so a track's colour doesn't shift when an
    // earlier track is deleted. Used for the header colour strip and to
    // tint that track's clips, the same idea as PT's per-track colour
    // coding (visible as the rainbow of thin strips down the track list
    // in the reference screenshots).
    inline juce::Colour getTrackColour (uint64_t colourSeed)
    {
        static const juce::Colour palette[] = {
            juce::Colour (0xff5b8fd6), // blue
            juce::Colour (0xff6fb37a), // green
            juce::Colour (0xffb08fd6), // purple / lavender
            juce::Colour (0xffd6a05b), // orange
            juce::Colour (0xffb0b05b), // olive
            juce::Colour (0xffd66f9e), // pink
            juce::Colour (0xff5bc0c0), // cyan
            juce::Colour (0xffd66f5b), // red-orange
        };

        return palette[colourSeed % (sizeof (palette) / sizeof (palette[0]))];
    }

    // A colour the user picked for the track (stored on the Tracktion track;
    // transparent = none) wins over the automatic palette colour.
    inline juce::Colour trackColourFor (juce::Colour chosen, uint64_t colourSeed)
    {
        return chosen.getAlpha() > 0 ? chosen : getTrackColour (colourSeed);
    }

    // The colours offered in a track's right-click menu.
    inline const juce::Colour pickableTrackColours[] =
    {
        juce::Colour (0xff5b8fd6), juce::Colour (0xff6fb37a), juce::Colour (0xffb08fd6), juce::Colour (0xffd6a05b),
        juce::Colour (0xffb0b05b), juce::Colour (0xffd66f9e), juce::Colour (0xff5bc0c0), juce::Colour (0xffd66f5b),
        juce::Colour (0xff8a8a8a), juce::Colour (0xffd6d65b),
    };

    inline const char* const pickableTrackColourNames[] =
    {
        "Blue", "Green", "Lavender", "Orange", "Olive", "Pink", "Cyan", "Red", "Grey", "Yellow",
    };
}
