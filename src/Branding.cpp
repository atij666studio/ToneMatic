#include "Branding.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace Branding
{
//==============================================================================
void drawSignal (juce::Graphics& g, juce::Rectangle<float> area, float progress, double seconds)
{
    const float mid = area.getCentreY(), w = area.getWidth();
    const int points = juce::jmax (2, (int) w / 2);

    // Harmonics come in with the progress (1 at the start, up to 7); each with its own drift.
    const float harmonics = 1.0f + progress * 6.0f;
    const float amplitude = area.getHeight() * 0.5f * (0.15f + 1.1f * std::sqrt (progress));
    auto valueAt = [&] (float x01)
    {
        double v = 0.0, norm = 0.0;

        for (int k = 1; k <= 7; ++k)
        {
            const double weight = juce::jlimit (0.0, 1.0, (double) harmonics - (k - 1));

            if (weight <= 0.0)
                break;

            const double a = weight / k;
            v += a * std::sin (juce::MathConstants<double>::twoPi * (x01 * (1.6 + 0.35 * k) * k * 0.55) - seconds * (2.2 + 0.9 * k) + k * 1.7);
            norm += a;
        }

        // A breath under it all, and the ends tapering to nothing.
        v = v / juce::jmax (1.0, norm) * (0.85 + 0.15 * std::sin (seconds * 1.3));
        const float taper = std::pow (juce::jmax (0.0f, std::sin (juce::MathConstants<float>::pi * x01)), 0.8f);   // (sin (pi) is a hair below 0)
        return mid - (float) v * amplitude * taper;
    };

    juce::Path played, ahead;
    const float split = area.getX() + w * juce::jlimit (0.0f, 1.0f, progress);
    bool playedStarted = false, aheadStarted = false;

    for (int i = 0; i <= points; ++i)
    {
        const float x01 = (float) i / (float) points, x = area.getX() + x01 * w, y = valueAt (x01);
        const bool isPlayed = x <= split;
        auto& path = isPlayed ? played : ahead;
        auto& started = isPlayed ? playedStarted : aheadStarted;

        if (! started)
            path.startNewSubPath (x, y);
        else
            path.lineTo (x, y);

        started = true;

        // (The two halves meet: the line ahead starts where the played one ends.)
        if (isPlayed && ! aheadStarted && area.getX() + (float) (i + 1) / (float) points * w > split)
        {
            ahead.startNewSubPath (x, y);
            aheadStarted = true;
        }
    }

    // Ahead: a faint grey line. Played: amber, with a glow under it.
    g.setColour (juce::Colour (0xff5d5a54).withAlpha (0.55f));
    g.strokePath (ahead, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    for (auto [width, alpha] : { std::pair<float, float> { 12.0f, 0.06f }, { 7.0f, 0.12f }, { 3.5f, 0.3f } })
    {
        g.setColour (amber.withAlpha (alpha));
        g.strokePath (played, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    g.setColour (amber.brighter (0.35f));
    g.strokePath (played, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Sparks: bright points running along the played part.
    for (int i = 0; i < 4; ++i)
    {
        const float x01 = (float) std::fmod (seconds * (0.16 + 0.05 * i) + i * 0.29, 1.0);
        const float x = area.getX() + x01 * w;

        if (x > split)
            continue;

        const juce::Point<float> p (x, valueAt (x01));
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.9f), p, amber.withAlpha (0.0f), p.translated (9.0f, 0.0f), true));
        g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (p));
    }

    // The head: where the signal is now.
    if (progress > 0.0f && progress < 0.999f)
    {
        const juce::Point<float> head (split, valueAt (juce::jlimit (0.0f, 1.0f, progress)));
        const float pulse = 0.6f + 0.4f * (float) std::sin (seconds * 7.0);
        g.setGradientFill (juce::ColourGradient (amber.withAlpha (0.8f * pulse), head, amber.withAlpha (0.0f), head.translated (16.0f, 0.0f), true));
        g.fillEllipse (juce::Rectangle<float> (32.0f, 32.0f).withCentre (head));
        g.setColour (juce::Colours::white);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (head));
    }
}

