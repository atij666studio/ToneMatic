#include "SpatialPanner.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

const char* SpatialPanner::xmlTypeName = "tonematic3DPanner";

namespace
{
    constexpr float headRadius = 0.0875f, speedOfSound = 343.0f;

    float onePoleCoeff (float cutoff, double rate)
    {
        return std::exp (-juce::MathConstants<float>::twoPi * juce::jmin (cutoff, (float) rate * 0.45f) / (float) rate);
    }
}

SpatialPanner::SpatialPanner (te::PluginCreationInfo info) : Plugin (info)
{
    auto* um = getUndoManager();
    azimuthValue.referTo (state, "azimuth", um, 0.0f);
    elevationValue.referTo (state, "elevation", um, 0.0f);
    distanceValue.referTo (state, "distance", um, 1.0f);
    widthValue.referTo (state, "width", um, 0.5f);

    azimuth = addParam ("azimuth", "Direction", { -180.0f, 180.0f },
                        [] (float v)
                        {
                            const auto a = juce::roundToInt (v);
                            return a == 0 ? juce::String ("Front") : std::abs (a) == 180 ? juce::String ("Behind")
                                 : juce::String (std::abs (a)) + juce::String (juce::CharPointer_UTF8 ("\xc2\xb0 ")) + (a < 0 ? "left" : "right");
                        },
                        [] (const juce::String& s) { return s.getFloatValue(); });
    elevation = addParam ("elevation", "Height", { -40.0f, 90.0f },
                          [] (float v) { return juce::String (juce::roundToInt (v)) + juce::String (juce::CharPointer_UTF8 ("\xc2\xb0")); },
                          [] (const juce::String& s) { return s.getFloatValue(); });
    distance = addParam ("distance", "Distance", { 0.3f, 10.0f, 0.0f, 0.4f },
                         [] (float v) { return juce::String (v, v < 3.0f ? 1 : 0) + " m"; },
                         [] (const juce::String& s) { return s.getFloatValue(); });
    width = addParam ("width", "Width", { 0.0f, 1.0f },
                      [] (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; },
                      [] (const juce::String& s) { return s.getFloatValue() / 100.0f; });

    azimuth->attachToCurrentValue (azimuthValue);
    elevation->attachToCurrentValue (elevationValue);
    distance->attachToCurrentValue (distanceValue);
    width->attachToCurrentValue (widthValue);
}

SpatialPanner::~SpatialPanner()
{
    notifyListenersOfDeletion();

    for (auto p : { azimuth, elevation, distance, width })
        p->detachFromCurrentValue();
}

void SpatialPanner::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    if (v.hasProperty ("azimuth"))   azimuthValue = (float) v["azimuth"];
    if (v.hasProperty ("elevation")) elevationValue = (float) v["elevation"];
    if (v.hasProperty ("distance"))  distanceValue = (float) v["distance"];
    if (v.hasProperty ("width"))     widthValue = (float) v["width"];
}

void SpatialPanner::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    scratch.setSize (2, juce::jmax (512, info.blockSizeSamples));
    reset();
}

void SpatialPanner::reset()
{
    for (auto& s : sources)
        s = Source();
}

