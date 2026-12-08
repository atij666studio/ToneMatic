#pragma once

#include <JuceHeader.h>
#include "../pt/PTColours.h"

// ToneMatic's hardware look for plugin windows -- every built-in effect
// (Airwindows included). Each plugin is drawn as its own piece of outboard
// gear: a panel finish (charcoal, brushed aluminium, cream enamel,
// hammertone, anodised black, oxblood, olive, powder blue, pedal orange,
// blue-grey), a knob type (console knobs with coloured caps, chicken-heads,
// machined aluminium, black ribbed knobs on a metal skirt), printed legends
// in the panel's ink, maybe wooden end cheeks -- picked from its category
// and name (Look / lookFor), so the same plugin always looks the same and
// neighbours in a category differ. SSL / Harrison / vintage outboard are
// the inspiration; no maker's artwork is copied.
namespace HardwareStyle
{
    // A console knob's cap colour says what it does, as on a console --
    // highs / frequency red, mids green, lows blue, levels and drive cream --
    // taken from the slider's name; anything else wears the plugin's accent.
    inline juce::Colour capColourFor (const juce::String& knobName, juce::Colour accent)
    {
        const auto n = knobName.toLowerCase();
        auto has = [&n] (std::initializer_list<const char*> words)
        {
            for (auto* w : words)
                if (n.contains (w))
                    return true;

            return false;
        };

        if (has ({ "treble", "high", "air", "presence", "hf", "bright" }))            return juce::Colour (0xffc8323a);
        if (has ({ "mid" }))                                                        return juce::Colour (0xff2f9a50);
        if (has ({ "bass", "low", "lf", "sub", "body" }))                             return juce::Colour (0xff3a6fc4);
        if (has ({ "freq", "cutoff", "tone" }))                                     return juce::Colour (0xffb8424a);
        if (has ({ "gain", "drive", "input", "output", "level", "volume", "trim", "dry", "wet", "mix" }))
            return juce::Colour (0xffd9d2bd);

        return accent;
    }

    //==============================================================================
    // What a plugin's box looks like.
    struct Look
    {
        enum class Finish { charcoal, brushed, cream, hammertone, anodised, oxblood, olive, powderBlue, pedalOrange, blueGrey };
        enum class Knob   { console, chickenHead, machined, ribbed };

        Finish finish = Finish::charcoal;
        Knob knob = Knob::console;
        juce::Colour top { 0xff3a3d42 }, bottom { 0xff27292d };   // the panel's shade
        juce::Colour ink { 0xffe8e6df };                          // printed legends
        bool woodCheeks = false;
        bool creamKnobs = false;                                  // chicken-heads in cream, not black

        bool isLight() const   { return top.getPerceivedBrightness() > 0.55f; }
    };

    inline Look makeLook (Look::Finish f, Look::Knob k, bool wood = false)
    {
        Look l;
        l.finish = f;
        l.knob = k;
        l.woodCheeks = wood;

        switch (f)
        {
            case Look::Finish::charcoal:    l.top = juce::Colour (0xff3a3d42); l.bottom = juce::Colour (0xff27292d); l.ink = juce::Colour (0xffe8e6df); break;
            case Look::Finish::brushed:     l.top = juce::Colour (0xffcfd2d6); l.bottom = juce::Colour (0xffa8acb1); l.ink = juce::Colour (0xff1c1e21); break;
            case Look::Finish::cream:       l.top = juce::Colour (0xffe9dfc6); l.bottom = juce::Colour (0xffd2c5a5); l.ink = juce::Colour (0xff2b2420); break;
            case Look::Finish::hammertone:  l.top = juce::Colour (0xff557463); l.bottom = juce::Colour (0xff3f5949); l.ink = juce::Colour (0xfff1ede0); break;
            case Look::Finish::anodised:    l.top = juce::Colour (0xff1e1f22); l.bottom = juce::Colour (0xff121315); l.ink = juce::Colour (0xffdedede); break;
            case Look::Finish::oxblood:     l.top = juce::Colour (0xff722629); l.bottom = juce::Colour (0xff561b1e); l.ink = juce::Colour (0xfff4eadb); break;
            case Look::Finish::olive:       l.top = juce::Colour (0xff6e6d48); l.bottom = juce::Colour (0xff57563a); l.ink = juce::Colour (0xfff2ebd3); break;
            case Look::Finish::powderBlue:  l.top = juce::Colour (0xff86abc6); l.bottom = juce::Colour (0xff6c92ae); l.ink = juce::Colour (0xff152029); break;
            case Look::Finish::pedalOrange: l.top = juce::Colour (0xffdc7a2e); l.bottom = juce::Colour (0xffbd6222); l.ink = juce::Colour (0xff1c140f); break;
            case Look::Finish::blueGrey:    l.top = juce::Colour (0xff5f7183); l.bottom = juce::Colour (0xff4a5b6b); l.ink = juce::Colour (0xfff2f2ee); break;
        }

        l.creamKnobs = (f == Look::Finish::anodised || f == Look::Finish::oxblood) && k == Look::Knob::chickenHead;
        return l;
    }

    inline const Look& defaultLook()
    {
        static const Look look;
        return look;
    }

    // The plugin's box, from its category (the family of finishes and knobs
    // that suit it) and its name (which of them) -- stable per plugin.
    inline Look lookFor (const juce::String& name, const juce::String& category)
    {
        using F = Look::Finish;
        using K = Look::Knob;
        struct Option { F finish; K knob; bool wood; };

        const auto n = name.toLowerCase();
        const auto c = (category + " " + name).toLowerCase();
        auto any = [&c] (std::initializer_list<const char*> words)
        {
            for (auto* w : words)
                if (c.contains (w))
                    return true;

            return false;
        };

        // A few that have an obvious box of their own.
        if (n == "chorus")       return makeLook (F::powderBlue, K::machined);
        if (n == "phaser")       return makeLook (F::pedalOrange, K::ribbed);
        if (n == "compressor")   return makeLook (F::anodised, K::machined);
        if (n == "reverb")       return makeLook (F::cream, K::chickenHead);
        if (n == "delay")        return makeLook (F::hammertone, K::ribbed);
        if (n.contains ("equaliser") || n.contains ("equalizer"))   return makeLook (F::blueGrey, K::console);

        std::vector<Option> options;

        if (any ({ "mastering", "limit" }))                   options = { { F::brushed, K::machined, false }, { F::anodised, K::machined, false }, { F::brushed, K::ribbed, false } };
        else if (any ({ "eq", "filter", "tone" }))            options = { { F::blueGrey, K::console, false }, { F::charcoal, K::console, false }, { F::brushed, K::ribbed, false }, { F::cream, K::console, false } };
        else if (any ({ "dynamic", "comp", "gate" }))         options = { { F::anodised, K::machined, false }, { F::charcoal, K::ribbed, false }, { F::brushed, K::ribbed, false }, { F::blueGrey, K::machined, false } };
        else if (any ({ "reverb", "ambien", "space" }))       options = { { F::cream, K::chickenHead, false }, { F::powderBlue, K::ribbed, false }, { F::charcoal, K::chickenHead, true }, { F::brushed, K::chickenHead, false } };
        else if (any ({ "delay", "echo" }))                   options = { { F::hammertone, K::ribbed, false }, { F::olive, K::chickenHead, false }, { F::cream, K::ribbed, true } };
        else if (any ({ "modulation", "chorus", "flang", "phase", "trem", "vibr" }))
                                                              options = { { F::powderBlue, K::machined, false }, { F::pedalOrange, K::ribbed, false }, { F::oxblood, K::chickenHead, false } };
        else if (any ({ "saturation", "distort", "drive", "fuzz", "tube" }))
                                                              options = { { F::oxblood, K::chickenHead, false }, { F::pedalOrange, K::ribbed, false }, { F::cream, K::chickenHead, false }, { F::anodised, K::chickenHead, false } };
        else if (any ({ "amp" }))                             options = { { F::anodised, K::chickenHead, false }, { F::oxblood, K::chickenHead, false }, { F::cream, K::chickenHead, false } };
        else if (any ({ "tape" }))                            options = { { F::brushed, K::ribbed, true }, { F::cream, K::machined, true } };
        else if (any ({ "lo-fi", "lofi", "noise", "dither", "bit" }))
                                                              options = { { F::olive, K::ribbed, false }, { F::hammertone, K::chickenHead, false } };
        else if (any ({ "stereo", "image", "width" }))        options = { { F::anodised, K::console, false }, { F::blueGrey, K::machined, false } };
        else if (any ({ "pitch", "vocal", "tune" }))          options = { { F::blueGrey, K::console, false }, { F::powderBlue, K::console, false } };
        else if (any ({ "instrument", "synth", "sampler" }))  options = { { F::cream, K::ribbed, true }, { F::charcoal, K::machined, true } };
        else                                                  options = { { F::charcoal, K::console, false }, { F::brushed, K::ribbed, false }, { F::hammertone, K::machined, false } };

        const auto pick = options[(size_t) ((juce::uint32) n.hashCode() % (juce::uint32) options.size())];
        return makeLook (pick.finish, pick.knob, pick.wood);
    }

