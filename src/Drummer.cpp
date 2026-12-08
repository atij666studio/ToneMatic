#include "Drummer.h"
#include "DrumKit.h"
#include "DrumKitLibrary.h"
#include "ClipTools.h"
#include "EngineHelpers.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

namespace Drummer
{
namespace
{
    // General MIDI drum notes.
    enum Drum { kick = 36, rim = 37, snare = 38, clap = 39, lowTom = 41, closedHat = 42, midTom = 45, openHat = 46,
                highTom = 48, crash = 49, ride = 51 };

    const juce::Identifier drummerId { "DRUMMER" };

    struct Hit
    {
        double step;    // in grid steps from the bar's start
        int note;
        float vel;      // 0..1 of the bar's dynamic
    };

    using Bar = std::vector<Hit>;

    bool isSnareLike (int note)   { return note == snare || note == clap || note == rim; }

    // One bar of the style's groove on a grid of `steps` (16 sixteenths, or
    // 12 triplet eighths for the shuffle).
    Bar groove (Style s, float c, float l, bool useRide, juce::Random& rng)
    {
        Bar b;
        auto add = [&b] (double step, int note, float vel) { b.push_back ({ step, note, vel }); };
        auto chance = [&rng] (float p) { return rng.nextFloat() < p; };
        const int keeper = useRide ? ride : closedHat;

        auto eighths = [&] (float on, float off) { for (int i = 0; i < 16; i += 2) add (i, keeper, i % 4 == 0 ? on : off); };
        auto sixteenths = [&] (float on, float off) { for (int i = 0; i < 16; ++i) add (i, keeper, i % 2 == 0 ? on : off); };

        switch (s)
        {
            case Style::rock:
                if (c < 0.6f) eighths (0.85f, 0.6f); else sixteenths (0.8f, 0.45f);
                add (0, kick, 1.0f); add (8, kick, 0.9f);
                if (c > 0.3f) add (10, kick, 0.8f);
                if (c > 0.6f && chance (0.7f)) add (3, kick, 0.7f);
                if (c > 0.75f) add (14, kick, 0.75f);
                add (4, snare, 0.95f); add (12, snare, 1.0f);
                if (c > 0.55f) { if (chance (0.6f)) add (7, snare, 0.28f); if (chance (0.5f)) add (15, snare, 0.25f); }
                break;

            case Style::metal:
                if (c < 0.35f)
                {
                    eighths (0.85f, 0.65f);
                    add (0, kick, 1.0f); add (8, kick, 0.95f); add (10, kick, 0.9f);
                }
                else
                {
                    for (int i = 0; i < 16; i += (c > 0.7f ? 1 : 2))
                        add (i, kick, i % 4 == 0 ? 1.0f : 0.85f);

                    if (l > 0.75f) for (int i = 0; i < 16; i += 4) add (i, crash, 0.8f);
                    else           for (int i = 0; i < 16; i += 2) add (i, useRide ? ride : closedHat, 0.8f);
                }
                add (4, snare, 1.0f); add (12, snare, 1.0f);
                break;

            case Style::pop:
                if (c > 0.3f) sixteenths (0.6f, 0.4f); else eighths (0.65f, 0.5f);
                add (0, kick, 1.0f); add (8, kick, 0.9f);
                if (c > 0.4f) add (6, kick, 0.75f);
                if (c > 0.7f) add (11, kick, 0.7f);
                add (4, snare, 0.9f); add (12, snare, 0.95f);
                if (l > 0.7f) { add (4, clap, 0.8f); add (12, clap, 0.85f); }
                break;

            case Style::funk:
                for (int i = 0; i < 16; ++i)
                {
                    const bool open = c > 0.45f && (i == 7 || i == 15) && ! useRide;
                    add (i, open ? openHat : keeper, i % 4 == 0 ? 0.8f : i % 2 == 0 ? 0.6f : 0.4f);
                }
                add (0, kick, 1.0f); add (10, kick, 0.85f);
                if (c > 0.2f) add (3, kick, 0.7f);
                if (c > 0.5f) add (7, kick, 0.65f);
                add (4, snare, 1.0f); add (12, snare, 1.0f);
                for (int g : { 2, 6, 9, 14 })
                    if (rng.nextFloat() < c * 1.2f)
                        add (g, snare, 0.22f + 0.1f * rng.nextFloat());
                break;

            case Style::hipHop:
                if (c < 0.5f) eighths (0.75f, 0.55f); else sixteenths (0.7f, 0.4f);
                add (0, kick, 1.0f); add (7, kick, 0.8f); add (10, kick, 0.85f);
                if (c > 0.3f) add (3, kick, 0.6f);
                if (c > 0.6f) add (13, kick, 0.7f);
                add (4, snare, 1.0f); add (12, snare, 1.0f);
                break;

            case Style::shuffle:   // 12 triplet eighths
                for (int beat = 0; beat < 4; ++beat)
                {
                    add (beat * 3, keeper, beat % 2 == 0 ? 0.85f : 0.7f);
                    add (beat * 3 + 2, keeper, 0.5f);
                }
                add (0, kick, 1.0f); add (6, kick, 0.9f);
                if (c > 0.5f) add (8, kick, 0.65f);
                add (3, snare, 0.95f); add (9, snare, 1.0f);
                if (c > 0.5f) { if (chance (0.7f)) add (5, snare, 0.25f); if (chance (0.7f)) add (11, snare, 0.25f); }
                break;

            case Style::punk:
                for (int i = 0; i < 16; i += 2)
                    add (i, l > 0.7f && ! useRide ? openHat : keeper, 0.85f);
                add (0, kick, 1.0f); add (8, kick, 1.0f);
                if (c > 0.5f) { add (6, kick, 0.9f); add (14, kick, 0.9f); }
                if (c > 0.8f) { add (2, kick, 0.85f); add (10, kick, 0.85f); }
                add (4, snare, 1.0f); add (12, snare, 1.0f);
                break;

            case Style::ballad:
                eighths (0.55f, 0.4f);
                if (c > 0.6f) for (int i = 1; i < 16; i += 2) add (i, keeper, 0.28f);
                add (0, kick, 0.9f);
                if (c > 0.4f) add (10, kick, 0.7f);
                if (c > 0.75f) add (14, kick, 0.55f);
                add (8, l < 0.35f ? rim : snare, 0.9f);
                break;

            case Style::disco:
                for (int i = 0; i < 16; i += 4) add (i, kick, 1.0f);
                for (int i = 0; i < 16; i += 4) add (i, keeper, 0.6f);
                for (int i = 2; i < 16; i += 4) add (i, useRide ? ride : openHat, 0.8f);
                if (c > 0.5f) for (int i = 1; i < 16; i += 2) add (i, closedHat, 0.35f);
                add (4, snare, 0.95f); add (12, snare, 0.95f);
                if (l > 0.7f) { add (4, clap, 0.8f); add (12, clap, 0.8f); }
                break;

            case Style::reggae:   // one drop
                eighths (0.65f, 0.5f);
                if (c > 0.5f) for (int i = 1; i < 16; i += 2) add (i, keeper, 0.3f);
                add (8, kick, 1.0f);
                add (8, rim, 0.9f);
                if (c > 0.7f) add (14, rim, 0.5f);
                break;

            case Style::numStyles:
                break;
        }

        return b;
    }