void SpatialPanner::renderSource (Source& src, const float* in, float* left, float* right, int n, double rate,
                                  float azimuthDegrees, float elevationDegrees, float distanceMetres)
{
    const float az = juce::degreesToRadians (azimuthDegrees), el = juce::degreesToRadians (juce::jlimit (-40.0f, 90.0f, elevationDegrees));

    // How far to the side (folded front/back: the same delay either way), less overhead.
    const float lateral = std::sin (az) * std::cos (el);          // -1 left .. 1 right
    const float side = std::asin (juce::jlimit (-1.0f, 1.0f, std::abs (lateral)));
    const float itdSamples = (float) (headRadius / speedOfSound * (side + std::sin (side)) * rate);
    const float behind = juce::jlimit (0.0f, 1.0f, -std::cos (az) * std::cos (el));   // 1 straight behind
    const float above = juce::jlimit (0.0f, 1.0f, std::sin (el));
    const float d = juce::jlimit (0.3f, 10.0f, distanceMetres);
    const float distanceGain = 1.0f / juce::jmax (0.5f, d);
    const float airCoeff = onePoleCoeff (d <= 1.0f ? 20000.0f : 20000.0f / (1.0f + (d - 1.0f) * 0.35f), rate);
    const float backCoeff = onePoleCoeff (3500.0f, rate), topCoeff = onePoleCoeff (6000.0f, rate);
    const float smoothing = 1.0f - std::exp (-1.0f / (0.02f * (float) rate));   // ~20 ms glides

    for (int earIndex = 0; earIndex < 2; ++earIndex)
    {
        auto& ear = src.ears[earIndex];
        float* out = earIndex == 0 ? left : right;
        const bool far = (earIndex == 0 && lateral > 0.0f) || (earIndex == 1 && lateral < 0.0f);
        const float shade = far ? std::abs (lateral) : 0.0f;

        const float targetDelay = far ? itdSamples : 0.0f;
        const float targetGain = distanceGain * (1.0f - 0.4f * shade);                       // up to -4.4 dB on the far side
        const float targetShadow = onePoleCoeff (20000.0f * (1.0f - shade) + 2500.0f * shade, rate);

        for (int i = 0; i < n; ++i)
        {
            ear.delay += (targetDelay - ear.delay) * smoothing;
            ear.gain += (targetGain - ear.gain) * smoothing;
            ear.shadowCoeff += (targetShadow - ear.shadowCoeff) * smoothing;

            // The fractional delay (the far ear hears it later).
            ear.ring[(size_t) ear.pos] = in[i];
            const float readPos = (float) ear.pos - ear.delay;
            const int i0 = (int) std::floor (readPos);
            const float frac = readPos - (float) i0;
            const float a = ear.ring[(size_t) ((i0 + 512) & 511)], b = ear.ring[(size_t) ((i0 + 1 + 512) & 511)];
            float x = a + (b - a) * frac;
            ear.pos = (ear.pos + 1) & 511;

            // Head shadow, then from behind duller, from above brighter, then the air.
            x = ear.shadow = (1.0f - ear.shadowCoeff) * x + ear.shadowCoeff * ear.shadow;
            ear.back = (1.0f - backCoeff) * x + backCoeff * ear.back;
            x = x - 0.55f * behind * (x - ear.back);
            ear.top = (1.0f - topCoeff) * x + topCoeff * ear.top;
            x = x + 0.4f * above * (x - ear.top);
            x = ear.air = (1.0f - airCoeff) * x + airCoeff * ear.air;

            out[i] += x * ear.gain;
        }
    }
}

void SpatialPanner::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& buffer = *fc.destBuffer;
    const int channels = juce::jmin (2, buffer.getNumChannels());

    if (channels == 0 || scratch.getNumSamples() == 0)
        return;

    const float az = azimuth->getCurrentValue(), el = elevation->getCurrentValue(), dist = distance->getCurrentValue();
    const float spread = width->getCurrentValue() * 30.0f;   // a stereo source's halves, up to 30 degrees either side

    // In pieces the size it was prepared for (a bigger block would otherwise go through unplaced).
    for (int done = 0; done < fc.bufferNumSamples;)
    {
        const int n = juce::jmin (fc.bufferNumSamples - done, scratch.getNumSamples());
        const int start = fc.bufferStartSample + done;

        // The inputs, kept before the buffer is overwritten.
        for (int ch = 0; ch < channels; ++ch)
            scratch.copyFrom (ch, 0, buffer, ch, start, n);

        buffer.clear (start, n);
        float* left = buffer.getWritePointer (0, start);
        float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1, start) : left;

        if (channels == 1)
        {
            renderSource (sources[0], scratch.getReadPointer (0), left, right, n, sampleRate, az, el, dist);
        }
        else
        {
            // Each half at its own position; at half level so a centred stereo track stays as loud.
            juce::FloatVectorOperations::multiply (scratch.getWritePointer (0), 0.5f, n);
            juce::FloatVectorOperations::multiply (scratch.getWritePointer (1), 0.5f, n);
            renderSource (sources[0], scratch.getReadPointer (0), left, right, n, sampleRate, az - spread, el, dist);
            renderSource (sources[1], scratch.getReadPointer (1), left, right, n, sampleRate, az + spread, el, dist);
        }

        done += n;
    }
}