    //==============================================================================
    // Panel textures (tiled; made once).
    inline juce::Image makeGrain (int seed, float dark, float light)
    {
        juce::Image im (juce::Image::ARGB, 128, 128, true);
        juce::Random rng (seed);

        for (int y = 0; y < im.getHeight(); ++y)
            for (int x = 0; x < im.getWidth(); ++x)
            {
                const auto v = rng.nextFloat();
                im.setPixelAt (x, y, v < 0.5f ? juce::Colours::black.withAlpha (v * dark)
                                              : juce::Colours::white.withAlpha ((v - 0.5f) * light));
            }

        return im;
    }

    inline const juce::Image& panelGrain()
    {
        static juce::Image grain = makeGrain (666, 0.16f, 0.07f);
        return grain;
    }

    // Brushed metal: fine horizontal streaks.
    inline const juce::Image& brushedTexture()
    {
        static juce::Image im = []
        {
            juce::Image i (juce::Image::ARGB, 512, 64, true);
            juce::Random rng (1902);

            for (int y = 0; y < i.getHeight(); ++y)
            {
                float streak = rng.nextFloat() - 0.5f;

                for (int x = 0; x < i.getWidth(); ++x)
                {
                    streak = streak * 0.985f + (rng.nextFloat() - 0.5f) * 0.06f;   // long, slowly changing streaks
                    const float v = streak + (rng.nextFloat() - 0.5f) * 0.15f;
                    i.setPixelAt (x, y, v < 0.0f ? juce::Colours::black.withAlpha (juce::jmin (0.22f, -v * 0.45f))
                                                 : juce::Colours::white.withAlpha (juce::jmin (0.25f, v * 0.5f)));
                }
            }

            return i;
        }();

        return im;
    }

    // Hammertone: soft dimples, lit from the top left.
    inline const juce::Image& hammertoneTexture()
    {
        static juce::Image im = []
        {
            juce::Image i (juce::Image::ARGB, 192, 192, true);
            juce::Graphics g (i);
            juce::Random rng (77);

            for (int n = 0; n < 900; ++n)
            {
                const float r = 2.0f + rng.nextFloat() * 4.0f;
                const float x = rng.nextFloat() * 192.0f, y = rng.nextFloat() * 192.0f;

                for (auto dx : { -192.0f, 0.0f, 192.0f })   // wrap, so it tiles
                    for (auto dy : { -192.0f, 0.0f, 192.0f })
                    {
                        juce::ColourGradient dimple (juce::Colours::black.withAlpha (0.07f), x + dx + r * 0.3f, y + dy + r * 0.3f,
                                                     juce::Colours::white.withAlpha (0.045f), x + dx - r * 0.7f, y + dy - r * 0.7f, true);
                        g.setGradientFill (dimple);
                        g.fillEllipse (x + dx - r, y + dy - r, r * 2.0f, r * 2.0f);
                    }
            }

            return i;
        }();

        return im;
    }

    //==============================================================================
    // The printed scale round a knob: 11 marks (the ends and middle longer)
    // and, on big enough knobs, the numbers 0-10.
    inline void drawScale (juce::Graphics& g, juce::Point<float> centre, float radius, float startAngle, float endAngle,
                           juce::Colour ink, bool numbers, float inner = 0.86f)
    {
        for (int i = 0; i <= 10; ++i)
        {
            const auto a = startAngle + (endAngle - startAngle) * (float) i / 10.0f;
            const bool major = i % 5 == 0;
            g.setColour (ink.withAlpha (major ? 0.9f : 0.6f));

            if (major || radius < 22.0f || numbers)
                g.drawLine ({ centre.getPointOnCircumference (radius * (major ? inner : inner + 0.04f), a),
                              centre.getPointOnCircumference (radius * (numbers ? 0.93f : 0.99f), a) }, major ? 1.4f : 1.0f);
            else
                g.fillEllipse (juce::Rectangle<float> (2.0f, 2.0f).withCentre (centre.getPointOnCircumference (radius * 0.93f, a)));
        }

        if (! numbers)
            return;

        g.setFont (juce::Font (juce::FontOptions (juce::jlimit (7.0f, 10.0f, radius * 0.17f), juce::Font::bold)));
        g.setColour (ink.withAlpha (0.85f));

        for (int i = 0; i <= 10; i += 2)
        {
            const auto a = startAngle + (endAngle - startAngle) * (float) i / 10.0f;
            const auto p = centre.getPointOnCircumference (radius * 1.08f, a);
            g.drawText (juce::String (i), juce::Rectangle<float> (16.0f, 10.0f).withCentre (p), juce::Justification::centred, false);
        }
    }

    inline void drawContactShadow (juce::Graphics& g, juce::Point<float> centre, float kr)
    {
        const auto c = centre.translated (kr * 0.08f, kr * 0.16f);
        juce::ColourGradient shadow (juce::Colours::black.withAlpha (0.7f), c.x, c.y,
                                     juce::Colours::transparentBlack, c.x + kr * 1.3f, c.y, true);
        shadow.addColour (0.62, juce::Colours::black.withAlpha (0.55f));
        g.setGradientFill (shadow);
        g.fillEllipse (juce::Rectangle<float> (kr * 2.6f, kr * 2.6f).withCentre (c));
    }