void drawSplash (juce::Graphics& g, float progress, double seconds, const juce::String& status, const juce::String& version)
{
    const float margin = 20.0f;
    const auto card = juce::Rectangle<float> ((float) splashWidth, (float) splashHeight).reduced (margin);

    // The shadow, then the card: dark, warm at the logo's side.
    for (int i = 0; i < 10; ++i)
    {
        g.setColour (juce::Colours::black.withAlpha (0.05f));
        g.fillRoundedRectangle (card.expanded ((float) (10 - i) * 1.6f).translated (0.0f, 4.0f), 18.0f + (float) (10 - i));
    }

    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2c2216), card.getX() + card.getWidth() * 0.22f, card.getY() + card.getHeight() * 0.38f,
                                             juce::Colour (0xff0c0d0f), card.getRight(), card.getBottom(), true));
    g.fillRoundedRectangle (card, 16.0f);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawRoundedRectangle (card.reduced (0.5f), 16.0f, 1.0f);

    // The mark, its faders rising with the progress.
    const float eased = 1.0f - std::pow (1.0f - juce::jlimit (0.0f, 1.0f, progress), 2.0f);
    drawLogo (g, juce::Rectangle<float> (card.getX() + 34.0f, card.getY() + 34.0f, 132.0f, 132.0f), eased);

    // TONEMATIC, letter by letter (each fades and settles in turn).
    const juce::String name ("TONEMATIC");
    const auto titleFont = juce::Font (juce::FontOptions (42.0f, juce::Font::bold)).withExtraKerningFactor (0.16f);
    float x = card.getX() + 196.0f;
    const float baseY = card.getY() + 64.0f;

    for (int i = 0; i < name.length(); ++i)
    {
        const auto letter = name.substring (i, i + 1);
        const float t = juce::jlimit (0.0f, 1.0f, (float) (seconds * 3.2 - i * 0.16));
        const float settle = 1.0f - (1.0f - t) * (1.0f - t);
        g.setFont (titleFont);
        g.setColour (juce::Colour (0xffeeebe4).withAlpha (settle));
        const float advance = juce::GlyphArrangement::getStringWidth (titleFont, letter) + titleFont.getHeight() * 0.16f;
        g.drawText (letter, juce::Rectangle<float> (x, baseY + (1.0f - settle) * 14.0f, advance + 10.0f, 50.0f), juce::Justification::centredLeft, false);
        x += advance;
    }

    // The motto, once the name is there.
    const float mottoIn = juce::jlimit (0.0f, 1.0f, (float) (seconds - 0.9) * 2.0f);
    g.setColour (amber.withAlpha (0.9f * mottoIn));
    g.setFont (juce::Font (juce::FontOptions ("Georgia", 17.0f, juce::Font::italic)));
    g.drawText (tagline, juce::Rectangle<float> (card.getX() + 198.0f, baseY + 54.0f, card.getWidth() - 220.0f, 24.0f), juce::Justification::centredLeft, true);

    // The signal along the bottom.
    drawSignal (g, juce::Rectangle<float> (card.getX() + 30.0f, card.getBottom() - 112.0f, card.getWidth() - 60.0f, 66.0f), progress, seconds);

    // What's loading, and the version.
    auto bottom = card.reduced (30.0f, 0.0f).removeFromBottom (36.0f).withTrimmedBottom (12.0f);
    g.setFont (juce::FontOptions (12.5f));
    g.setColour (juce::Colour (0xff8d8a83));
    g.drawText (version.isNotEmpty() ? "v" + version : juce::String(), bottom, juce::Justification::centredRight, false);
    g.setColour (amber.withAlpha (0.85f));
    g.drawText (status, bottom.withTrimmedRight (60.0f), juce::Justification::centredLeft, true);
}

//==============================================================================
// The splash's own thread and window: a layered (per-pixel alpha) window it repaints at 60 fps,
// whatever the message thread is doing.
struct Splash::Impl : public juce::Thread
{
    Impl() : juce::Thread ("ToneMatic splash")
    {
        version = juce::JUCEApplication::getInstance() != nullptr ? juce::JUCEApplication::getInstance()->getApplicationVersion() : juce::String();
        startThread (juce::Thread::Priority::high);
    }

    ~Impl() override   { stopThread (1500); }

    void setStatus (const juce::String& s)
    {
        const juce::ScopedLock sl (lock);
        status = s;
    }

    juce::String getStatus()
    {
        const juce::ScopedLock sl (lock);
        return status;
    }

    std::atomic<float> target { 0.0f };
    std::atomic<bool> finishing { false }, finished { false };
    int steps = 0;

private:
    juce::CriticalSection lock;
    juce::String status { "Starting..." }, version;