juce::String SpatialPanner::test()
{
    // Noise from a few positions: the level and arrival time at each ear.
    juce::String r;
    const double rate = 48000.0;
    const int n = 48000;
    juce::Random rng (3);
    std::vector<float> noise ((size_t) n);

    for (auto& v : noise)
        v = rng.nextFloat() * 2.0f - 1.0f;

    struct Place { const char* name; float az, el, dist; };

    for (auto& p : { Place { "front", 0, 0, 1 }, Place { "90 right", 90, 0, 1 }, Place { "90 left", -90, 0, 1 }, Place { "behind", 180, 0, 1 },
                     Place { "above", 0, 80, 1 }, Place { "front, 4 m", 0, 0, 4 } })
    {
        Source s;
        std::vector<float> l ((size_t) n, 0.0f), rr ((size_t) n, 0.0f);
        renderSource (s, noise.data(), l.data(), rr.data(), n, rate, p.az, p.el, p.dist);

        auto rms = [&] (const std::vector<float>& x) { double e = 0; for (int i = 4800; i < n; ++i) e += x[(size_t) i] * x[(size_t) i]; return std::sqrt (e / (n - 4800)); };
        auto lagOf = [&] (const std::vector<float>& x)   // the delay (samples) that best lines up with the source
        {
            int best = 0;
            double bestC = -1e9;

            for (int lag = 0; lag < 48; ++lag)
            {
                double c = 0;
                for (int i = 4800; i < 24000; ++i) c += x[(size_t) i] * noise[(size_t) (i - lag)];
                if (c > bestC) { bestC = c; best = lag; }
            }

            return best;
        };

        // Brightness: how much is above 5 kHz (the difference from a 5 kHz low-pass).
        auto bright = [&] (const std::vector<float>& x)
        {
            const float c = onePoleCoeff (5000.0f, rate);
            float y = 0;
            double e = 0;
            for (int i = 0; i < n; ++i) { y = (1 - c) * x[(size_t) i] + c * y; if (i >= 4800) e += (x[(size_t) i] - y) * (x[(size_t) i] - y); }
            return std::sqrt (e / (n - 4800));
        };

        r << juce::String (p.name).paddedRight (' ', 11)
          << " L " << juce::String (juce::Decibels::gainToDecibels (rms (l)), 1) << " dB, R " << juce::String (juce::Decibels::gainToDecibels (rms (rr)), 1)
          << " dB; arrival L " << lagOf (l) << " R " << lagOf (rr) << " samples; above 5 kHz L "
          << juce::String (juce::Decibels::gainToDecibels (bright (l)), 1) << " dB" << juce::newLine;
    }

    return r;
}