    // A fill over the end of the bar: snare and toms down the kit, building up.
    Bar fill (float fills, float c, int stepsPerBar, int stepsPerBeat, juce::Random& rng, double& fillStart)
    {
        Bar b;
        const int beats = fills > 0.66f ? 2 : fills > 0.33f ? 1 : 0;
        const int length = beats == 0 ? stepsPerBeat / 2 : beats * stepsPerBeat;
        fillStart = stepsPerBar - length;
        const int drums[] = { snare, snare, highTom, highTom, midTom, midTom, lowTom, lowTom };

        for (int i = 0; i < length; ++i)
        {
            // Busier with complexity: every step, or every other one.
            if (c < 0.4f && i % 2 == 1 && rng.nextFloat() < 0.7f)
                continue;

            const int drum = drums[juce::jlimit (0, 7, i * 8 / juce::jmax (1, length))];
            b.push_back ({ fillStart + i, drum, 0.65f + 0.35f * (float) i / (float) juce::jmax (1, length - 1) });

            if (c > 0.6f && i % stepsPerBeat == 0)
                b.push_back ({ fillStart + i, kick, 0.8f });
        }

        return b;
    }

    std::vector<double> followHits (te::Edit& edit, const juce::String& trackId)
    {
        std::vector<double> times;

        for (auto* t : te::getAudioTracks (edit))
        {
            if (t->itemID.toString() != trackId)
                continue;

            times = ClipTools::getTrackTransients (*t);

            for (auto* clip : t->getClips())
                if (auto* midi = dynamic_cast<te::MidiClip*> (clip))
                    for (auto* n : midi->getSequence().getNotes())
                        times.push_back (edit.tempoSequence.toTime (midi->getContentStartBeat() + toDuration (n->getStartBeat())).inSeconds());
        }

        std::sort (times.begin(), times.end());
        return times;
    }
}

//==============================================================================
const juce::StringArray& styleNames()
{
    static const juce::StringArray names { "Rock", "Metal", "Pop", "Funk", "Hip-Hop", "Shuffle", "Punk", "Ballad", "Disco", "Reggae" };
    return names;
}

void Settings::writeTo (juce::ValueTree& clipState, juce::UndoManager* um) const
{
    auto v = clipState.getOrCreateChildWithName (drummerId, um);
    v.setProperty ("style", (int) style, um);
    v.setProperty ("complexity", complexity, um);
    v.setProperty ("loudness", loudness, um);
    v.setProperty ("fills", fills, um);
    v.setProperty ("swing", swing, um);
    v.setProperty ("ride", ride, um);
    v.setProperty ("halfTime", halfTime, um);
    v.setProperty ("fillEvery", fillEvery, um);
    v.setProperty ("variation", variation, um);
    v.setProperty ("follow", followTrack, um);
    v.setProperty ("kit", kit, um);
}

Settings Settings::readFrom (const juce::ValueTree& clipState)
{
    Settings s;
    auto v = clipState.getChildWithName (drummerId);

    if (! v.isValid())
        return s;

    s.style = (Style) juce::jlimit (0, (int) Style::numStyles - 1, (int) v.getProperty ("style", 0));
    s.complexity = v.getProperty ("complexity", s.complexity);
    s.loudness = v.getProperty ("loudness", s.loudness);
    s.fills = v.getProperty ("fills", s.fills);
    s.swing = v.getProperty ("swing", s.swing);
    s.ride = v.getProperty ("ride", s.ride);
    s.halfTime = v.getProperty ("halfTime", s.halfTime);
    s.fillEvery = (int) v.getProperty ("fillEvery", s.fillEvery) == 8 ? 8 : 4;
    s.variation = v.getProperty ("variation", s.variation);
    s.followTrack = v.getProperty ("follow").toString();
    s.kit = v.getProperty ("kit", -1);
    return s;
}

int kitForStyle (Style s)
{
    // Studio Rock, Metal, Pop, Funk, Hip-Hop 808, Vintage, Punk, Ballad, Disco, Reggae (kit 0 is Classic).
    return juce::jlimit (1, DrumKit::numKits - 1, (int) s + 1);
}

te::MidiClip* findRegion (te::Track& track)
{
    if (auto* ct = dynamic_cast<te::ClipTrack*> (&track))
        for (auto* c : ct->getClips())
            if (isDrummerClip (*c))
                return dynamic_cast<te::MidiClip*> (c);

    return nullptr;
}

namespace
{
    const juce::Colour kitAmber (0xffffb02e);

    // One drum's pad: a rubber pad with the drum's name and its sample under
    // it. Click to hear it; drop an audio file on it to make it yours;
    // right-click for Load Sample / back to the kit's own.
    class DrumPad : public juce::Component,
                    public juce::FileDragAndDropTarget,
                    public juce::SettableTooltipClient
    {
    public:
        DrumPad (const DrumKit::Drum& d) : drum (d)
        {
            setTooltip (juce::String (d.name) + ": click to hear it, drop a sample of your own on it (WAV, AIFF, FLAC...), right-click for more");
        }

        std::function<void (int note)> onHit;
        std::function<void (int note, const juce::File&)> onSample;
        std::function<void (int note)> onMenu;

        void setSample (const juce::String& name, bool own)
        {
            if (name != sampleName || own != isOwn)
            {
                sampleName = name;
                isOwn = own;
                repaint();
            }
        }

        void flash()   { lit = 6; repaint(); }
        void tick()    { if (lit > 0 && --lit == 0) repaint(); }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (3.0f);

            // The pad: sunk into the panel, soft rubber, lit when struck or a file's over it.
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.fillRoundedRectangle (r.translated (0.0f, 1.5f), 7.0f);
            const auto base = juce::Colour (0xff2c2e33);
            g.setGradientFill (juce::ColourGradient (base.brighter (pressed ? 0.0f : 0.12f), 0.0f, r.getY(), base.darker (0.5f), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 7.0f);

            if (lit > 0 || dragOver)
            {
                g.setGradientFill (juce::ColourGradient (kitAmber.withAlpha (dragOver ? 0.45f : 0.08f * (float) lit), r.getCentreX(), r.getCentreY(),
                                                         kitAmber.withAlpha (0.0f), r.getRight(), r.getBottom(), true));
                g.fillRoundedRectangle (r, 7.0f);
            }

            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.drawRoundedRectangle (r.reduced (1.0f), 6.0f, 1.0f);
            g.setColour (juce::Colours::black.withAlpha (0.8f));
            g.drawRoundedRectangle (r, 7.0f, 1.0f);

            auto inner = r.reduced (8.0f, 6.0f);
            auto led = inner.removeFromTop (8.0f).removeFromRight (8.0f);
            g.setColour (isOwn ? kitAmber : juce::Colour (0xff3a2a14));
            g.fillEllipse (led);

            if (isOwn)
            {
                g.setColour (kitAmber.withAlpha (0.3f));
                g.fillEllipse (led.expanded (3.0f));
            }

            g.setColour (juce::Colour (0xffe8e6df));
            g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)).withExtraKerningFactor (0.04f));
            g.drawFittedText (juce::String (drum.name).toUpperCase(), inner.removeFromTop (20.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);

            auto window = inner.removeFromBottom (18.0f);
            HardwareStyle::drawDisplayWindow (g, window, juce::Colour (0xff0b0c0d));
            g.setColour (isOwn ? kitAmber : kitAmber.withAlpha (0.55f));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
            g.drawFittedText (sampleName, window.reduced (5.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.6f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (onMenu) onMenu (drum.note);
                return;
            }

            pressed = true;
            flash();

            if (onHit) onHit (drum.note);
        }

        void mouseUp (const juce::MouseEvent&) override   { pressed = false; repaint(); }

        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            return files.size() == 1 && juce::File (files[0]).hasFileExtension ("wav;wave;aif;aiff;flac;ogg;mp3");
        }