    void run() override
    {
       #if JUCE_WINDOWS
        const auto instance = GetModuleHandleW (nullptr);
        WNDCLASSEXW wc {};
        wc.cbSize = sizeof (wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = instance;
        wc.lpszClassName = L"TonematicSplash";
        RegisterClassExW (&wc);

        const UINT dpi = juce::jmax (96u, (UINT) GetDpiForSystem());
        const float scale = (float) dpi / 96.0f;
        const int w = juce::roundToInt (splashWidth * scale), h = juce::roundToInt (splashHeight * scale);
        RECT work {};
        SystemParametersInfoW (SPI_GETWORKAREA, 0, &work, 0);
        const int x = work.left + (work.right - work.left - w) / 2, y = work.top + (work.bottom - work.top - h) / 2;

        HWND hwnd = CreateWindowExW (WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"TonematicSplash", L"ToneMatic",
                                     WS_POPUP, x, y, w, h, nullptr, nullptr, instance, nullptr);

        if (hwnd == nullptr)
            return;

        BITMAPINFO bi {};
        bi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;   // (top-down)
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC screen = GetDC (nullptr);
        HDC memory = CreateCompatibleDC (screen);
        HBITMAP dib = CreateDIBSection (screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        auto* old = SelectObject (memory, dib);

        juce::Image frame (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        const auto start = juce::Time::getMillisecondCounterHiRes();
        float shown = 0.0f, alpha = 0.0f;
        double fadeStart = -1.0;
        bool visible = false;

        while (! threadShouldExit())
        {
            const double now = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;

            // The shown progress glides toward the target; finishing runs it to the end, then fades out.
            const float goal = finishing ? 1.0f : target.load();
            shown += (goal - shown) * (finishing ? 0.14f : 0.06f);

            if (finishing && shown > 0.985f && fadeStart < 0.0)
                fadeStart = now;

            alpha = fadeStart < 0.0 ? juce::jmin (1.0f, alpha + 0.12f) : 1.0f - (float) juce::jlimit (0.0, 1.0, (now - fadeStart) / 0.35);

            frame.clear (frame.getBounds());
            {
                juce::Graphics g (frame);
                g.addTransform (juce::AffineTransform::scale (scale));
                drawSplash (g, shown, now, getStatus(), version);
            }

            {
                const juce::Image::BitmapData data (frame, juce::Image::BitmapData::readOnly);

                for (int row = 0; row < h; ++row)
                    std::memcpy (static_cast<juce::uint8*> (bits) + (size_t) row * (size_t) w * 4, data.getLinePointer (row), (size_t) w * 4);
            }

            POINT dest { x, y }, origin { 0, 0 };
            SIZE size { w, h };
            BLENDFUNCTION blend { AC_SRC_OVER, 0, (BYTE) juce::jlimit (0, 255, juce::roundToInt (alpha * 255.0f)), AC_SRC_ALPHA };
            UpdateLayeredWindow (hwnd, screen, &dest, &size, memory, &origin, 0, &blend, ULW_ALPHA);

            if (! visible)
            {
                ShowWindow (hwnd, SW_SHOWNOACTIVATE);
                visible = true;
            }

            MSG msg;
            while (PeekMessageW (&msg, hwnd, 0, 0, PM_REMOVE))
                DispatchMessageW (&msg);

            if (fadeStart >= 0.0 && alpha <= 0.0f)
                break;

            wait (15);
        }

        SelectObject (memory, old);
        DeleteObject (dib);
        DeleteDC (memory);
        ReleaseDC (nullptr, screen);
        DestroyWindow (hwnd);
       #endif
        finished = true;
    }
};

Splash::Splash() : impl (std::make_unique<Impl>()) {}

Splash::~Splash()
{
    // Let it finish its fade if it's nearly there; never hold things up for long.
    impl->finishing = true;

    for (int i = 0; i < 80 && ! impl->finished; ++i)
        juce::Thread::sleep (10);
}

void Splash::step (const juce::String& what)
{
    ++impl->steps;
    impl->target = 1.0f - std::exp (-(float) impl->steps / 4.0f);
    impl->setStatus (what);
}

void Splash::finish()
{
    impl->setStatus ("Ready");
    impl->finishing = true;
}

juce::Image Splash::renderFrame (float progress, double seconds, const juce::String& status)
{
    juce::Image frame (juce::Image::ARGB, splashWidth, splashHeight, true, juce::SoftwareImageType());
    juce::Graphics g (frame);
    drawSplash (g, progress, seconds, status, juce::JUCEApplication::getInstance() != nullptr ? juce::JUCEApplication::getInstance()->getApplicationVersion() : juce::String());
    return frame;
}

//==============================================================================
namespace
{
    // Help > About: the mark, the name and motto over the living signal, what ToneMatic is built
    // with, the version and where its settings are.
    class About : public juce::Component, private juce::Timer
    {
    public:
        explicit About (const juce::String& settings) : settingsFolder (settings)
        {
            for (auto* b : { &guideButton, &licencesButton, &settingsButton })
                addAndMakeVisible (b);

            guideButton.onClick = []
            {
                auto guide = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("User Guide.html");
                guide.startAsProcess();
            };
            licencesButton.onClick = []
            {
                auto licences = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("Licences");

                if (licences.isDirectory())
                    licences.startAsProcess();
                else
                    juce::URL ("https://www.gnu.org/licenses/gpl-3.0.html").launchInDefaultBrowser();
            };
            settingsButton.onClick = [this] { juce::File (settingsFolder).startAsProcess(); };
            setSize (620, 470);
            startTimerHz (60);
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2c2216), r.getWidth() * 0.2f, 90.0f, juce::Colour (0xff0c0d0f), r.getRight(), r.getBottom(), true));
            g.fillAll();

            const double seconds = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
            drawLogo (g, { 30.0f, 28.0f, 112.0f, 112.0f });

            g.setColour (juce::Colour (0xffeeebe4));
            g.setFont (juce::Font (juce::FontOptions (38.0f, juce::Font::bold)).withExtraKerningFactor (0.16f));
            g.drawText ("TONEMATIC", juce::Rectangle<float> (164.0f, 40.0f, 430.0f, 46.0f), juce::Justification::centredLeft, false);
            g.setColour (amber);
            g.setFont (juce::Font (juce::FontOptions ("Georgia", 17.0f, juce::Font::italic)));
            g.drawText (tagline, juce::Rectangle<float> (166.0f, 88.0f, 430.0f, 24.0f), juce::Justification::centredLeft, false);
            g.setColour (juce::Colour (0xff8d8a83));
            g.setFont (juce::FontOptions (13.0f));
            const auto version = juce::JUCEApplication::getInstance() != nullptr ? juce::JUCEApplication::getInstance()->getApplicationVersion() : juce::String();
            g.drawText ("Version " + version + "   |   " + juce::String (maker), juce::Rectangle<float> (166.0f, 114.0f, 430.0f, 20.0f), juce::Justification::centredLeft, false);

            drawSignal (g, { 30.0f, 152.0f, r.getWidth() - 60.0f, 60.0f }, 1.0f, seconds);

            g.setColour (juce::Colour (0xffc9c5bc));
            g.setFont (juce::FontOptions (13.0f));
            g.drawFittedText ("A complete studio for recording, editing, mixing and mastering -- free.\n\n"
                              "Built with Tracktion Engine and JUCE, Ableton Link, Lua, whisper.cpp and ONNX Runtime. "
                              "Comes with plugins from Airwindows, Chowdhury DSP, Dexed, Dragonfly Reverb, "
                              "IEM, LSP, Surge XT, x42 and ZAM, and the GeneralUser GS sound set -- each under its own open-source licence "
                              "(the Licences folder).\n\n"
                              "ToneMatic is free software under the GNU Affero General Public License v3; its source code is at "
                              "github.com/atij666studio/Tonematic.",
                              juce::Rectangle<int> (30, 228, getWidth() - 60, 160), juce::Justification::topLeft, 12, 1.0f);

            g.setColour (juce::Colour (0xff6f6c66));
            g.setFont (juce::FontOptions (11.5f));
            g.drawText ("Settings: " + settingsFolder, juce::Rectangle<int> (30, getHeight() - 76, getWidth() - 60, 18), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto row = getLocalBounds().removeFromBottom (52).reduced (30, 12);
            guideButton.setBounds (row.removeFromLeft (120));
            row.removeFromLeft (8);
            licencesButton.setBounds (row.removeFromLeft (100));
            row.removeFromLeft (8);
            settingsButton.setBounds (row.removeFromLeft (130));
        }

    private:
        juce::String settingsFolder;
        juce::TextButton guideButton { "User Guide" }, licencesButton { "Licences" }, settingsButton { "Settings Folder" };
        const double start = juce::Time::getMillisecondCounterHiRes();

        void timerCallback() override   { repaint (0, 140, getWidth(), 90); }
    };
}

juce::Image renderAbout (const juce::String& settingsFolder)
{
    About about (settingsFolder);
    return about.createComponentSnapshot (about.getLocalBounds());
}

void showAbout (const juce::String& settingsFolder)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new About (settingsFolder));
    o.dialogTitle = "About ToneMatic";
    o.dialogBackgroundColour = juce::Colour (0xff0c0d0f);
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}
}
