#pragma once

#include <JuceHeader.h>
#include <atomic>

// ToneMatic's mark: three faders rising in a line -- a mix coming together.
// Drawn in code so it's sharp at every size; the app icon PNG
// (resources/tonematic_icon.png) is written from it with
// `ToneMatic --write-icon <png>`.
//
// The splash screen (Branding.cpp) is a signal coming alive while ToneMatic
// starts: a flat line that gains harmonics, glow and travelling sparks as
// startup gets further, the faders rising and the name lighting letter by
// letter. It's drawn on its own thread into its own window, so it keeps
// moving while startup holds the message thread.
namespace Branding
{
    inline const juce::Colour amber { 0xfff2a33a }, capColour { 0xfff4efe6 }, slotColour { 0xff08090b };

    // ToneMatic's motto: on the splash screen and in About.
    inline const char* const tagline = "Where tone becomes music.";
    inline const char* const maker = "ATIJ 666 Studio";

    // progress 0..1: 0 = all faders down, 1 = the logo as it stands.
    inline void drawLogo (juce::Graphics& g, juce::Rectangle<float> area, float progress = 1.0f)
    {
        const float s = juce::jmin (area.getWidth(), area.getHeight()) / 128.0f;
        const auto o = area.withSizeKeepingCentre (128.0f * s, 128.0f * s).getTopLeft();
        auto P = [&] (float x, float y) { return o + juce::Point<float> (x * s, y * s); };
        auto R = [&] (float x, float y, float w, float h) { return juce::Rectangle<float> (o.x + x * s, o.y + y * s, w * s, h * s); };

        // Tile.
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2a2d33), P (0, 0), juce::Colour (0xff121418), P (0, 128), false));
        g.fillRoundedRectangle (R (0, 0, 128, 128), 28.0f * s);

        // Slots.
        g.setColour (slotColour);
        for (float x : { 31.0f, 60.0f, 89.0f })
            g.fillRoundedRectangle (R (x, 24, 8, 80), 4.0f * s);

        // Caps, each rising in turn.
        const float finalTop[] = { 76.0f, 54.0f, 30.0f };
        float capTop[3];

        for (int i = 0; i < 3; ++i)
        {
            const float t = juce::jlimit (0.0f, 1.0f, progress * 3.0f - (float) i);
            const float eased = 1.0f - (1.0f - t) * (1.0f - t);
            capTop[i] = juce::jmap (eased, 88.0f, finalTop[i]);
        }

        juce::Path line;
        line.startNewSubPath (P (35, capTop[0] + 8));
        line.lineTo (P (64, capTop[1] + 8));
        line.lineTo (P (93, capTop[2] + 8));
        g.setColour (amber);
        g.strokePath (line, juce::PathStrokeType (5.0f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour (capColour);
        for (int i = 0; i < 3; ++i)
            g.fillRoundedRectangle (R (23.0f + 29.0f * (float) i, capTop[i], 24, 16), 4.0f * s);
    }

    inline juce::Image makeIcon (int size)
    {
        juce::Image image (juce::Image::ARGB, size, size, true);
        juce::Graphics g (image);
        drawLogo (g, image.getBounds().toFloat());
        return image;
    }

    inline bool writeIcon (const juce::File& png, int size = 1024)
    {
        png.deleteFile();
        juce::FileOutputStream out (png);
        return out.openedOk() && juce::PNGImageFormat().writeImageToStream (makeIcon (size), out);
    }

    // The signal: a waveform across `area` that grows from a near-flat line (progress 0) into a full,
    // glowing tone (1); the part already "played" (left of progress) glows amber, sparks run along it.
    void drawSignal (juce::Graphics&, juce::Rectangle<float> area, float progress, double seconds);

    // One frame of the splash screen (logical size splashWidth x splashHeight, with a margin for its shadow).
    constexpr int splashWidth = 640, splashHeight = 340;
    void drawSplash (juce::Graphics&, float progress, double seconds, const juce::String& status, const juce::String& version);

    //==============================================================================
    // Shown while ToneMatic starts. step() says what's loading (and moves the progress on);
    // finish() completes it and fades it out. Safe to delete at any time.
    class Splash
    {
    public:
        Splash();
        ~Splash();

        void step (const juce::String& what);
        void finish();

        // Frames for checking the design (--write-splash): progress and time given.
        static juce::Image renderFrame (float progress, double seconds, const juce::String& status);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    // Help > About ToneMatic (and a picture of it, for --write-splash).
    void showAbout (const juce::String& settingsFolder);
    juce::Image renderAbout (const juce::String& settingsFolder);
}