        void fileDragEnter (const juce::StringArray&, int, int) override   { dragOver = true; repaint(); }
        void fileDragExit (const juce::StringArray&) override              { dragOver = false; repaint(); }

        void filesDropped (const juce::StringArray& files, int, int) override
        {
            dragOver = false;
            repaint();

            if (onSample && ! files.isEmpty())
                onSample (drum.note, juce::File (files[0]));
        }

        const DrumKit::Drum& drum;

    private:
        juce::String sampleName;
        bool isOwn = false, dragOver = false, pressed = false;
        int lit = 0;
    };

    class KitEditor : public te::Plugin::EditorComponent,
                      private juce::Timer
    {
    public:
        explicit KitEditor (te::Plugin& p) : plugin (&p)
        {
            look = HardwareStyle::makeLook (HardwareStyle::Look::Finish::charcoal, HardwareStyle::Look::Knob::machined, true);

            if (auto* sampler = getSampler(); sampler != nullptr && sampler->getNumSounds() == 0)   // (a bare Drum Kit: its kit's drums)
                DrumKit::loadKit (*sampler, DrumKit::getKit (*sampler));

            for (int k = 0; k < DrumKit::numKits; ++k)
            {
                auto* b = kitButtons.add (new juce::TextButton (DrumKit::kits[k].name));
                b->setLookAndFeel (&keys);
                b->getProperties().set ("ledColour", (juce::int64) kitAmber.getARGB());
                b->onClick = [this, k]
                {
                    if (auto* sampler = getSampler())
                    {
                        sampler->edit.getUndoManager().beginNewTransaction ("Drum Kit");
                        keepKitOnRegion (k);
                        DrumKit::loadKit (*sampler, k);
                        refresh();
                    }
                };
                addAndMakeVisible (b);
            }

            for (auto& d : DrumKit::drums)
            {
                auto* pad = pads.add (new DrumPad (d));
                pad->onHit = [this] (int note) { hit (note); };
                pad->onSample = [this] (int note, const juce::File& f) { useSample (note, f); };
                pad->onMenu = [this] (int note) { showPadMenu (note); };
                addAndMakeVisible (pad);
            }

            for (auto* b : { &folderButton, &myKitsButton, &saveButton, &drummerButton, &downloadButton })
            {
                b->setLookAndFeel (&keys);
                addAndMakeVisible (b);
            }

            folderButton.setTooltip ("A folder of your own samples onto the drums their names fit (kick, snare, hat, tom...)");
            folderButton.onClick = [this] { chooseFolder(); };
            myKitsButton.setTooltip ("Kits you've saved -- load one onto this track");
            myKitsButton.onClick = [this] { showMyKitsMenu(); };
            saveButton.setTooltip ("Save these drums as a kit of your own, to load on any track");
            saveButton.onClick = [this] { saveKit(); };

            downloadButton.onClick = [this]
            {
                juce::Component::SafePointer<KitEditor> sp (this);
                DrumKitLibrary::installAllAsync ([sp] (const juce::String& error)
                {
                    if (error.isNotEmpty())
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Recorded drum kits", error);

                    if (sp != nullptr)
                        if (auto* sampler = sp->getSampler())
                            DrumKit::loadKit (*sampler, DrumKit::getKit (*sampler));
                });
            };

            drummerButton.onClick = [this]
            {
                if (auto* track = plugin != nullptr ? plugin->getOwnerTrack() : nullptr)
                    if (auto* region = findRegion (*track))
                        showEditor (*region);
            };

            setSize (700, 560);
            refresh();
            startTimerHz (20);
        }

        ~KitEditor() override
        {
            if (auto* sampler = getSampler())
                sampler->playNotes ({});

            for (auto* b : kitButtons) b->setLookAndFeel (nullptr);

            for (auto* b : { &folderButton, &myKitsButton, &saveButton, &drummerButton, &downloadButton })
                b->setLookAndFeel (nullptr);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), look);
            const bool own = plugin != nullptr && plugin->state[DrumKit::kitSourceProperty].toString() == "user";
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight), "Drum Kit",
                                          own ? "ToneMatic  /  with your own samples" : "ToneMatic  /  pick a kit, or drop your own samples on the pads",
                                          kitAmber, look);

            g.setColour (look.ink.withAlpha (0.8f));
            g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)).withExtraKerningFactor (0.2f));
            g.drawText ("KITS", kitsCaption, juce::Justification::centredLeft);
            g.drawText ("PADS  -  CLICK TO HEAR, DROP A SAMPLE ON ONE TO MAKE IT YOURS", padsCaption, juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24 + (int) HardwareStyle::woodCheekWidth, 0).withTrimmedTop (HardwareStyle::panelHeaderHeight + 10);
            r.removeFromBottom (16);

            auto bottom = r.removeFromBottom (32);
            const int bw = bottom.getWidth() / 5;

            for (auto* b : { &folderButton, &myKitsButton, &saveButton, &drummerButton, &downloadButton })
                b->setBounds (bottom.removeFromLeft (bw).reduced (3, 0));

            r.removeFromBottom (12);

            kitsCaption = r.removeFromTop (14);
            auto kitsArea = r.removeFromTop (114);
            const int kitCols = 4, kitRows = (kitButtons.size() + kitCols - 1) / kitCols;

            for (int i = 0; i < kitButtons.size(); ++i)
                kitButtons[i]->setBounds (kitsArea.getX() + (i % kitCols) * (kitsArea.getWidth() / kitCols), kitsArea.getY() + (i / kitCols) * (kitsArea.getHeight() / kitRows),
                                          kitsArea.getWidth() / kitCols - 6, kitsArea.getHeight() / kitRows - 6);

            r.removeFromTop (12);
            padsCaption = r.removeFromTop (14);
            r.removeFromTop (4);
            const int padCols = 6, padRows = 2;

            for (int i = 0; i < pads.size(); ++i)
                pads[i]->setBounds (r.getX() + (i % padCols) * (r.getWidth() / padCols), r.getY() + (i / padCols) * (r.getHeight() / padRows),
                                    r.getWidth() / padCols, r.getHeight() / padRows);
        }

    private:
        te::Plugin::Ptr plugin;
        HardwareStyle::Look look;
        HardwareStyle::KeysLookAndFeel keys;
        juce::OwnedArray<juce::TextButton> kitButtons;
        juce::OwnedArray<DrumPad> pads;
        juce::TextButton folderButton { "Load Folder..." }, myKitsButton { "My Kits..." }, saveButton { "Save as My Kit..." },
                         drummerButton { "Open Drummer..." }, downloadButton { "Get Recorded Kits" };
        juce::Rectangle<int> kitsCaption, padsCaption;
        std::unique_ptr<juce::FileChooser> chooser;
        int releaseIn = 0, refreshIn = 0;

        te::SamplerPlugin* getSampler() const   { return dynamic_cast<te::SamplerPlugin*> (plugin.get()); }

        // A Drummer region keeps this kit (else its style would put its own back).
        void keepKitOnRegion (int kit)
        {
            if (auto* sampler = getSampler())
                if (auto* track = plugin->getOwnerTrack())
                    if (auto* region = findRegion (*track))
                    {
                        auto s = Settings::readFrom (region->state);

                        if (s.kit != kit)
                        {
                            s.kit = kit;
                            s.writeTo (region->state, &sampler->edit.getUndoManager());
                        }
                    }
        }

        void hit (int note)
        {
            if (auto* sampler = getSampler())
            {
                juce::BigInteger keysDown;
                keysDown.setBit (note);
                sampler->playNotes (keysDown);
                releaseIn = 3;
            }
        }

        void useSample (int note, const juce::File& f)
        {
            if (auto* sampler = getSampler())
            {
                sampler->edit.getUndoManager().beginNewTransaction ("Drum Sample");

                if (auto error = DrumKitLibrary::setDrumSample (*sampler, note, f); error.isNotEmpty())
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Drum Kit", error);
                    return;
                }

                keepKitOnRegion (DrumKit::getKit (*sampler));
                refresh();

                for (auto* pad : pads)
                    if (pad->drum.note == note)
                        pad->flash();

                hit (note);
            }
        }

        void showPadMenu (int note)
        {
            auto* sampler = getSampler();

            if (sampler == nullptr)
                return;

            const auto file = DrumKitLibrary::getDrumFile (*sampler, note);
            juce::PopupMenu m;
            m.addSectionHeader (DrumKit::getDrumName (note));
            m.addItem ("Load Sample...", [this, note] { chooseSample (note); });
            m.addItem ("Back to the Kit's Own", DrumKitLibrary::isOwnSample (file), false, [this, note]
            {
                if (auto* s = getSampler())
                {
                    DrumKitLibrary::resetDrum (*s, note);
                    refresh();
                }
            });
            m.addSeparator();
            m.addItem ("Show the Sample in Explorer", file.existsAsFile(), false, [file] { file.revealToUser(); });
            m.showMenuAsync (juce::PopupMenu::Options());
        }

        void chooseSample (int note)
        {
            chooser = std::make_unique<juce::FileChooser> ("A sample for the " + DrumKit::getDrumName (note), juce::File(), DrumKitLibrary::audioWildcard());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [sp = juce::Component::SafePointer<KitEditor> (this), note] (const juce::FileChooser& fc)
            {
                if (sp != nullptr && fc.getResult().existsAsFile())
                    sp->useSample (note, fc.getResult());
            });
        }

        void loadFolderOnto (const juce::File& folder)
        {
            if (auto* sampler = getSampler())
            {
                sampler->edit.getUndoManager().beginNewTransaction ("Drum Samples");
                juce::String report;
                const int n = DrumKitLibrary::loadFolder (*sampler, folder, &report);

                if (n == 0)
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Drum Kit",
                        "No samples in " + folder.getFileName() + " were named like drums.\n\n"
                        "Name them kick, snare, rim, clap, closed hat, open hat, high / mid / low tom, crash, ride, cowbell "
                        "(BD, SD, HH, OH work too) -- or drop each one on its pad.");
                    return;
                }

                keepKitOnRegion (DrumKit::getKit (*sampler));
                refresh();
            }
        }

        void chooseFolder()
        {
            chooser = std::make_unique<juce::FileChooser> ("A folder of drum samples", juce::File());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                  [sp = juce::Component::SafePointer<KitEditor> (this)] (const juce::FileChooser& fc)
            {
                if (sp != nullptr && fc.getResult().isDirectory())
                    sp->loadFolderOnto (fc.getResult());
            });
        }

        void showMyKitsMenu()
        {
            juce::PopupMenu m;
            const auto kits = DrumKitLibrary::getMyKits();

            for (auto& folder : kits)
                m.addItem (folder.getFileName(), [this, folder] { loadFolderOnto (folder); });

            if (kits.isEmpty())
                m.addItem ("(none yet: put your samples on the pads, then Save as My Kit)", false, false, [] {});

            m.addSeparator();
            m.addItem ("Open the My Kits Folder", []
            {
                DrumKitLibrary::getMyKitsFolder().createDirectory();
                DrumKitLibrary::getMyKitsFolder().startAsProcess();
            });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (myKitsButton));
        }

        void saveKit()
        {
            auto* w = new juce::AlertWindow ("Save as My Kit", "These drums, under a name -- then load them on any track from My Kits.",
                                             juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", "My Kit", "Name");
            w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp = juce::Component::SafePointer<KitEditor> (this)] (int result)
            {
                if (sp == nullptr || result != 1)
                    return;

                if (auto* sampler = sp->getSampler())
                    if (auto error = DrumKitLibrary::saveMyKit (*sampler, w->getTextEditorContents ("name")); error.isNotEmpty())
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save as My Kit", error);
            }), true);
        }

        void refresh()
        {
            auto* sampler = getSampler();
            const int current = sampler != nullptr ? DrumKit::getKit (*sampler) : 0;

            for (int i = 0; i < kitButtons.size(); ++i)
            {
                kitButtons[i]->getProperties().set ("lit", i == current);
                kitButtons[i]->repaint();
            }

            if (sampler != nullptr)
                for (auto* pad : pads)
                {
                    const auto file = DrumKitLibrary::getDrumFile (*sampler, pad->drum.note);
                    const bool own = DrumKitLibrary::isOwnSample (file);
                    auto name = ! file.existsAsFile() ? juce::String ("(empty)")
                              : own ? file.getFileNameWithoutExtension().fromFirstOccurrenceOf (" - ", false, false)
                                    : juce::String (DrumKit::kits[current].name) + (file.isAChildOf (DrumKitLibrary::getFolder (current)) ? " (recorded)" : "");
                    pad->setSample (name.isEmpty() ? file.getFileNameWithoutExtension() : name, own);
                }

            downloadButton.setEnabled (! DrumKitLibrary::allInstalled());
            downloadButton.setTooltip (downloadButton.isEnabled() ? "Real recorded drums for every style (free Hydrogen kits and the Live Room kit, GPL / CC BY / CC BY-SA), about 145 MB, downloaded once"
                                                                  : "The recorded kits are installed");

            auto* track = plugin != nullptr ? plugin->getOwnerTrack() : nullptr;
            drummerButton.setEnabled (track != nullptr && findRegion (*track) != nullptr);
            drummerButton.setTooltip (drummerButton.isEnabled() ? "The Drummer playing this kit" : "No Drummer region on this track (Track > New Drummer Track)");
            repaint (getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight));
        }

        void timerCallback() override
        {
            for (auto* pad : pads)
                pad->tick();

            if (releaseIn > 0 && --releaseIn == 0)
                if (auto* sampler = getSampler())
                    sampler->playNotes ({});

            if (++refreshIn >= 10)
            {
                refreshIn = 0;
                refresh();
            }
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> createKitEditor (te::Plugin& drumKit)
{
    return std::make_unique<KitEditor> (drumKit);
}

bool isDrummerClip (const te::Clip& clip)
{
    return dynamic_cast<const te::MidiClip*> (&clip) != nullptr && clip.state.getChildWithName (drummerId).isValid();
}

void generate (te::MidiClip& clip, const Settings& s)
{
    auto& edit = clip.edit;
    auto* um = &edit.getUndoManager();
    s.writeTo (clip.state, um);

    auto& ts = edit.tempoSequence;
    const auto start = clip.getPosition().getStart();
    const auto& sig = ts.getTimeSigAt (start);
    const double beatsPerBar = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
    const bool triplets = s.style == Style::shuffle;
    const int stepsPerBeat = triplets ? 3 : 4;
    const int stepsPerBar = juce::roundToInt (beatsPerBar * stepsPerBeat);
    const double stepBeats = 1.0 / stepsPerBeat;

    const double clipBeats = (ts.toBeats (clip.getPosition().getEnd()) - ts.toBeats (start)).inBeats();
    const int bars = juce::jmax (1, (int) std::ceil (clipBeats / beatsPerBar - 0.001));
    const auto follow = s.followTrack.isNotEmpty() ? followHits (edit, s.followTrack) : std::vector<double>();

    // The track's built-in kit: the one these settings want.
    if (auto* track = clip.getTrack())
        for (auto* p : track->pluginList)
            if (auto* kitPlugin = dynamic_cast<DrumKit::Plugin*> (p))
            {
                const int wanted = s.kit >= 0 ? s.kit : kitForStyle (s.style);

                if (DrumKit::needsLoading (*kitPlugin, wanted))
                    DrumKit::loadKit (*kitPlugin, wanted);

                break;
            }

    auto& seq = clip.getSequence();
    seq.clear (um);

    for (int bar = 0; bar < bars; ++bar)
    {
        juce::Random rng ((juce::int64) s.variation * 100003 + bar * 7919 + (int) s.style * 131);
        auto hits = groove (s.style, s.complexity, s.loudness, s.ride, rng);

        // Groove patterns are written for 4/4: fit them to this bar.
        hits.erase (std::remove_if (hits.begin(), hits.end(), [stepsPerBar] (const Hit& h) { return h.step >= stepsPerBar; }), hits.end());

        // Half-time: one backbeat, on 3.
        if (s.halfTime && s.style != Style::ballad && s.style != Style::reggae)
        {
            const double backbeat1 = stepsPerBeat, backbeat2 = stepsPerBeat * 3;
            hits.erase (std::remove_if (hits.begin(), hits.end(), [&] (const Hit& h)
            {
                return isSnareLike (h.note) && h.vel > 0.5f && (h.step == backbeat1 || h.step == backbeat2);
            }), hits.end());
            hits.push_back ({ (double) stepsPerBeat * 2, snare, 1.0f });
        }

        // Follow: the kick plays where the followed track's hits fall in this bar.
        if (! follow.empty())
        {
            const double barStartBeat = ts.toBeats (start).inBeats() + bar * beatsPerBar;
            hits.erase (std::remove_if (hits.begin(), hits.end(), [] (const Hit& h) { return h.note == kick; }), hits.end());
            std::set<int> steps;

            for (auto t : follow)
            {
                const double rel = ts.toBeats (te::TimePosition::fromSeconds (t)).inBeats() - barStartBeat;

                if (rel >= -stepBeats * 0.5 && rel < beatsPerBar - stepBeats * 0.5)
                    steps.insert (juce::jlimit (0, stepsPerBar - 1, juce::roundToInt (rel / stepBeats)));
            }

            for (auto st : steps)
                hits.push_back ({ (double) st, kick, st % stepsPerBeat == 0 ? 1.0f : 0.85f });
        }

        // A little life: an extra or missing ghost kick now and then (with complexity).
        if (follow.empty() && s.complexity > 0.3f && rng.nextFloat() < s.complexity * 0.35f)
            hits.push_back ({ (double) (1 + 2 * rng.nextInt (stepsPerBar / 2 - 1)), kick, 0.6f });

        // The fill, at the end of every 4 or 8 bars.
        const bool fillBar = (bar + 1) % s.fillEvery == 0 && s.fills > 0.05f && rng.nextFloat() < 0.35f + s.fills;

        if (fillBar)
        {
            double fillStart = stepsPerBar;
            auto f = fill (s.fills, s.complexity, stepsPerBar, stepsPerBeat, rng, fillStart);
            hits.erase (std::remove_if (hits.begin(), hits.end(), [fillStart] (const Hit& h) { return h.step >= fillStart && h.note != kick; }), hits.end());
            hits.insert (hits.end(), f.begin(), f.end());
        }

        // A crash to open the region and after each fill.
        const bool afterFill = bar > 0 && bar % s.fillEvery == 0 && s.fills > 0.05f;

        if ((bar == 0 || afterFill) && s.loudness > 0.25f)
            hits.push_back ({ 0.0, crash, 0.85f });

        // Write the bar: dynamics from loudness, swing on the off-16ths, a touch of humanising.
        const double barBeat = bar * beatsPerBar;

        for (auto& h : hits)
        {
            double beat = barBeat + h.step * stepBeats;

            if (! triplets && s.swing > 0.0f && ((int) h.step % 2) == 1)
                beat += s.swing * stepBeats / 3.0;

            beat = juce::jmax (0.0, beat + (rng.nextFloat() - 0.5f) * 0.012);   // a few ms either way (never before the region)

            const float dynamic = 0.45f + 0.55f * s.loudness;
            const float vel = juce::jlimit (0.05f, 1.0f, h.vel * dynamic + (rng.nextFloat() - 0.5f) * 0.06f);

            if (beat >= clipBeats - 0.001 || beat < 0.0)
                continue;

            seq.addNote (h.note, te::BeatPosition::fromBeats (beat + clip.getOffsetInBeats().inBeats()), te::BeatDuration::fromBeats (0.1),
                         juce::jlimit (1, 127, juce::roundToInt (vel * 127.0f)), 0, um);
        }
    }
}

te::AudioTrack* addDrummerTrack (te::Edit& edit, te::TimePosition at, int bars)
{
    auto* track = AtijEngine::getOrAddAudioTrack (edit, (int) te::getAudioTracks (edit).size());

    if (track == nullptr)
        return nullptr;

    juce::StringArray names;

    for (auto* t : te::getAudioTracks (edit))
        names.add (t->getName());

    int n = 1;
    while (names.contains (n == 1 ? juce::String ("Drummer") : "Drummer " + juce::String (n)))
        ++n;

    track->setName (n == 1 ? juce::String ("Drummer") : "Drummer " + juce::String (n));

    if (auto kit = DrumKit::createSampler (edit, kitForStyle (Style::rock)))
        track->pluginList.insertPlugin (kit, 0, nullptr);

    auto& ts = edit.tempoSequence;
    auto barStart = ts.toTime (te::tempo::BarsAndBeats { ts.toBarsAndBeats (at).bars, {} });
    const auto& sig = ts.getTimeSigAt (barStart);
    const double beatsPerBar = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
    auto end = ts.toTime (ts.toBeats (barStart) + te::BeatDuration::fromBeats (beatsPerBar * bars));

    if (auto clip = track->insertMIDIClip ("Drummer: Rock", { barStart, end }, nullptr))
        generate (*clip, Settings());

    return track;
}

//==============================================================================
namespace
{
    // Logic's Drummer pad: across, simple to complex; up, soft to loud.
    class XYPad : public juce::Component
    {
    public:
        std::function<void (float x, float y, bool finished)> onMove;
        float x = 0.4f, y = 0.55f;

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (2.0f);
            HardwareStyle::drawDisplayWindow (g, r, juce::Colour (0xff101214));

            g.setColour (juce::Colours::white.withAlpha (0.06f));

            for (int i = 1; i < 4; ++i)
            {
                g.drawVerticalLine ((int) (r.getX() + r.getWidth() * i / 4.0f), r.getY() + 4.0f, r.getBottom() - 4.0f);
                g.drawHorizontalLine ((int) (r.getY() + r.getHeight() * i / 4.0f), r.getX() + 4.0f, r.getRight() - 4.0f);
            }

            g.setColour (juce::Colour (0xffb9bcc2).withAlpha (0.7f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.1f));
            g.drawText ("LOUD", r.reduced (8.0f), juce::Justification::centredTop);
            g.drawText ("SOFT", r.reduced (8.0f), juce::Justification::centredBottom);
            g.drawText ("SIMPLE", r.reduced (8.0f), juce::Justification::centredLeft);
            g.drawText ("COMPLEX", r.reduced (8.0f), juce::Justification::centredRight);

            const auto p = puck();
            const auto accent = juce::Colour (0xffffb02e);
            g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.45f), p.x, p.y, accent.withAlpha (0.0f), p.x + 26.0f, p.y, true));
            g.fillEllipse (juce::Rectangle<float> (52.0f, 52.0f).withCentre (p));
            g.setColour (accent);
            g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p));
            g.setColour (juce::Colours::white.withAlpha (0.8f));
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (p.translated (-2.0f, -2.0f)));
        }

        void mouseDown (const juce::MouseEvent& e) override   { moveTo (e.position, false); }
        void mouseDrag (const juce::MouseEvent& e) override   { moveTo (e.position, false); }
        void mouseUp (const juce::MouseEvent& e) override     { moveTo (e.position, true); }

    private:
        juce::Rectangle<float> area() const   { return getLocalBounds().toFloat().reduced (14.0f); }

        juce::Point<float> puck() const
        {
            auto a = area();
            return { a.getX() + x * a.getWidth(), a.getBottom() - y * a.getHeight() };
        }

        void moveTo (juce::Point<float> p, bool finished)
        {
            auto a = area();
            x = juce::jlimit (0.0f, 1.0f, (p.x - a.getX()) / a.getWidth());
            y = juce::jlimit (0.0f, 1.0f, (a.getBottom() - p.y) / a.getHeight());
            repaint();

            if (onMove)
                onMove (x, y, finished);
        }
    };

    class DrummerEditor : public juce::Component,
                          private juce::Timer
    {
    public:
        explicit DrummerEditor (te::MidiClip& c)
        {
            look = HardwareStyle::makeLook (HardwareStyle::Look::Finish::charcoal, HardwareStyle::Look::Knob::machined, true);
            knobLook.look = look;
            knobLook.accent = juce::Colour (0xffffb02e);

            for (int i = 0; i < styleNames().size(); ++i)
            {
                auto* b = styleButtons.add (new juce::TextButton (styleNames()[i]));
                b->setLookAndFeel (&keys);
                b->getProperties().set ("ledColour", (juce::int64) 0xffffb02e);
                b->onClick = [this, i] { settings.style = (Style) i; changed (true); };
                addAndMakeVisible (b);
            }

            pad.onMove = [this] (float x, float y, bool finished)
            {
                settings.complexity = x;
                settings.loudness = y;
                changed (finished);
            };
            addAndMakeVisible (pad);

            for (auto* k : { &fillsKnob, &swingKnob })
            {
                k->setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                k->setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
                k->setRange (0.0, 1.0);
                k->setLookAndFeel (&knobLook);
                k->onDragEnd = [this] { changed (true); };
                k->onValueChange = [this]
                {
                    settings.fills = (float) fillsKnob.getValue();
                    settings.swing = (float) swingKnob.getValue();

                    if (! fillsKnob.isMouseButtonDown() && ! swingKnob.isMouseButtonDown())
                        changed (true);
                };
                addAndMakeVisible (k);
            }

            fillsKnob.setName ("Fills");
            swingKnob.setName ("Swing");

            for (auto* b : { &rideButton, &halfButton, &every8Button, &takeButton })
            {
                b->setLookAndFeel (&keys);
                addAndMakeVisible (b);
            }

            rideButton.onClick = [this] { settings.ride = ! settings.ride; changed (true); };
            halfButton.onClick = [this] { settings.halfTime = ! settings.halfTime; changed (true); };
            every8Button.onClick = [this] { settings.fillEvery = settings.fillEvery == 8 ? 4 : 8; changed (true); };
            takeButton.onClick = [this] { ++settings.variation; changed (true); };
            rideButton.setTooltip ("Play the ride cymbal instead of the hi-hat");
            halfButton.setTooltip ("Half-time feel: one backbeat per bar, on 3");
            every8Button.setTooltip ("Fills every 8 bars instead of every 4");
            takeButton.setTooltip ("A different take with the same settings");

            followBox.onChange = [this]
            {
                const int i = followBox.getSelectedItemIndex();
                settings.followTrack = i > 0 && i - 1 < followIds.size() ? followIds[i - 1] : juce::String();
                changed (true);
            };
            kitBox.addItem ("Kit: matches the style", 1);

            for (int k = 0; k < DrumKit::numKits; ++k)
                kitBox.addItem ("Kit: " + juce::String (DrumKit::kits[k].name), k + 2);

            kitBox.onChange = [this]
            {
                settings.kit = kitBox.getSelectedId() - 2;   // -1: matches the style
                changed (true);
            };
            kitBox.setTooltip ("The drum kit: each style has its own (Arena Rock, Metal, 808, 70s Big Room...), or pick any");

            getKitsButton.setLookAndFeel (&keys);
            getKitsButton.setTooltip ("Real recorded drums for every style (free Hydrogen kits, GPL / CC BY / CC BY-SA), downloaded once");
            getKitsButton.onClick = [this]
            {
                juce::Component::SafePointer<DrummerEditor> sp (this);
                DrumKitLibrary::installAllAsync ([sp] (const juce::String& error)
                {
                    if (error.isNotEmpty())
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Recorded drum kits", error);

                    if (sp != nullptr)
                    {
                        sp->getKitsButton.setVisible (! DrumKitLibrary::allInstalled());
                        sp->regenerate();   // (loads the recorded kit)
                    }
                });
            };
            addChildComponent (getKitsButton);
            getKitsButton.setVisible (! DrumKitLibrary::allInstalled());
            kitBox.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff0b0c0d));
            kitBox.setColour (juce::ComboBox::textColourId, juce::Colour (0xffffb02e));
            addAndMakeVisible (kitBox);

            followBox.setTooltip ("Follow: the kick plays where another track's notes or hits fall (as Logic's Drummer follows the bass)");
            followBox.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff0b0c0d));
            followBox.setColour (juce::ComboBox::textColourId, juce::Colour (0xffffb02e));
            addAndMakeVisible (followBox);

            setClip (c);
            setSize (900, 460);
        }

        ~DrummerEditor() override
        {
            for (auto* b : styleButtons) b->setLookAndFeel (nullptr);
            for (auto* b : { &rideButton, &halfButton, &every8Button, &takeButton }) b->setLookAndFeel (nullptr);
            for (auto* k : { &fillsKnob, &swingKnob }) k->setLookAndFeel (nullptr);
            getKitsButton.setLookAndFeel (nullptr);
        }

        void setClip (te::MidiClip& c)
        {
            clip = &c;
            settings = Settings::readFrom (c.state);

            followIds.clear();
            followBox.clear (juce::dontSendNotification);
            followBox.addItem ("Follow: off", 1);

            if (auto* own = c.getTrack())
                for (auto* t : te::getAudioTracks (c.edit))
                    if (t != own)
                    {
                        followIds.add (t->itemID.toString());
                        followBox.addItem ("Follow: " + t->getName(), followIds.size() + 1);
                    }

            followBox.setSelectedItemIndex (juce::jmax (0, followIds.indexOf (settings.followTrack) + 1), juce::dontSendNotification);
            showSettings();
        }

        te::MidiClip* getClip() const   { return clip.get(); }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), look);
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight), "Drummer",
                                          clip != nullptr ? clip->getName() : juce::String(), juce::Colour (0xffffb02e), look);

            g.setColour (look.ink.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.18f));
            g.drawText ("STYLE", styleArea.withHeight (14), juce::Justification::centredLeft);
            g.drawText ("FEEL", padArea.withHeight (14), juce::Justification::centredLeft);
            g.drawText ("DETAILS", detailArea.withHeight (14), juce::Justification::centredLeft);

            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));

            for (auto* k : { &fillsKnob, &swingKnob })
                g.drawText (k->getName().toUpperCase(), k->getBounds().withY (k->getBottom()).withHeight (14), juce::Justification::centred);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 10).withTrimmedTop (HardwareStyle::panelHeaderHeight);
            styleArea = r.removeFromLeft (200);
            r.removeFromLeft (16);
            detailArea = r.removeFromRight (230);
            r.removeFromRight (16);
            padArea = r;

            auto styles = styleArea.withTrimmedTop (18);
            const int rows = (styleButtons.size() + 1) / 2;

            for (int i = 0; i < styleButtons.size(); ++i)
                styleButtons[i]->setBounds (styles.getX() + (i % 2) * (styles.getWidth() / 2), styles.getY() + (i / 2) * (styles.getHeight() / rows),
                                            styles.getWidth() / 2, styles.getHeight() / rows - 2);

            pad.setBounds (padArea.withTrimmedTop (18));

            auto d = detailArea.withTrimmedTop (18);
            auto knobs = d.removeFromTop (110);
            fillsKnob.setBounds (knobs.removeFromLeft (knobs.getWidth() / 2).reduced (8, 0).withTrimmedBottom (16));
            swingKnob.setBounds (knobs.reduced (8, 0).withTrimmedBottom (16));
            d.removeFromTop (10);
            auto row1 = d.removeFromTop (32);
            rideButton.setBounds (row1.removeFromLeft (row1.getWidth() / 2).reduced (2));
            halfButton.setBounds (row1.reduced (2));
            d.removeFromTop (4);
            auto row2 = d.removeFromTop (32);
            every8Button.setBounds (row2.removeFromLeft (row2.getWidth() / 2).reduced (2));
            takeButton.setBounds (row2.reduced (2));
            d.removeFromTop (10);
            kitBox.setBounds (d.removeFromTop (28));
            d.removeFromTop (6);
            followBox.setBounds (d.removeFromTop (28));
            d.removeFromTop (6);
            getKitsButton.setBounds (d.removeFromTop (30));
        }

    private:
        te::MidiClip::Ptr clip;
        Settings settings;
        HardwareStyle::Look look;
        HardwareStyle::KeysLookAndFeel keys;
        HardwareStyle::KnobLookAndFeel knobLook;
        juce::OwnedArray<juce::TextButton> styleButtons;
        XYPad pad;
        juce::Slider fillsKnob, swingKnob;
        juce::TextButton rideButton { "Ride" }, halfButton { "Half-time" }, every8Button { "Fills / 8" }, takeButton { "New Take" };
        juce::ComboBox followBox, kitBox;
        juce::TextButton getKitsButton { "Get Recorded Kits (~145 MB)" };
        juce::StringArray followIds;
        juce::Rectangle<int> styleArea, padArea, detailArea;
        bool pending = false;

        void showSettings()
        {
            for (int i = 0; i < styleButtons.size(); ++i)
            {
                styleButtons[i]->getProperties().set ("lit", i == (int) settings.style);
                styleButtons[i]->repaint();
            }

            pad.x = settings.complexity;
            pad.y = settings.loudness;
            pad.repaint();
            fillsKnob.setValue (settings.fills, juce::dontSendNotification);
            swingKnob.setValue (settings.swing, juce::dontSendNotification);

            auto light = [] (juce::TextButton& b, bool on) { b.getProperties().set ("lit", on); b.repaint(); };
            light (rideButton, settings.ride);
            light (halfButton, settings.halfTime);
            light (every8Button, settings.fillEvery == 8);
            takeButton.setButtonText ("Take " + juce::String (settings.variation) + " >");
            kitBox.setSelectedId (settings.kit + 2, juce::dontSendNotification);
            repaint();
        }

        // Writes the region again -- at once for a click, every 150 ms while dragging.
        void changed (bool now)
        {
            showSettings();

            if (now)
                regenerate();
            else if (! isTimerRunning())
                startTimer (150);
        }

        void timerCallback() override
        {
            stopTimer();
            regenerate();
        }

        void regenerate()
        {
            if (clip == nullptr)
                return;

            clip->edit.getUndoManager().beginNewTransaction ("Drummer");
            clip->setName ("Drummer: " + styleNames()[(int) settings.style]);
            generate (*clip, settings);
            repaint();
        }
    };

    class DrummerWindow : public juce::DocumentWindow
    {
    public:
        explicit DrummerWindow (te::MidiClip& clip)
            : DocumentWindow ("Drummer", PT::panelBg, DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (editor = new DrummerEditor (clip), true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            setAlwaysOnTop (true);
        }

        void closeButtonPressed() override;
        DrummerEditor* editor = nullptr;
    };

    std::unique_ptr<DrummerWindow>& window()
    {
        static std::unique_ptr<DrummerWindow> w;
        return w;
    }

    void DrummerWindow::closeButtonPressed()   { juce::MessageManager::callAsync ([] { window().reset(); }); }
}