    // Ridges round a knob's edge that turn with it, each lit by where it
    // faces -- bright towards the light (top left), dark away from it.
    inline void drawKnurling (juce::Graphics& g, juce::Point<float> centre, float kr, float angle, float from, float to,
                              float strength, int density = 0)
    {
        const float twoPi = juce::MathConstants<float>::twoPi;
        const float lightAngle = -juce::MathConstants<float>::pi * 0.25f;
        const int ridges = density > 0 ? density : juce::jlimit (24, 64, juce::roundToInt (kr * 1.7f));
        const float ridgeWidth = juce::jmax (0.8f, kr * twoPi / (float) ridges * 0.38f);

        for (int i = 0; i < ridges; ++i)
        {
            const float a = angle + twoPi * (float) i / (float) ridges;
            const float facing = 0.5f + 0.5f * std::cos (a - lightAngle);
            g.setColour (juce::Colours::white.withAlpha ((0.04f + 0.22f * facing * facing) * strength));
            g.drawLine ({ centre.getPointOnCircumference (kr * from, a), centre.getPointOnCircumference (kr * to, a) }, ridgeWidth);

            const float b = a + twoPi * 0.5f / (float) ridges;
            g.setColour (juce::Colours::black.withAlpha (0.45f * strength));
            g.drawLine ({ centre.getPointOnCircumference (kr * from, b), centre.getPointOnCircumference (kr * to, b) }, ridgeWidth * 0.7f);
        }
    }