//==============================================================================
namespace
{
    // The view from above: the head in the middle, the source a dot to drag
    // (round it: direction; out from it: distance), Height on the right.
    class PannerEditor : public te::Plugin::EditorComponent,
                         private juce::Timer
    {
    public:
        explicit PannerEditor (SpatialPanner& p) : plugin (p)
        {
            look = HardwareStyle::makeLook (HardwareStyle::Look::Finish::anodised, HardwareStyle::Look::Knob::machined, false);
            knobs.look = look;
            knobs.accent = accent;

            for (auto* s : { &heightSlider, &widthKnob })
            {
                s->setLookAndFeel (&knobs);
                s->setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
                addAndMakeVisible (s);
            }

            heightSlider.setSliderStyle (juce::Slider::LinearVertical);
            heightSlider.setRange (-40.0, 90.0);
            heightSlider.setDoubleClickReturnValue (true, 0.0);
            heightSlider.onValueChange = [this] { plugin.elevation->setParameter ((float) heightSlider.getValue(), juce::sendNotification); };
            heightSlider.setColour (juce::Slider::trackColourId, accent);

            widthKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            widthKnob.setRange (0.0, 1.0);
            widthKnob.setName ("Width");
            widthKnob.setDoubleClickReturnValue (true, 0.5);
            widthKnob.onValueChange = [this] { plugin.width->setParameter ((float) widthKnob.getValue(), juce::sendNotification); };

            setSize (560, 420);
            startTimerHz (20);
        }

        ~PannerEditor() override
        {
            heightSlider.setLookAndFeel (nullptr);
            widthKnob.setLookAndFeel (nullptr);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), look);
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight), "3D Panner",
                                          "ToneMatic  /  binaural, for headphones", accent, look);

            const auto r = field.toFloat();
            HardwareStyle::drawDisplayWindow (g, r, juce::Colour (0xff0d0f11));
            const auto c = r.getCentre();
            const float radius = r.getWidth() * 0.5f - 14.0f;

            // Distance rings (1, 3, 10 m) and the four directions.
            g.setColour (juce::Colours::white.withAlpha (0.08f));

            for (float m : { 1.0f, 3.0f, 10.0f })
                g.drawEllipse (juce::Rectangle<float> (radiusFor (m, radius) * 2.0f, radiusFor (m, radius) * 2.0f).withCentre (c), 1.0f);

            g.drawLine (c.x - radius, c.y, c.x + radius, c.y, 1.0f);
            g.drawLine (c.x, c.y - radius, c.x, c.y + radius, 1.0f);
            g.setColour (juce::Colour (0xff9da0a6));
            g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText ("FRONT", juce::Rectangle<float> (60.0f, 14.0f).withCentre ({ c.x, r.getY() + 9.0f }), juce::Justification::centred);
            g.drawText ("BEHIND", juce::Rectangle<float> (60.0f, 14.0f).withCentre ({ c.x, r.getBottom() - 9.0f }), juce::Justification::centred);
            g.drawText ("L", juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ r.getX() + 9.0f, c.y }), juce::Justification::centred);
            g.drawText ("R", juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ r.getRight() - 9.0f, c.y }), juce::Justification::centred);

            // The head, nose forward.
            g.setColour (juce::Colour (0xff3a3d42));
            g.fillEllipse (juce::Rectangle<float> (26.0f, 30.0f).withCentre (c));
            juce::Path nose;
            nose.addTriangle (c.x - 5.0f, c.y - 13.0f, c.x + 5.0f, c.y - 13.0f, c.x, c.y - 21.0f);
            g.fillPath (nose);

            // The source; a stereo track's two halves either side of it.
            const float az = plugin.azimuth->getCurrentValue(), dist = plugin.distance->getCurrentValue();
            const float spread = plugin.width->getCurrentValue() * 30.0f;
            const auto p = pointFor (az, dist, c, radius);
            g.setColour (accent.withAlpha (0.35f));

            for (float s : { -spread, spread })
                g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (pointFor (az + s, dist, c, radius)));

            const float size = 18.0f + 10.0f * juce::jlimit (0.0f, 1.0f, plugin.elevation->getCurrentValue() / 90.0f);   // (higher: nearer the eye)
            g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.5f), p.x, p.y, accent.withAlpha (0.0f), p.x + size * 1.4f, p.y, true));
            g.fillEllipse (juce::Rectangle<float> (size * 2.8f, size * 2.8f).withCentre (p));
            g.setColour (accent);
            g.fillEllipse (juce::Rectangle<float> (size, size).withCentre (p));

            // Readouts and captions.
            g.setColour (look.ink);
            g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
            auto info = side.withTrimmedTop (232);
            g.drawText ("DIRECTION  " + plugin.azimuth->getCurrentValueAsString(), info.removeFromTop (20), juce::Justification::centredLeft);
            g.drawText ("HEIGHT  " + plugin.elevation->getCurrentValueAsString(), info.removeFromTop (20), juce::Justification::centredLeft);
            g.drawText ("DISTANCE  " + plugin.distance->getCurrentValueAsString(), info.removeFromTop (20), juce::Justification::centredLeft);
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText ("HEIGHT", heightSlider.getBounds().withY (heightSlider.getBottom()).withHeight (14), juce::Justification::centred);
            g.drawText ("WIDTH", widthKnob.getBounds().withY (widthKnob.getBottom()).withHeight (14), juce::Justification::centred);
            g.setColour (look.ink.withAlpha (0.6f));
            g.setFont (juce::FontOptions (11.0f));
            g.drawFittedText ("Drag the sound around the head. Listen on headphones.", info.withTrimmedTop (8), juce::Justification::topLeft, 3);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 12).withTrimmedTop (HardwareStyle::panelHeaderHeight);
            field = r.removeFromLeft (r.getHeight()).reduced (2);
            r.removeFromLeft (20);
            side = r;
            auto sliders = r.removeFromTop (210);
            heightSlider.setBounds (sliders.removeFromLeft (60).withTrimmedBottom (18));
            widthKnob.setBounds (sliders.removeFromTop (90).withSizeKeepingCentre (80, 80));
        }

        void mouseDown (const juce::MouseEvent& e) override   { if (field.contains (e.getPosition())) { dragging = true; moveTo (e.position); } }
        void mouseDrag (const juce::MouseEvent& e) override   { if (dragging) moveTo (e.position); }
        void mouseUp (const juce::MouseEvent&) override       { dragging = false; }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (field.contains (e.getPosition()))   // back to the front, 1 m
            {
                plugin.azimuth->setParameter (0.0f, juce::sendNotification);
                plugin.distance->setParameter (1.0f, juce::sendNotification);
            }
        }

    private:
        SpatialPanner& plugin;
        HardwareStyle::Look look;
        HardwareStyle::KnobLookAndFeel knobs;
        juce::Slider heightSlider, widthKnob;
        juce::Rectangle<int> field, side;
        bool dragging = false;
        const juce::Colour accent { 0xff58a6f5 };

        // Distance on a log scale: 0.3 m at the head, 10 m at the edge.
        static float radiusFor (float metres, float radius)
        {
            return radius * (std::log (juce::jlimit (0.3f, 10.0f, metres) / 0.3f) / std::log (10.0f / 0.3f)) * 0.9f + radius * 0.1f;
        }

        static juce::Point<float> pointFor (float azimuthDegrees, float metres, juce::Point<float> c, float radius)
        {
            const float a = juce::degreesToRadians (azimuthDegrees), rr = radiusFor (metres, radius);
            return { c.x + rr * std::sin (a), c.y - rr * std::cos (a) };
        }

        void moveTo (juce::Point<float> p)
        {
            const auto r = field.toFloat();
            const auto c = r.getCentre();
            const float radius = r.getWidth() * 0.5f - 14.0f;
            const auto d = p - c;
            const float az = juce::radiansToDegrees (std::atan2 (d.x, -d.y));
            const float frac = juce::jlimit (0.0f, 1.0f, (d.getDistanceFromOrigin() - radius * 0.1f) / (radius * 0.9f));
            const float metres = 0.3f * std::pow (10.0f / 0.3f, frac);
            plugin.azimuth->setParameter (az, juce::sendNotification);
            plugin.distance->setParameter (metres, juce::sendNotification);
            repaint();
        }

        void timerCallback() override
        {
            if (! heightSlider.isMouseButtonDown())
                heightSlider.setValue (plugin.elevation->getCurrentValue(), juce::dontSendNotification);

            if (! widthKnob.isMouseButtonDown())
                widthKnob.setValue (plugin.width->getCurrentValue(), juce::dontSendNotification);

            repaint();
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> SpatialPanner::createEditor()
{
    return std::make_unique<PannerEditor> (*this);
}