void showEditor (te::MidiClip& clip)
{
    auto& w = window();

    if (w != nullptr)
    {
        w->editor->setClip (clip);
        w->toFront (true);
        return;
    }

    w = std::make_unique<DrummerWindow> (clip);
}

void closeEditor()   { window().reset(); }

juce::Image renderEditor (te::MidiClip& clip)
{
    DrummerEditor editor (clip);
    return editor.createComponentSnapshot (editor.getLocalBounds());
}

//==============================================================================
juce::String test (te::Edit& edit)
{
    juce::String report;
    auto* track = addDrummerTrack (edit, te::TimePosition(), 8);

    if (track == nullptr)
        return "couldn't add a Drummer track";

    auto* clip = dynamic_cast<te::MidiClip*> (track->getClips().getFirst());

    if (clip == nullptr)
        return "no Drummer region";

    report << track->getName() << ": " << clip->getName() << ", Drummer region: " << (isDrummerClip (*clip) ? "yes" : "no") << juce::newLine;

    auto count = [clip] (int note)
    {
        int n = 0;

        for (auto* m : clip->getSequence().getNotes())
            if (m->getNoteNumber() == note)
                ++n;

        return n;
    };

    auto meanVelocity = [clip]
    {
        double sum = 0.0;
        int n = 0;

        for (auto* m : clip->getSequence().getNotes())
        {
            sum += m->getVelocity();
            ++n;
        }

        return n > 0 ? sum / n : 0.0;
    };

    for (int s = 0; s < (int) Style::numStyles; ++s)
    {
        Settings set;
        set.style = (Style) s;
        generate (*clip, set);
        report << styleNames()[s].paddedRight (' ', 8) << " notes " << juce::String (clip->getSequence().getNumNotes()).paddedLeft (' ', 3)
               << "  kick " << juce::String (count (kick)).paddedLeft (' ', 3) << "  snare " << juce::String (count (snare) + count (rim)).paddedLeft (' ', 3)
               << "  hat/ride " << juce::String (count (closedHat) + count (openHat) + count (ride)).paddedLeft (' ', 3)
               << "  toms " << juce::String (count (lowTom) + count (midTom) + count (highTom)).paddedLeft (' ', 2)
               << "  crash " << count (crash);

        for (auto* p : track->pluginList)
            if (auto* kitPlugin = dynamic_cast<DrumKit::Plugin*> (p))
                report << "  kit " << DrumKit::kits[DrumKit::getKit (*kitPlugin)].name;

        report << juce::newLine;
    }

    // Two kits to listen to: the session saved with Metal, then with Hip-Hop.
    if (auto file = edit.editFileRetriever ? edit.editFileRetriever() : juce::File(); file != juce::File())
        for (auto st : { Style::metal, Style::hipHop })
        {
            Settings set;
            set.style = st;
            generate (*clip, set);
            te::EditFileOperations (edit).writeToFile (file.getSiblingFile ("Kit " + styleNames()[(int) st] + ".tracktionedit"), false);
        }

    // The pad: complexity adds notes, loudness raises velocities.
    Settings simple, complex, soft, loud;
    complex.complexity = 1.0f;  simple.complexity = 0.0f;
    soft.loudness = 0.1f;       loud.loudness = 1.0f;
    generate (*clip, simple);   const int simpleNotes = clip->getSequence().getNumNotes();
    generate (*clip, complex);  const int complexNotes = clip->getSequence().getNumNotes();
    generate (*clip, soft);     const double softVel = meanVelocity();
    generate (*clip, loud);     const double loudVel = meanVelocity();
    report << "simple " << simpleNotes << " notes, complex " << complexNotes << "; soft mean velocity " << juce::String (juce::roundToInt (softVel))
           << ", loud " << juce::String (juce::roundToInt (loudVel)) << juce::newLine;

    // Same settings, same notes; a new take differs.
    Settings a;
    generate (*clip, a);
    juce::String first;
    for (auto* m : clip->getSequence().getNotes()) first << m->getNoteNumber() << m->getStartBeat().inBeats();
    generate (*clip, a);
    juce::String again;
    for (auto* m : clip->getSequence().getNotes()) again << m->getNoteNumber() << m->getStartBeat().inBeats();
    a.variation = 2;
    generate (*clip, a);
    juce::String other;
    for (auto* m : clip->getSequence().getNotes()) other << m->getNoteNumber() << m->getStartBeat().inBeats();
    report << "same settings repeat: " << (first == again ? "yes" : "no") << ", new take differs: " << (first != other ? "yes" : "no") << juce::newLine;

    // Half-time: one backbeat per bar.
    Settings half;
    half.halfTime = true;
    half.fills = 0.0f;
    generate (*clip, half);
    report << "half-time: " << count (snare) << " backbeats in 8 bars" << juce::newLine;

    // Follow: the kick where a bass part's notes are (bass on beats 1 and 2.5 of every bar).
    if (auto* bass = AtijEngine::getOrAddAudioTrack (edit, (int) te::getAudioTracks (edit).size()))
    {
        bass->setName ("Bass (test)");
        auto& ts = edit.tempoSequence;

        if (auto bc = bass->insertMIDIClip ("Bass", { te::TimePosition(), ts.toTime (te::BeatPosition::fromBeats (32.0)) }, nullptr))
            for (int bar = 0; bar < 8; ++bar)
                for (double beat : { 0.0, 1.5 })
                    bc->getSequence().addNote (40, te::BeatPosition::fromBeats (bar * 4.0 + beat), te::BeatDuration::fromBeats (0.5), 100, 0, nullptr);

        Settings follow;
        follow.followTrack = bass->itemID.toString();
        follow.complexity = 0.0f;
        generate (*clip, follow);
        juce::StringArray kicks;

        for (auto* m : clip->getSequence().getNotes())
            if (m->getNoteNumber() == kick && m->getStartBeat().inBeats() < 4.0)
                kicks.add (juce::String (m->getStartBeat().inBeats(), 2));

        report << "following the bass, bar 1 kicks at beats: " << kicks.joinIntoString (" ") << juce::newLine;
    }

    // Settings survive on the region.
    auto back = Settings::readFrom (clip->state);
    report << "settings kept on the region: follow " << (back.followTrack.isNotEmpty() ? "set" : "off") << juce::newLine;
    return report;
}
}