    inline void drawRimLight (juce::Graphics& g, juce::Point<float> centre, float r, float alpha)
    {
        const float lightAngle = -juce::MathConstants<float>::pi * 0.25f;
        juce::Path rim;
        rim.addCentredArc (centre.x, centre.y, r, r, 0.0f, lightAngle - 1.1f, lightAngle + 1.1f, true);
        g.setColour (juce::Colours::white.withAlpha (alpha));
        g.strokePath (rim, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    inline juce::Rectangle<float> circleAt (juce::Point<float> c, float r)   { return juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c); }

    // SSL / Harrison console knob: a dark knurled skirt, a chamfered top, a
    // matte coloured cap insert and an engraved line from cap to edge.
    inline void drawConsoleKnob (juce::Graphics& g, juce::Point<float> centre, float kr, float angle, juce::Colour cap, bool hover)
    {
        using juce::Colour;
        drawContactShadow (g, centre, kr);

        g.setGradientFill (juce::ColourGradient (Colour (0xff55585e), centre.x, centre.y - kr, Colour (0xff0d0e10), centre.x, centre.y + kr, false));
        g.fillEllipse (circleAt (centre, kr));

        if (kr >= 9.0f)
            drawKnurling (g, centre, kr, angle, 0.84f, 0.985f, 1.0f);

        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.drawEllipse (circleAt (centre, kr - 0.4f), 0.9f);
        drawRimLight (g, centre, kr - 1.0f, 0.22f);

        const float tr = kr * 0.80f;
        g.setGradientFill (juce::ColourGradient (Colour (0xff0e0f11), centre.x, centre.y - tr, Colour (0xff5c6066), centre.x, centre.y + tr, false));
        g.fillEllipse (circleAt (centre, tr + juce::jmax (1.0f, kr * 0.04f)));
        g.setGradientFill (juce::ColourGradient (Colour (0xff45484e), centre.x - tr * 0.45f, centre.y - tr * 0.55f,
                                                 Colour (0xff17181b), centre.x + tr * 0.9f, centre.y + tr * 0.9f, true));
        g.fillEllipse (circleAt (centre, tr));

        const float cr = kr * 0.56f;
        const auto capColour = (hover ? cap.brighter (0.1f) : cap).withMultipliedSaturation (0.85f);   // matte plastic, not candy
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillEllipse (circleAt (centre, cr + 0.8f).translated (0.0f, 0.6f));
        g.setGradientFill (juce::ColourGradient (capColour.brighter (0.18f), centre.x - cr * 0.5f, centre.y - cr * 0.6f,
                                                 capColour.darker (0.32f), centre.x + cr * 0.9f, centre.y + cr * 1.0f, true));
        g.fillEllipse (circleAt (centre, cr));

        auto gloss = juce::Rectangle<float> (cr * 1.2f, cr * 0.62f).withCentre (centre.translated (-cr * 0.18f, -cr * 0.52f));
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.16f), gloss.getCentreX(), gloss.getY(),
                                                 juce::Colours::white.withAlpha (0.0f), gloss.getCentreX(), gloss.getBottom(), false));
        g.fillEllipse (gloss);
        g.setColour (capColour.darker (0.8f).withAlpha (0.8f));
        g.drawEllipse (circleAt (centre, cr), 0.8f);

        const float lw = juce::jmax (1.6f, kr * 0.085f);
        const juce::Line<float> onCap (centre.getPointOnCircumference (cr * 0.18f, angle), centre.getPointOnCircumference (cr * 0.98f, angle));
        const juce::Line<float> onBody (centre.getPointOnCircumference (cr * 1.02f, angle), centre.getPointOnCircumference (kr * 0.95f, angle));
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawLine ({ onCap.getStart().translated (0.5f, 0.8f), onBody.getEnd().translated (0.5f, 0.8f) }, lw + 0.6f);
        g.setColour (Colour (0xfff4f2ec));
        g.drawLine (onBody, lw);
        g.setColour (cap.getPerceivedBrightness() > 0.62f ? Colour (0xff1a1a1c) : Colour (0xfff4f2ec));
        g.drawLine (onCap, lw);
    }

    // Vintage chicken-head pointer knob in bakelite: a round boss with a
    // tapering pointer, a ridge down its spine, cast shadow and edge light.
    inline void drawChickenHead (juce::Graphics& g, juce::Point<float> centre, float kr, float angle, bool cream, bool hover)
    {
        using juce::Colour;
        const float boss = kr * 0.56f;

        juce::Path knob;
        knob.addEllipse (-boss, -boss, boss * 2.0f, boss * 2.0f);
        juce::Path pointer;
        pointer.startNewSubPath (-boss * 0.72f, -boss * 0.35f);
        pointer.quadraticTo (-kr * 0.16f, -kr * 0.92f, 0.0f, -kr * 1.0f);
        pointer.quadraticTo (kr * 0.16f, -kr * 0.92f, boss * 0.72f, -boss * 0.35f);
        pointer.closeSubPath();
        knob.addPath (pointer);

        juce::Path tail;   // the short back end
        tail.startNewSubPath (-boss * 0.6f, boss * 0.5f);
        tail.quadraticTo (0.0f, kr * 0.78f, boss * 0.6f, boss * 0.5f);
        tail.closeSubPath();
        knob.addPath (tail);

        const auto toScreen = juce::AffineTransform::rotation (angle).translated (centre);

        // Shadow: two soft passes down and right.
        for (auto [offset, alpha] : { std::pair<float, float> { 3.0f, 0.22f }, { 1.6f, 0.38f } })
        {
            g.setColour (juce::Colours::black.withAlpha (alpha));
            g.fillPath (knob, toScreen.translated (offset * 0.6f, offset));
        }

        const auto base = cream ? Colour (0xffe4dcc8) : Colour (0xff1c1c1e);
        const auto lit = hover ? base.brighter (0.15f) : base;
        g.setGradientFill (juce::ColourGradient (lit.brighter (cream ? 0.1f : 0.5f), centre.x - kr * 0.5f, centre.y - kr * 0.6f,
                                                 lit.darker (cream ? 0.35f : 0.6f), centre.x + kr * 0.7f, centre.y + kr * 0.8f, false));
        g.fillPath (knob, toScreen);

        // A dome of light on the boss, and the edge catching the light.
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (cream ? 0.25f : 0.16f), centre.x - boss * 0.35f, centre.y - boss * 0.4f,
                                                 juce::Colours::white.withAlpha (0.0f), centre.x + boss * 0.4f, centre.y + boss * 0.5f, true));
        g.fillEllipse (circleAt (centre, boss * 0.82f));
        g.setColour (juce::Colours::black.withAlpha (0.65f));
        g.strokePath (knob, juce::PathStrokeType (0.9f), toScreen);

        // The spine: a raised ridge (light then dark), and the white line.
        const float lw = juce::jmax (1.4f, kr * 0.07f);
        const juce::Line<float> spine (centre.getPointOnCircumference (boss * 0.15f, angle), centre.getPointOnCircumference (kr * 0.93f, angle));
        g.setColour (juce::Colours::black.withAlpha (0.4f));
        g.drawLine (spine.getStart().x + 0.7f, spine.getStart().y + 0.9f, spine.getEnd().x + 0.7f, spine.getEnd().y + 0.9f, lw + 0.6f);
        g.setColour (cream ? Colour (0xff222222) : Colour (0xfff1eee6));
        g.drawLine (spine, lw);
    }

    // Machined aluminium knob: a knurled skirt and a spun top whose cone of
    // reflections stays put as it turns; an engraved black line.
    inline void drawMachinedKnob (juce::Graphics& g, juce::Point<float> centre, float kr, float angle, bool hover)
    {
        using juce::Colour;
        const float twoPi = juce::MathConstants<float>::twoPi;
        const float lightAngle = -juce::MathConstants<float>::pi * 0.25f;
        drawContactShadow (g, centre, kr);

        g.setGradientFill (juce::ColourGradient (Colour (0xffe1e3e6), centre.x, centre.y - kr, Colour (0xff6f7378), centre.x, centre.y + kr, false));
        g.fillEllipse (circleAt (centre, kr));

        if (kr >= 9.0f)
            drawKnurling (g, centre, kr, angle, 0.82f, 0.99f, 1.3f, juce::jlimit (36, 90, juce::roundToInt (kr * 2.6f)));

        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawEllipse (circleAt (centre, kr - 0.4f), 0.9f);

        // The spun top: wedges brightest facing the light and opposite it
        // (the cone reflection of turned metal).
        const float tr = kr * 0.78f;
        g.setColour (Colour (0xff3a3c40));
        g.fillEllipse (circleAt (centre, tr + 1.0f));
        const int wedges = 96;

        for (int i = 0; i < wedges; ++i)
        {
            const float a0 = twoPi * (float) i / (float) wedges, a1 = twoPi * (float) (i + 1) / (float) wedges;
            const float m = 0.5f + 0.5f * std::cos (2.0f * ((a0 + a1) * 0.5f - lightAngle));
            const auto shade = Colour (0xff8d9196).interpolatedWith (Colour (0xfff4f5f7), m * m).brighter (hover ? 0.06f : 0.0f);
            juce::Path w;
            w.addPieSegment (circleAt (centre, tr), a0, a1 + 0.01f, 0.0f);
            g.setColour (shade);
            g.fillPath (w);
        }

        // Fine rings of the lathe.
        for (float r = tr * 0.2f; r < tr; r += juce::jmax (1.5f, tr * 0.09f))
        {
            g.setColour (juce::Colours::black.withAlpha (0.05f));
            g.drawEllipse (circleAt (centre, r), 0.6f);
        }

        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.drawEllipse (circleAt (centre, tr), 0.8f);

        const float lw = juce::jmax (1.5f, kr * 0.075f);
        const juce::Line<float> line (centre.getPointOnCircumference (tr * 0.42f, angle), centre.getPointOnCircumference (kr * 0.95f, angle));
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.drawLine (line.getStart().x + 0.5f, line.getStart().y + 0.7f, line.getEnd().x + 0.5f, line.getEnd().y + 0.7f, lw);
        g.setColour (Colour (0xff141518));
        g.drawLine (line, lw);
    }

    // Black ribbed knob on a polished metal skirt (the classic outboard
    // knob): the skirt carries a pointer line, the knob a white line.
    inline void drawRibbedKnob (juce::Graphics& g, juce::Point<float> centre, float kr, float angle, bool hover)
    {
        using juce::Colour;
        drawContactShadow (g, centre, kr);

        // The skirt: polished metal, a flat disc.
        g.setGradientFill (juce::ColourGradient (Colour (0xfff0f1f3), centre.x - kr * 0.6f, centre.y - kr * 0.7f,
                                                 Colour (0xff6e7277), centre.x + kr * 0.7f, centre.y + kr * 0.8f, true));
        g.fillEllipse (circleAt (centre, kr));
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawEllipse (circleAt (centre, kr - 0.4f), 0.9f);

        const float lw = juce::jmax (1.4f, kr * 0.07f);
        g.setColour (Colour (0xff141518));
        g.drawLine ({ centre.getPointOnCircumference (kr * 0.74f, angle), centre.getPointOnCircumference (kr * 0.97f, angle) }, lw);

        // The knob: fluted black plastic.
        const float br = kr * 0.70f;
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillEllipse (circleAt (centre.translated (0.6f, 1.2f), br + 0.5f));
        g.setGradientFill (juce::ColourGradient (Colour (hover ? 0xff4a4c50 : 0xff3c3e42), centre.x, centre.y - br,
                                                 Colour (0xff09090a), centre.x, centre.y + br, false));
        g.fillEllipse (circleAt (centre, br));

        if (br >= 7.0f)
            drawKnurling (g, centre, br, angle, 0.70f, 0.99f, 1.1f, juce::jlimit (16, 30, juce::roundToInt (br * 1.0f)));

        const float tr = br * 0.72f;
        g.setGradientFill (juce::ColourGradient (Colour (0xff3d3f44), centre.x - tr * 0.4f, centre.y - tr * 0.5f,
                                                 Colour (0xff111214), centre.x + tr * 0.8f, centre.y + tr * 0.9f, true));
        g.fillEllipse (circleAt (centre, tr));
        drawRimLight (g, centre, br - 0.8f, 0.25f);

        g.setColour (Colour (0xfff2efe6));
        g.drawLine ({ centre.getPointOnCircumference (tr * 0.25f, angle), centre.getPointOnCircumference (br * 0.95f, angle) }, lw);
    }

    // A knob in the plugin's style. `radius` is the whole space; with a
    // scale the knob takes about 78% of it. No look: the console knob.
    inline void drawKnob (juce::Graphics& g, juce::Point<float> centre, float radius, float angle,
                          float startAngle, float endAngle, juce::Colour cap, bool hover, bool withScale = true,
                          const Look* look = nullptr)
    {
        const auto& l = look != nullptr ? *look : defaultLook();
        const bool numbers = withScale && radius >= 30.0f && l.knob != Look::Knob::console;
        float kr = radius;

        if (withScale)
        {
            kr = radius * (numbers ? 0.66f : 0.78f);
            drawScale (g, centre, numbers ? radius * 0.86f : radius, startAngle, endAngle, l.ink, numbers);
        }

        switch (l.knob)
        {
            case Look::Knob::console:     drawConsoleKnob (g, centre, kr, angle, cap, hover); break;
            case Look::Knob::chickenHead: drawChickenHead (g, centre, kr, angle, l.creamKnobs, hover); break;
            case Look::Knob::machined:    drawMachinedKnob (g, centre, kr, angle, hover); break;
            case Look::Knob::ribbed:      drawRibbedKnob (g, centre, kr, angle, hover); break;
        }
    }

    class KnobLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        juce::Colour accent { 0xff58a6f5 };
        Look look;

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& slider) override
        {
            auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (2.0f);
            drawKnob (g, bounds.getCentre(), juce::jmin (bounds.getWidth(), bounds.getHeight()) / 2.0f,
                      startAngle + pos * (endAngle - startAngle), startAngle, endAngle,
                      capColourFor (slider.getName(), accent), slider.isMouseOverOrDragging(), true, &look);
        }
    };

    //==============================================================================
    // A console fader's slot: a dark recess cut into the panel, its far edge
    // catching the light.
    inline void drawFaderSlot (juce::Graphics& g, juce::Rectangle<float> slot)
    {
        g.setColour (juce::Colour (0xff050506));
        g.fillRoundedRectangle (slot, slot.getWidth() * 0.5f);
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.fillRect (slot.withWidth (1.2f).reduced (0.0f, 2.0f));
        g.setColour (juce::Colours::white.withAlpha (0.13f));
        g.fillRect (slot.withX (slot.getRight() - 1.0f).withWidth (1.0f).reduced (0.0f, 2.0f));
        g.drawHorizontalLine ((int) slot.getBottom(), slot.getX() + 1.0f, slot.getRight() - 1.0f);
    }

    // A console fader cap seen from above: a cast shadow, a grip that
    // slopes up to the top edge and down to the bottom one (each slope
    // with its grooves, lit from above), and a white line across the middle
    // where the level is read.
    inline void drawFaderCap (juce::Graphics& g, juce::Rectangle<float> cap, bool active)
    {
        using juce::Colour;
        const float h = cap.getHeight(), w = cap.getWidth();

        // Shadow: the cap stands off the panel.
        g.setColour (juce::Colours::black.withAlpha (0.28f));
        g.fillRoundedRectangle (cap.translated (1.0f, 5.0f).expanded (1.0f, 1.0f), 3.0f);
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (cap.translated (0.5f, 2.5f), 2.5f);

        // The body, dark grey plastic.
        g.setColour (Colour (0xff1d1e21));
        g.fillRoundedRectangle (cap, 2.5f);

        // Top slope faces the light, the bottom one faces away.
        auto top = cap.withHeight (h * 0.5f).reduced (1.0f, 1.0f);
        auto bottom = cap.withTrimmedTop (h * 0.5f).reduced (1.0f, 1.0f);
        const auto lift = active ? 0.12f : 0.0f;
        g.setGradientFill (juce::ColourGradient (Colour (0xff8c9096).brighter (lift), 0.0f, top.getY(),
                                                 Colour (0xff3b3e43).brighter (lift), 0.0f, top.getBottom(), false));
        g.fillRoundedRectangle (top, 2.0f);
        g.setGradientFill (juce::ColourGradient (Colour (0xff2b2d31).brighter (lift), 0.0f, bottom.getY(),
                                                 Colour (0xff4c5055).brighter (lift), 0.0f, bottom.getBottom(), false));
        g.fillRoundedRectangle (bottom, 2.0f);

        // The grooves across each slope: a dark cut with a lit lip under it.
        const int grooves = h >= 26.0f ? 3 : 2;

        for (auto* half : { &top, &bottom })
        {
            const float step = half->getHeight() / (float) (grooves + 1);

            for (int i = 1; i <= grooves; ++i)
            {
                const float gy = half->getY() + step * (float) i;
                g.setColour (juce::Colours::black.withAlpha (0.55f));
                g.fillRect (half->getX() + 1.5f, gy - 0.5f, half->getWidth() - 3.0f, 1.0f);
                g.setColour (juce::Colours::white.withAlpha (half == &top ? 0.22f : 0.09f));
                g.fillRect (half->getX() + 1.5f, gy + 0.5f, half->getWidth() - 3.0f, 0.8f);
            }
        }

        // The ridge between the slopes, and the white reading line on it.
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.fillRect (cap.getX() + 1.0f, cap.getCentreY() - 1.8f, w - 2.0f, 3.6f);
        g.setColour (Colour (0xfff2f0ea));
        g.fillRect (cap.getX() + 1.5f, cap.getCentreY() - 0.8f, w - 3.0f, 1.6f);

        // Edges: a highlight along the top, a dark outline all round.
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.fillRect (cap.getX() + 2.0f, cap.getY() + 0.8f, w - 4.0f, 0.8f);
        g.setColour (juce::Colours::black.withAlpha (0.9f));
        g.drawRoundedRectangle (cap.reduced (0.4f), 2.5f, 0.9f);
    }

    // An LED bar meter (-60..0 dB, bottom up): lit segments green, then
    // yellow from -18, amber from -6, red from -3; the rest dark but
    // visible, and a peak-hold segment.
    inline void drawLedMeter (juce::Graphics& g, juce::Rectangle<float> bar, float levelDb, float peakDb)
    {
        using juce::Colour;
        g.setColour (Colour (0xff070708));
        g.fillRect (bar);

        const float segment = bar.getHeight() > 160.0f ? 3.0f : 2.0f, gap = 1.0f;
        const int count = juce::jmax (1, (int) ((bar.getHeight() - 2.0f) / (segment + gap)));
        const auto inner = bar.reduced (1.0f, 1.0f);
        auto toDb = [count] (int i) { return -60.0f + 60.0f * (float) (i + 1) / (float) count; };
        auto colourFor = [] (float db)
        {
            return db > -3.0f ? Colour (0xffff3b2f) : db > -6.0f ? Colour (0xffffa526)
                 : db > -18.0f ? Colour (0xffe9e23a) : Colour (0xff3fe05a);
        };

        const int peakIndex = peakDb > -60.0f ? juce::jlimit (0, count - 1, (int) ((peakDb + 60.0f) / 60.0f * (float) count)) : -1;

        for (int i = 0; i < count; ++i)
        {
            const float db = toDb (i);
            const float y = inner.getBottom() - (float) (i + 1) * (segment + gap) + gap;
            const bool lit = db <= levelDb + 60.0f / (float) count * 0.5f && levelDb > -60.0f;
            const auto c = colourFor (db);
            g.setColour (lit || i == peakIndex ? c : c.withAlpha (0.10f));
            g.fillRect (inner.getX(), y, inner.getWidth(), segment);
        }

        // A faint glass sheen down the left.
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRect (inner.withWidth (inner.getWidth() * 0.35f));
    }

    //==============================================================================
    // A button in the theme's style (PT::buttonLook, PT::cornerRadius): flat,
    // raised with a soft gradient, or glossy.
    inline void drawThemedButton (juce::Graphics& g, juce::Rectangle<float> bounds, juce::Colour colour, bool over, bool down)
    {
        if (down)
            colour = colour.darker (0.25f);
        else if (over)
            colour = colour.brighter (0.1f);

        const float radius = juce::jmin (PT::cornerRadius, bounds.getHeight() * 0.5f);

        switch (PT::buttonLook)
        {
            case PT::ButtonLook::raised:
                g.setGradientFill (juce::ColourGradient (colour.brighter (down ? 0.0f : 0.14f), 0.0f, bounds.getY(),
                                                         colour.darker (down ? 0.05f : 0.16f), 0.0f, bounds.getBottom(), false));
                g.fillRoundedRectangle (bounds, radius);

                if (! down)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.10f));
                    g.fillRect (bounds.reduced (radius, 0.0f).withHeight (1.0f).translated (0.0f, 1.0f));
                }
                break;

            case PT::ButtonLook::glossy:
                g.setColour (colour);
                g.fillRoundedRectangle (bounds, radius);
                g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (down ? 0.06f : 0.20f), 0.0f, bounds.getY(),
                                                         juce::Colours::white.withAlpha (0.02f), 0.0f, bounds.getCentreY(), false));
                g.fillRoundedRectangle (bounds.withHeight (bounds.getHeight() * 0.5f), radius);
                break;

            case PT::ButtonLook::flat:
            default:
                g.setColour (colour);
                g.fillRoundedRectangle (bounds, radius);
                break;
        }

        g.setColour (juce::Colours::black.withAlpha (0.4f));
        g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);
    }

    //==============================================================================
    // Hardware keys for transports and toolbars: a dark key with a cast
    // shadow that sinks when pressed. A button's properties say what it
    // shows: "icon" (return, rewind, play, forward, record, stop) draws that
    // symbol instead of its text, lit in green (play) or red (record) when
    // "lit"; other keys get an LED beside their text, lit when "lit" is set
    // ("ledColour" picks its colour, amber by default).
    class KeysLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
        {
            auto r = b.getLocalBounds().toFloat().reduced (1.5f, 2.0f);
            const bool lit = (bool) b.getProperties()["lit"];
            const float radius = 3.0f;

            // The theme's own button style (Logic, Cubase, Reaper...) rather than hardware keys.
            if (PT::keyLook == PT::KeyLook::themed)
            {
                const auto face = PT::buttonFace.darker (0.3f);
                drawThemedButton (g, r, down || lit ? face.darker (0.3f) : face, over, down);
                return;
            }

            const float sink = down ? 1.0f : 0.0f;

            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRoundedRectangle (r.translated (0.0f, down ? 0.8f : 2.0f), radius);

            auto key = r.translated (0.0f, sink);
            const auto top = juce::Colour (0xff4b4e54).brighter (over ? 0.08f : 0.0f), bottom = juce::Colour (0xff1c1d20);
            g.setGradientFill (juce::ColourGradient (down || lit ? top.darker (0.25f) : top, 0.0f, key.getY(), bottom, 0.0f, key.getBottom(), false));
            g.fillRoundedRectangle (key, radius);

            g.setColour (juce::Colours::white.withAlpha (down ? 0.05f : 0.16f));
            g.fillRect (key.reduced (3.0f, 0.0f).withHeight (1.0f).translated (0.0f, 1.0f));
            g.setColour (juce::Colours::black.withAlpha (0.9f));
            g.drawRoundedRectangle (key, radius, 1.0f);
        }

        void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down) override
        {
            auto r = b.getLocalBounds().toFloat().reduced (1.5f, 2.0f).translated (0.0f, down ? 1.0f : 0.0f);
            const bool lit = (bool) b.getProperties()["lit"];
            const auto icon = b.getProperties()["icon"].toString();

            if (icon.isNotEmpty())
            {
                const auto colour = icon == "record" ? (lit ? juce::Colour (0xffff4436) : juce::Colour (0xffa83a32))
                                  : icon == "play"   ? (lit ? juce::Colour (0xff4bea6a) : juce::Colour (0xffd8dadd))
                                                     : juce::Colour (0xffd8dadd);
                const float s = juce::jmin (r.getHeight() * 0.42f, r.getWidth() * 0.42f);
                const auto c = r.getCentre();

                if (lit)   // a glow around the lit symbol
                {
                    g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.35f), c.x, c.y, colour.withAlpha (0.0f), c.x + s * 1.6f, c.y, true));
                    g.fillEllipse (juce::Rectangle<float> (s * 3.2f, s * 3.2f).withCentre (c));
                }

                juce::Path p;
                auto tri = [&p] (float x, float y, float w, float h, bool right)
                {
                    if (right) p.addTriangle (x, y, x + w, y + h * 0.5f, x, y + h);
                    else       p.addTriangle (x + w, y, x, y + h * 0.5f, x + w, y + h);
                };

                if (icon == "play")          tri (c.x - s * 0.45f, c.y - s * 0.55f, s * 1.0f, s * 1.1f, true);
                else if (icon == "record")   p.addEllipse (juce::Rectangle<float> (s * 1.05f, s * 1.05f).withCentre (c));
                else if (icon == "stop")     p.addRectangle (juce::Rectangle<float> (s * 0.9f, s * 0.9f).withCentre (c));
                else if (icon == "forward")  { tri (c.x - s * 0.75f, c.y - s * 0.45f, s * 0.75f, s * 0.9f, true); tri (c.x, c.y - s * 0.45f, s * 0.75f, s * 0.9f, true); }
                else if (icon == "rewind")   { tri (c.x - s * 0.75f, c.y - s * 0.45f, s * 0.75f, s * 0.9f, false); tri (c.x, c.y - s * 0.45f, s * 0.75f, s * 0.9f, false); }
                else if (icon == "return")
                {
                    p.addRectangle (c.x - s * 0.8f, c.y - s * 0.45f, s * 0.18f, s * 0.9f);
                    tri (c.x - s * 0.55f, c.y - s * 0.45f, s * 0.65f, s * 0.9f, false);
                    tri (c.x + s * 0.1f, c.y - s * 0.45f, s * 0.65f, s * 0.9f, false);
                }

                g.setColour (juce::Colours::black.withAlpha (0.6f));
                g.fillPath (p, juce::AffineTransform::translation (0.0f, 1.0f));
                g.setColour (colour);
                g.fillPath (p);
                return;
            }

            // Text keys: an LED, then the name.
            const auto led = juce::Colour ((juce::uint32) (juce::int64) b.getProperties().getWithDefault ("ledColour", (juce::int64) 0xffffb02e));
            auto textArea = r.reduced (4.0f, 0.0f);
            const bool hasLed = b.getProperties().contains ("lit");

            if (hasLed)
            {
                const float d = r.getHeight() < 20.0f ? 4.5f : 6.0f;   // (a smaller LED on small keys)
                auto dot = juce::Rectangle<float> (d, d).withCentre ({ textArea.getX() + d * 0.8f, textArea.getCentreY() });
                textArea.removeFromLeft (d + 4.0f);

                if (lit)
                {
                    g.setGradientFill (juce::ColourGradient (led.withAlpha (0.5f), dot.getCentreX(), dot.getCentreY(),
                                                             led.withAlpha (0.0f), dot.getCentreX() + 8.0f, dot.getCentreY(), true));
                    g.fillEllipse (dot.expanded (5.0f));
                }

                g.setColour (lit ? led.brighter (0.3f) : led.darker (2.4f));
                g.fillEllipse (dot);
                g.setColour (juce::Colours::white.withAlpha (lit ? 0.6f : 0.12f));
                g.fillEllipse (dot.reduced (1.8f).translated (-0.6f, -0.6f));
            }

            g.setColour (juce::Colour (0xffdfe1e4).withAlpha (b.isEnabled() ? 1.0f : 0.4f));
            g.setFont (juce::Font (juce::FontOptions (juce::jlimit (10.5f, 13.0f, r.getHeight() * 0.6f), juce::Font::bold)));
            g.drawFittedText (b.getButtonText(), textArea.toNearestInt(), juce::Justification::centred, 1, 0.6f);
        }
    };

    // A recessed display window (counters, readouts): a bevel cut into the
    // panel, dark glass, a faint reflection across its top.
    inline void drawDisplayWindow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour glass)
    {
        g.setColour (juce::Colours::white.withAlpha (0.10f));
        g.drawRoundedRectangle (r.expanded (1.0f).translated (0.0f, 1.0f), 4.0f, 1.0f);
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.drawRoundedRectangle (r.expanded (1.0f), 4.0f, 1.2f);
        g.setColour (glass);
        g.fillRoundedRectangle (r, 3.0f);

        // Inner shadow along the top, the glass's reflection over its upper half.
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.5f), 0.0f, r.getY(),
                                                 juce::Colours::transparentBlack, 0.0f, r.getY() + 6.0f, false));
        g.fillRoundedRectangle (r, 3.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.07f), 0.0f, r.getY(),
                                                 juce::Colours::white.withAlpha (0.0f), 0.0f, r.getCentreY(), false));
        g.fillRoundedRectangle (r.withHeight (r.getHeight() * 0.5f).reduced (2.0f, 1.0f), 2.0f);
    }

    // A strip of console panel behind a row of controls (transport, toolbars).
    inline void drawPanelStrip (juce::Graphics& g, juce::Rectangle<int> area)
    {
        const auto r = area.toFloat();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff303236), 0.0f, r.getY(), juce::Colour (0xff222326), 0.0f, r.getBottom(), false));
        g.fillRect (r);
        g.setTiledImageFill (panelGrain(), 0, 0, 0.8f);
        g.fillRect (r);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawHorizontalLine (area.getY(), r.getX(), r.getRight());
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawHorizontalLine (area.getBottom() - 1, r.getX(), r.getRight());
    }

    //==============================================================================
    // A panel screw: a slotted head, sunk a little.
    inline void drawScrew (juce::Graphics& g, juce::Point<float> c, float r, float slotAngle)
    {
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 2.0f, r * 2.0f + 2.0f).withCentre (c.translated (0.3f, 0.6f)));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffb9bcc1), c.x - r * 0.6f, c.y - r * 0.7f,
                                                 juce::Colour (0xff4a4d52), c.x + r * 0.7f, c.y + r * 0.8f, true));
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c));
        g.setColour (juce::Colour (0xff1e1f22));
        g.drawLine ({ c.getPointOnCircumference (r * 0.8f, slotAngle), c.getPointOnCircumference (r * 0.8f, slotAngle + juce::MathConstants<float>::pi) },
                    juce::jmax (1.0f, r * 0.32f));
    }

    // A wooden end cheek (walnut): grain lines along it, rounded edges.
    inline void drawWoodCheek (juce::Graphics& g, juce::Rectangle<float> r)
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6b3f22), r.getX(), 0.0f, juce::Colour (0xff4a2a16), r.getRight(), 0.0f, false));
        g.fillRect (r);
        juce::Random rng ((juce::int64) r.getX() * 31 + 7);

        for (int i = 0; i < 14; ++i)
        {
            const float x = r.getX() + rng.nextFloat() * r.getWidth();
            juce::Path grain;
            grain.startNewSubPath (x, r.getY());

            for (float y = r.getY(); y < r.getBottom(); y += 24.0f)
                grain.lineTo (x + std::sin (y * 0.02f + (float) i) * 1.4f, y);

            g.setColour (juce::Colour (0xff2a160a).withAlpha (0.25f + rng.nextFloat() * 0.25f));
            g.strokePath (grain, juce::PathStrokeType (0.6f + rng.nextFloat()));
        }

        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.18f), r.getX(), 0.0f,
                                                 juce::Colours::black.withAlpha (0.35f), r.getRight(), 0.0f, false));
        g.fillRect (r.withWidth (1.5f));
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRect (r.withX (r.getRight() - 1.0f).withWidth (1.0f));
    }

    constexpr float woodCheekWidth = 10.0f;

    // The panel behind everything, in the plugin's finish: the shade, its
    // texture, a bevelled edge, a screw in each corner, maybe wood cheeks.
    inline void drawFaceplate (juce::Graphics& g, juce::Rectangle<int> area, const Look& look = defaultLook())
    {
        auto r = area.toFloat();

        if (look.woodCheeks && r.getWidth() > 200.0f)
        {
            drawWoodCheek (g, r.removeFromLeft (woodCheekWidth));
            drawWoodCheek (g, r.removeFromRight (woodCheekWidth));
        }

        g.setGradientFill (juce::ColourGradient (look.top, 0.0f, r.getY(), look.bottom, 0.0f, r.getBottom(), false));
        g.fillRect (r);

        {
            juce::Graphics::ScopedSaveState s (g);
            g.reduceClipRegion (r.toNearestInt());

            switch (look.finish)
            {
                case Look::Finish::brushed:     g.setTiledImageFill (brushedTexture(), 0, 0, 1.0f); break;
                case Look::Finish::hammertone:
                case Look::Finish::olive:       g.setTiledImageFill (hammertoneTexture(), 0, 0, look.finish == Look::Finish::olive ? 0.55f : 1.0f); break;
                case Look::Finish::cream:
                case Look::Finish::powderBlue:
                case Look::Finish::pedalOrange: g.setTiledImageFill (panelGrain(), 0, 0, 0.6f); break;
                default:                        g.setTiledImageFill (panelGrain(), 0, 0, 1.0f); break;
            }

            g.fillRect (r);

            if (look.finish == Look::Finish::brushed)   // a broad sheen across the metal
            {
                juce::ColourGradient sheen (juce::Colours::white.withAlpha (0.0f), r.getX(), r.getY(),
                                            juce::Colours::white.withAlpha (0.0f), r.getRight(), r.getY(), false);
                sheen.addColour (0.35, juce::Colours::white.withAlpha (0.16f));
                sheen.addColour (0.6, juce::Colours::black.withAlpha (0.05f));
                g.setGradientFill (sheen);
                g.fillRect (r);
            }
        }

        g.setColour (juce::Colours::white.withAlpha (look.isLight() ? 0.35f : 0.10f));
        g.drawLine (r.getX(), r.getY() + 0.5f, r.getRight(), r.getY() + 0.5f, 1.0f);
        g.drawLine (r.getX() + 0.5f, r.getY(), r.getX() + 0.5f, r.getBottom(), 1.0f);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawLine (r.getX(), r.getBottom() - 0.5f, r.getRight(), r.getBottom() - 0.5f, 1.0f);
        g.drawLine (r.getRight() - 0.5f, r.getY(), r.getRight() - 0.5f, r.getBottom(), 1.0f);

        if (r.getWidth() > 160.0f && r.getHeight() > 120.0f)
        {
            const float inset = 9.0f, sr = 3.6f;
            drawScrew (g, { r.getX() + inset, r.getY() + inset }, sr, 0.6f);
            drawScrew (g, { r.getRight() - inset, r.getY() + inset }, sr, 2.1f);
            drawScrew (g, { r.getX() + inset, r.getBottom() - inset }, sr, 1.2f);
            drawScrew (g, { r.getRight() - inset, r.getBottom() - inset }, sr, 0.2f);
        }
    }

    // The category's accent colour (the plugin browser's categories).
    inline juce::Colour accentFor (const juce::String& category)
    {
        static const std::pair<const char*, juce::uint32> accents[] =
        {
            { "EQ", 0xff4fc3a1 }, { "Filter", 0xff3cc8c8 }, { "Dynamics", 0xffec5a52 }, { "Reverb", 0xffa286f5 },
            { "Delay", 0xff58a6f5 }, { "Modulation", 0xff5fb0ff }, { "Saturation", 0xffeb8f3e }, { "Amps", 0xffff6d40 },
            { "Tape", 0xffd29458 }, { "Pitch", 0xff4cc2e0 }, { "Vocal", 0xff4cc2e0 }, { "Stereo", 0xff58a6f5 },
            { "Analys", 0xff78d47a }, { "MIDI", 0xff8f7ae0 }, { "Instrument", 0xffcfc092 }, { "Mastering", 0xffdcaa48 },
            { "Lo-Fi", 0xff78d47a }, { "Tone", 0xfff2d553 },
        };

        for (auto& [name, colour] : accents)
            if (category.containsIgnoreCase (name))
                return juce::Colour (colour);

        return juce::Colour (0xffa3adb6);
    }

    // The accent as printed on this panel: deepened on light finishes so it
    // reads, and never the panel's own colour.
    inline juce::Colour printedAccent (juce::Colour accent, const Look& look)
    {
        if (look.isLight())
            return accent.withMultipliedSaturation (1.1f).darker (0.9f);

        if (std::abs (accent.getHue() - look.top.getHue()) < 0.08f && look.top.getSaturation() > 0.3f)
            return look.ink;

        return accent;
    }

    // The header: the name printed in caps in the panel's ink (embossed on
    // dark finishes, printed on light ones), the maker / category beside it,
    // and a rule along the bottom.
    inline void drawNameplate (juce::Graphics& g, juce::Rectangle<int> header, const juce::String& title,
                               const juce::String& subtitle, juce::Colour accent, const Look& look = defaultLook())
    {
        if (look.woodCheeks)
            header.reduce ((int) woodCheekWidth, 0);

        auto line = header.reduced (24, 8).removeFromTop (26);
        const auto name = title.toUpperCase();
        auto font = juce::Font (juce::FontOptions (21.0f, juce::Font::bold)).withExtraKerningFactor (0.08f);
        g.setFont (font);

        if (look.isLight())
        {
            g.setColour (juce::Colours::white.withAlpha (0.45f));
            g.drawText (name, line.translated (0, 1), juce::Justification::centredLeft);
        }
        else
        {
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.drawText (name, line.translated (0, 1), juce::Justification::centredLeft);
        }

        g.setColour (look.ink);
        g.drawText (name, line, juce::Justification::centredLeft);

        const auto printed = printedAccent (accent, look);
        const auto nameWidth = juce::GlyphArrangement::getStringWidthInt (font, name);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)).withExtraKerningFactor (0.15f));
        g.setColour (printed);
        g.drawFittedText (subtitle.toUpperCase(), line.withTrimmedLeft (nameWidth + 16), juce::Justification::centredLeft, 1, 0.6f);

        const auto rule = header.removeFromBottom (2).reduced (24, 0).toFloat();
        g.setGradientFill (juce::ColourGradient (printed.withAlpha (0.9f), rule.getX(), 0.0f, printed.withAlpha (0.0f), rule.getRight(), 0.0f, false));
        g.fillRect (rule.withHeight (1.5f));
    }

    // A whole plugin panel: the faceplate, the nameplate in the top 46 px and
    // (optionally) a description under it, from y = 48, up to `lines` lines.
    // The look comes from the title and subtitle unless one is given.
    constexpr int panelHeaderHeight = 46;

    inline void drawPanel (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title, const juce::String& subtitle,
                           juce::Colour accent, const juce::String& description = {}, int lines = 1, const Look* given = nullptr)
    {
        const auto look = given != nullptr ? *given : lookFor (title, subtitle);
        drawFaceplate (g, area, look);
        drawNameplate (g, area.removeFromTop (panelHeaderHeight), title, subtitle, accent, look);

        if (description.isNotEmpty())
        {
            g.setColour (look.ink.withAlpha (0.75f));
            g.setFont (juce::FontOptions (12.0f));
            g.drawFittedText (description, area.withTrimmedTop (2).removeFromTop (lines * 16).reduced (24 + (look.woodCheeks ? 10 : 0), 0),
                              juce::Justification::topLeft, lines, 0.9f);
        }
    }

    // "80.000000 %" -> "80 %", "4.000000 ms" -> "4 ms", "0.500000 X" -> "0.50 X":
    // some plugins (DPF's) print six decimals whatever the value.
    inline juce::String tidyNumber (const juce::String& text)
    {
        auto t = text.trim();
        int end = 0;

        while (end < t.length() && (juce::CharacterFunctions::isDigit (t[end]) || t[end] == '.' || (end == 0 && (t[end] == '-' || t[end] == '+'))))
            ++end;

        auto number = t.substring (0, end);

        if (! number.containsChar ('.') || number.fromFirstOccurrenceOf (".", false, false).length() <= 2)
            return t;

        auto v = number.getDoubleValue();
        auto a = std::abs (v);
        auto decimals = a >= 100.0 || std::abs (v - std::round (v)) < 1.0e-4 ? 0 : a >= 10.0 ? 1 : 2;
        return juce::String (v, decimals) + t.substring (end);
    }

    // A small LCD readout in the accent colour.
    inline void styleReadout (juce::Label& l, juce::Colour accent)
    {
        l.setJustificationType (juce::Justification::centred);
        l.setColour (juce::Label::textColourId, accent.brighter (0.15f));
        l.setColour (juce::Label::backgroundColourId, juce::Colour (0xff0b0c0d));
        l.setColour (juce::Label::outlineColourId, juce::Colours::white.withAlpha (0.08f));
        l.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::bold)));
        l.setMinimumHorizontalScale (0.6f);
    }

    // A knob's name, printed under it in the panel's ink.
    inline void styleCaption (juce::Label& l, const Look& look = defaultLook())
    {
        l.setJustificationType (juce::Justification::centred);
        l.setColour (juce::Label::textColourId, look.ink.withAlpha (0.92f));
        l.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)).withExtraKerningFactor (0.06f));
        l.setMinimumHorizontalScale (0.7f);
    }

    // A hardware push button: dark, lit in the accent colour when on.
    inline void styleButton (juce::TextButton& b, juce::Colour accent)
    {
        b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff202124));
        b.setColour (juce::TextButton::buttonOnColourId, accent.withMultipliedSaturation (0.7f).darker (0.3f));
        b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffd9dce0));
        b.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    }
}
