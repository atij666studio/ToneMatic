#include "MasteringAssistant.h"
#include "MonitorSection.h"
#include "RenderSafety.h"
#include <array>
#include "MasteringPlugin.h"
#include "MasterPanel.h"
#include "Loudness.h"
#include "ExportDialog.h"
#include "PluginHosting.h"
#include "pt/PTColours.h"

namespace
{
    const juce::Identifier targetProp ("tonematicMasterTarget");

    //==============================================================================
    // The mix is first matched to an even, natural balance (the reference,
    // in dB relative to the 500 Hz - 2 kHz band, on a pink-compensated
    // scale: pink noise = flat) by a ten-band match EQ. Each sound then adds
    // its own character on top, in full -- tone, how the glue works, the
    // saturation and the sparkle -- so switching between them is easy to
    // hear (the loudness stays matched, so it's only the sound).
    const float reference[4] = { 3.0f, 1.0f, -3.0f, -7.0f };   // low, low-mid, presence, air
    const float referenceOctaves[10] = { 1.0f, 3.0f, 3.0f, 1.5f, 0.5f, 0.0f, -1.5f, -3.5f, -5.5f, -9.0f };  // 31.5 Hz .. 16 kHz

    using Character = tonematic::dsp::MasterChain::Character;

    struct Style
    {
        const char* name;
        const char* description;
        float character[4];  // dB added to low, low-mid, presence, air
        float glueOffset, warmth, widthOffset, correction;
        float punch, excite, glueBand[3];
        Character saturation;
    };

    const Style styles[] =
    {
        { "Balanced", "Even and natural -- a safe start for any song.",
          {  0.0f,  0.0f,  0.0f,  0.0f },  0.0f,  0.10f, 0.0f, 1.0f,  0.2f, 0.0f,  { 1.0f, 1.0f, 1.0f }, Character::tape },
        { "Warm",     "Fuller lows, softer highs, the thickness of valves.",
          {  2.5f,  1.0f, -1.5f, -3.0f },  0.05f, 0.50f, 0.0f, 1.0f,  0.1f, 0.0f,  { 1.2f, 1.0f, 0.8f }, Character::tube },
        { "Bright",   "More clarity and air; voices and guitars forward.",
          { -0.5f, -1.0f,  2.5f,  4.0f },  0.0f,  0.05f, 5.0f, 1.0f,  0.2f, 0.5f,  { 1.0f, 1.0f, 0.7f }, Character::clean },
        { "Punchy",   "Tighter low-mids, more snap; drums hit harder.",
          {  2.5f, -2.5f,  2.0f,  0.5f },  0.15f, 0.20f, 0.0f, 1.0f,  0.8f, 0.15f, { 1.3f, 1.0f, 0.8f }, Character::transistor },
        { "Loud",     "Modern and dense, for loud genres (rock, EDM, hip-hop).",
          {  2.0f, -1.0f,  1.5f,  2.0f },  0.35f, 0.40f, 8.0f, 1.0f,  0.3f, 0.3f,  { 1.2f, 1.2f, 1.1f }, Character::transistor },
        { "Gentle",   "Light touch -- keeps the mix's own character.",
          {  0.0f,  0.0f,  0.0f,  0.0f }, -0.20f, 0.0f,  0.0f, 0.5f,  0.1f, 0.0f,  { 0.8f, 0.8f, 0.8f }, Character::clean },
    };

    const char* bandNames[] = { "Low end (100 Hz)", "Low-mids (300 Hz)", "Presence (3 kHz)", "Air (12 kHz)" };

    struct Analysis
    {
        bool ok = false;
        juce::String error;
        float lufs = -100.0f, truePeak = -100.0f, lra = 0.0f, correlation = 1.0f;
        float bands[4] {};   // measured, relative to the mid band (pink-compensated)
        float octaves[10] {}; // the same, an octave at a time (31.5 Hz .. 16 kHz)
        bool octaveValid[10] {};
        double seconds = 0.0;
    };

    //==============================================================================
    juce::BigInteger tracksToRender (te::Edit& edit)
    {
        juce::BigInteger bits;
        auto tracks = te::getAllTracks (edit);

        for (int i = 0; i < tracks.size(); ++i)
            if (dynamic_cast<te::AudioTrack*> (tracks[i]) == nullptr || tracks[i]->shouldBePlayed())
                bits.setBit (i);

        return bits;
    }

    // The mix, offline, into memory: before the master chain and fader
    // (withMaster false) or exactly as it goes out (true).
    bool renderToBuffer (te::Edit& edit, bool withMaster, juce::AudioBuffer<float>& audio, double& rate)
    {
        auto length = edit.getLength();

        if (length.inSeconds() <= 0.1)
            return false;

        auto file = juce::File::createTempFile (".wav");
        Export::flushPendingPluginUpdates (edit);

        {
            const te::Edit::ScopedRenderStatus renderStatus (edit, true);
            te::Renderer::Parameters p (edit);
            p.destFile = file;
            p.audioFormat = edit.engine.getAudioFileFormatManager().getWavFormat();
            p.bitDepth = 32;
            RenderSafety::prepare (p, edit);
            p.time = te::TimeRange (te::TimePosition(), te::TimePosition() + length);
            p.usePlugins = true;
            p.useMasterPlugins = withMaster;
            p.tracksToDo = tracksToRender (edit);
            p.canRenderInMono = false;
            p.channelConfig = te::ChannelConfiguration::stereo();

            if (! te::Renderer::renderToFile ("Mastering Assistant", p).existsAsFile())
                return false;
        }

        std::unique_ptr<juce::AudioFormatReader> reader (edit.engine.getAudioFileFormatManager().readFormatManager.createReaderFor (file));
        bool ok = false;

        if (reader != nullptr && reader->lengthInSamples > 0)
        {
            rate = reader->sampleRate;
            audio.setSize (2, (int) reader->lengthInSamples);
            reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);
            ok = true;
        }

        reader.reset();
        file.deleteFile();
        return ok;
    }

    Analysis analyse (const juce::AudioBuffer<float>& audio, double rate)
    {
        Analysis a;
        a.seconds = audio.getNumSamples() / rate;

        LoudnessMeter meter;
        meter.prepare (rate);
        meter.process (audio.getReadPointer (0), audio.getReadPointer (1), audio.getNumSamples());
        a.lufs = meter.getIntegrated();
        a.truePeak = meter.getTruePeakDb();
        a.lra = meter.getLoudnessRange();

        if (a.lufs <= -70.0f)
        {
            a.error = "The mix is silent -- there's nothing to master yet.";
            return a;
        }

        // Correlation over the loud parts.
        double lr = 0, ll = 0, rr = 0;
        auto* L = audio.getReadPointer (0);
        auto* R = audio.getReadPointer (1);

        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            lr += L[i] * R[i];
            ll += L[i] * L[i];
            rr += R[i] * R[i];
        }

        a.correlation = ll * rr > 0.0 ? (float) (lr / std::sqrt (ll * rr)) : 1.0f;

        // Long-term average spectrum (4096-point, half-overlapped), mono.
        constexpr int order = 12, size = 1 << order;
        juce::dsp::FFT fft (order);
        juce::dsp::WindowingFunction<float> window ((size_t) size, juce::dsp::WindowingFunction<float>::hann);
        std::vector<float> data ((size_t) size * 2);
        std::vector<double> power ((size_t) size / 2 + 1, 0.0);
        int frames = 0;

        for (int start = 0; start + size <= audio.getNumSamples(); start += size / 2)
        {
            for (int i = 0; i < size; ++i)
                data[(size_t) i] = 0.5f * (L[start + i] + R[start + i]);

            std::fill (data.begin() + size, data.end(), 0.0f);
            window.multiplyWithWindowingTable (data.data(), (size_t) size);
            fft.performFrequencyOnlyForwardTransform (data.data());

            for (size_t b = 0; b < power.size(); ++b)
                power[b] += (double) data[b] * data[b];

            ++frames;
        }

        if (frames == 0)
        {
            a.error = "The mix is too short to analyse.";
            return a;
        }

        const double binHz = rate / size;

        // Pink-compensated band level: mean of power x frequency.
        auto band = [&] (double from, double to)
        {
            double sum = 0.0;
            int n = 0;

            for (size_t b = 1; b < power.size(); ++b)
            {
                const double f = (double) b * binHz;

                if (f >= from && f < to)
                {
                    sum += power[b] / frames * f;
                    ++n;
                }
            }

            return n > 0 ? 10.0 * std::log10 (sum / n + 1.0e-30) : -300.0;
        };

        const double mid = band (500.0, 2000.0);
        a.bands[0] = (float) (band (40.0, 150.0) - mid);
        a.bands[1] = (float) (band (150.0, 500.0) - mid);
        a.bands[2] = (float) (band (2000.0, 6000.0) - mid);
        a.bands[3] = (float) (band (8000.0, juce::jmin (16000.0, rate * 0.45)) - mid);

        for (int o = 0; o < 10; ++o)
        {
            const double f = tonematic::dsp::MasterChain::matchFrequencies[o];
            a.octaveValid[o] = f * std::sqrt (2.0) < rate * 0.45 && f / std::sqrt (2.0) > binHz * 2.0;
            a.octaves[o] = a.octaveValid[o] ? (float) (band (f / std::sqrt (2.0), f * std::sqrt (2.0)) - mid) : 0.0f;
        }
        a.ok = true;
        return a;
    }

    // How far each band sits from the tonal "centre of gravity" of all five
    // (the four plus the 500 Hz - 2 kHz band, at 0) -- so one weak or strong
    // band doesn't make every other band look wrong.
    std::array<float, 4> centred (const float bands[4])
    {
        const float mean = (bands[0] + bands[1] + bands[2] + bands[3]) / 5.0f;
        return { bands[0] - mean, bands[1] - mean, bands[2] - mean, bands[3] - mean };
    }

    //==============================================================================
    struct Plan
    {
        float eq[4] {}, glue = 0.0f, width = 100.0f, warmth = 0.0f, loudness = 0.0f, ceiling = -1.0f;
        std::array<float, 10> match {};
        float matchAmount = 1.0f, punch = 0.0f, excite = 0.0f, glueBand[3] { 1.0f, 1.0f, 1.0f };
        Character saturation = Character::tape;
    };

    // The ten-band correction towards the reference: about half the
    // difference (a master shouldn't remake the mix), smoothed across
    // neighbours, never more than 4 dB, and careful with sub and top.
    std::array<float, 10> matchCurve (const Analysis& a)
    {
        std::array<float, 10> diff {}, curve {};
        float measuredMean = 0.0f, referenceMean = 0.0f;
        int n = 0;

        for (int o = 0; o < 10; ++o)
            if (a.octaveValid[o])
            {
                measuredMean += a.octaves[o];
                referenceMean += referenceOctaves[o];
                ++n;
            }

        if (n == 0)
            return curve;

        measuredMean /= (float) n;
        referenceMean /= (float) n;

        for (int o = 0; o < 10; ++o)
            diff[(size_t) o] = a.octaveValid[o] ? (referenceOctaves[o] - referenceMean) - (a.octaves[o] - measuredMean) : 0.0f;

        for (int o = 0; o < 10; ++o)
        {
            const float left = o > 0 ? diff[(size_t) o - 1] : diff[(size_t) o], right = o < 9 ? diff[(size_t) o + 1] : diff[(size_t) o];
            float v = a.octaveValid[o] ? 0.6f * (0.25f * left + 0.5f * diff[(size_t) o] + 0.25f * right) : 0.0f;
            v = juce::jlimit (-4.0f, o == 0 ? 1.5f : o == 9 ? 3.0f : 4.0f, v);
            curve[(size_t) o] = std::round (v * 2.0f) / 2.0f;
        }

        return curve;
    }

    Plan makePlan (const Analysis& a, const Style& style, const MasterPanel::Target& target, float intensity)
    {
        Plan p;
        p.match = matchCurve (a);
        p.matchAmount = juce::jlimit (0.0f, 1.0f, style.correction * intensity);

        for (int b = 0; b < 4; ++b)
            p.eq[b] = std::round (juce::jlimit (-6.0f, 6.0f, style.character[b] * intensity) * 2.0f) / 2.0f; // half-dB steps

        const float baseGlue = a.lra > 12.0f ? 0.55f : a.lra > 8.0f ? 0.40f : a.lra > 5.0f ? 0.25f : 0.10f;
        p.glue = juce::jlimit (0.0f, 1.0f, (baseGlue + style.glueOffset) * intensity);
        p.warmth = juce::jlimit (0.0f, 1.0f, style.warmth * intensity);
        p.punch = juce::jlimit (0.0f, 1.0f, style.punch * intensity);
        p.excite = juce::jlimit (0.0f, 1.0f, style.excite * intensity);
        p.saturation = style.saturation;

        for (int b = 0; b < 3; ++b)
            p.glueBand[b] = style.glueBand[b];

        const float baseWidth = a.correlation > 0.85f ? 115.0f : a.correlation < 0.2f ? 90.0f : 100.0f;
        p.width = 100.0f + (baseWidth + style.widthOffset - 100.0f) * intensity;

        p.ceiling = target.truePeak - 0.3f;
        p.loudness = juce::jlimit (-12.0f, 24.0f, target.lufs - a.lufs);
        return p;
    }

    juce::String describe (const Analysis& a, const Plan& p, const Style& style, const MasterPanel::Target& target)
    {
        juce::String s;
        s << "YOUR MIX\n"
          << "  Loudness " << juce::String (a.lufs, 1) << " LUFS   |   peaks " << juce::String (a.truePeak, 1) << " dBTP\n"
          << "  Loudness range " << juce::String (a.lra, 1) << " LU   |   stereo correlation " << juce::String (a.correlation, 2) << "\n\n";

        s << "PLAN  (" << style.name << ", for " << juce::String (target.name).upToFirstOccurrenceOf ("  (", false, false) << ")\n";

        const auto measured = centred (a.bands), wanted = centred (reference);

        for (int b = 0; b < 4; ++b)
        {
            const float diff = measured[(size_t) b] - wanted[(size_t) b]; // + : more than the target sound
            juce::String verdict = std::abs (diff) < 1.5f ? "about right"
                                 : diff > 0.0f ? (b == 0 ? "heavy" : b == 1 ? "a bit muddy" : b == 2 ? "a bit harsh" : "bright")
                                               : (b == 0 ? "light" : b == 1 ? "thin" : b == 2 ? "a bit dull" : "dull");

            s << "  " << bandNames[b] << ": " << verdict << "\n";
        }

        // The match EQ's biggest moves.
        juce::StringArray moves;

        for (int o = 0; o < 10; ++o)
        {
            const float db = p.match[(size_t) o] * p.matchAmount;

            if (std::abs (db) >= 1.0f)
            {
                const auto f = tonematic::dsp::MasterChain::matchFrequencies[o];
                moves.add ((f >= 1000.0f ? juce::String (juce::roundToInt (f / 1000.0f)) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz")
                           + " " + (db > 0 ? "+" : "") + juce::String (db, 1));
            }
        }

        s << "  Match EQ (10 bands, towards an even balance): "
          << (moves.isEmpty() ? juce::String ("only small touches") : moves.joinIntoString (", ") + " dB") << "\n";

        juce::StringArray tone;

        for (int b = 0; b < 4; ++b)
            if (std::abs (p.eq[b]) >= 0.5f)
                tone.add (juce::String (bandNames[b]).upToFirstOccurrenceOf (" (", false, false) + " " + (p.eq[b] > 0 ? "+" : "") + juce::String (p.eq[b], 1));

        if (! tone.isEmpty())
            s << "  " << style.name << " tone: " << tone.joinIntoString (", ") << " dB\n";

        s << "  Glue: " << (p.glue < 0.15f ? "light" : p.glue < 0.4f ? "medium" : "strong") << ", in three bands"
          << (p.punch > 0.5f ? ", slow attack so the drums punch through" : "")
          << (a.lra > 10.0f ? "  (the mix is quite dynamic)" : a.lra < 5.0f ? "  (the mix is already dense)" : "") << "\n";

        if (p.warmth > 0.05f)
            s << "  Character: " << tonematic::dsp::MasterChain::characterNames[(int) p.saturation] << " saturation, "
              << juce::roundToInt (p.warmth * 100.0f) << " %\n";

        if (p.excite > 0.05f)
            s << "  Excite: " << juce::roundToInt (p.excite * 100.0f) << " %  (harmonics above 4 kHz, for sparkle)\n";

        s << "  Stereo width: " << juce::roundToInt (p.width) << " %"
          << (a.correlation > 0.85f ? "  (the mix is quite narrow)" : a.correlation < 0.2f ? "  (very wide -- tightened for mono safety)" : "") << "\n";

        s << "  Loudness: " << (p.loudness >= 0 ? "+" : "") << juce::String (p.loudness, 1) << " dB into a true-peak limiter, ceiling "
          << juce::String (p.ceiling, 1) << " dBTP\n";

        if (p.loudness > 10.0f)
            s << "\n  Note: that's a big lift -- if it sounds squashed, try Gentle, lower the Intensity, or choose a quieter target.\n";

        return s;
    }

    //==============================================================================
    class AssistantComponent : public juce::Component,
                               private juce::Timer
    {
    public:
        AssistantComponent (te::Edit& e, std::function<void()> targetChanged)
            : edit (e), onTargetChanged (std::move (targetChanged))
        {
            title.setFont (juce::FontOptions (20.0f, juce::Font::bold));
            title.setColour (juce::Label::textColourId, PT::textPrimary);
            addAndMakeVisible (title);

            for (auto* l : { &targetLabel, &styleLabel, &intensityLabel })
            {
                l->setColour (juce::Label::textColourId, PT::textSecondary);
                l->setFont (juce::FontOptions (12.5f, juce::Font::bold));
                addAndMakeVisible (l);
            }

            int id = 1;

            for (auto& t : MasterPanel::getTargets())
                targetBox.addItem (t.name, id++);

            targetBox.setSelectedItemIndex ((int) edit.state.getProperty (targetProp, 0), juce::dontSendNotification);
            targetBox.onChange = [this]
            {
                edit.state.setProperty (targetProp, targetBox.getSelectedItemIndex(), nullptr);

                if (onTargetChanged)
                    onTargetChanged();

                edit.getUndoManager().beginNewTransaction ("Mastering Assistant: target");
                refreshPlan();
            };
            addAndMakeVisible (targetBox);

            for (int i = 0; i < (int) std::size (styles); ++i)
            {
                auto* b = styleButtons.add (new juce::TextButton (styles[i].name));
                b->setClickingTogglesState (true);
                b->setRadioGroupId (7);
                b->setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
                b->setTooltip (styles[i].description);
                b->onClick = [this, i]
                {
                    if (styleButtons[i]->getToggleState() && styleIndex != i)
                    {
                        styleIndex = i;
                        edit.getUndoManager().beginNewTransaction ("Mastering Assistant: " + juce::String (styles[i].name));
                        refreshPlan();   // (heard at once while it plays)
                    }
                };
                addAndMakeVisible (b);
            }

            styleButtons[0]->setToggleState (true, juce::dontSendNotification);

            intensity.setSliderStyle (juce::Slider::LinearHorizontal);
            intensity.setRange (0.0, 100.0, 1.0);
            intensity.setValue (100.0, juce::dontSendNotification);
            intensity.setTextValueSuffix (" %");
            intensity.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 20);
            intensity.onDragStart = [this] { edit.getUndoManager().beginNewTransaction ("Mastering Assistant: intensity"); };
            intensity.onValueChange = [this] { refreshPlan(); };
            addAndMakeVisible (intensity);

            report.setMultiLine (true);
            report.setReadOnly (true);
            report.setScrollbarsShown (true);
            report.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
            report.setColour (juce::TextEditor::backgroundColourId, PT::recessedBg);
            report.setColour (juce::TextEditor::textColourId, PT::textPrimary);
            report.setText ("1. Press Analyse -- it listens to the whole mix (a few seconds)\n"
                            "   and masters it straight away.\n"
                            "2. Press Play and click the sounds (Warm, Bright, Punchy...), the\n"
                            "   Intensity and the target: you hear each change as it plays.\n"
                            "3. Compare plays the original at the same loudness.\n\n"
                            "Match Loudness then sets the level exactly on the target, and\n"
                            "Fine-tune opens every control if you want to adjust it yourself.");
            addAndMakeVisible (report);

            status.setColour (juce::Label::textColourId, PT::fxLit);
            status.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            addAndMakeVisible (status);

            analyseButton.onClick = [this] { runLater ("Listening to the mix...", [this] { doAnalyse(); }); };
            analyseButton.setColour (juce::TextButton::buttonColourId, PT::toolSelected);
            applyButton.setTooltip ("Renders the master and sets its level exactly on the target, within the peak ceiling (a few seconds)");
            applyButton.onClick = [this] { runLater ("Matching the loudness... (rendering and checking the result)", [this] { doMatchLoudness(); }); };
            playButton.setTooltip ("Play or stop the song from where it is (Space does it too), to hear the master as you change it");
            playButton.onClick = [this]
            {
                auto& transport = edit.getTransport();

                if (transport.isPlaying())
                    transport.stop (false, false);
                else
                    transport.play (false);

                timerCallback();
            };
            compareButton.setClickingTogglesState (true);
            compareButton.setColour (juce::TextButton::buttonOnColourId, PT::chordColour.darker (0.2f));
            compareButton.setTooltip ("Hear the mix as it was, turned to the master's loudness");
            compareButton.onClick = [this]
            {
                if (auto* p = findPlugin())
                    p->setValue (MasteringPlugin::compare, compareButton.getToggleState() ? 1.0f : 0.0f);
            };
            fineTuneButton.onClick = [this] { if (auto* p = findPlugin()) p->showWindowExplicitly(); };
            removeButton.onClick = [this]
            {
                if (auto* p = findPlugin())
                {
                    edit.getUndoManager().beginNewTransaction ("Remove Mastering");
                    PluginHosting::remove (*p);
                    status.setText ("Removed. Your mix is back as it was.", juce::dontSendNotification);
                    updateButtons();
                }
            };

            for (auto* b : { &analyseButton, &playButton, &applyButton, &compareButton, &fineTuneButton, &removeButton })
                addAndMakeVisible (b);

            updateButtons();
            startTimerHz (5);
            setSize (640, 640);
        }

        ~AssistantComponent() override
        {
            // Never leave the master stuck on "original".
            if (auto* p = findPlugin())
                if (p->getValue (MasteringPlugin::compare) >= 0.5f)
                    p->setValue (MasteringPlugin::compare, 0.0f);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
        }

        // --batch mastering-live: Analyse, then sounds clicked -- each heard at
        // once (the plugin's settings change with no render), then Match Loudness.
        juce::String runTest()
        {
            juce::String r;
            using P = MasteringPlugin;
            auto settings = [this]
            {
                auto* p = findPlugin();
                return p == nullptr ? juce::String ("no plugin")
                                    : "air " + juce::String (p->getValue (P::air), 1) + ", warmth " + juce::String (p->getValue (P::warmth), 2)
                                      + ", loudness " + juce::String (p->getValue (P::loudness), 1);
            };

            r << "before Analyse: " << settings() << juce::newLine;
            doAnalyse();
            r << "after Analyse (Balanced): " << settings() << "  [" << status.getText() << "]" << juce::newLine;

            const auto balanced = settings();
            float air[2] {};

            for (int i : { 2, 1 })   // Bright, then Warm
            {
                styleButtons[i]->setToggleState (true, juce::sendNotificationSync);   // (as a click: its onClick runs)
                r << styles[i].name << ": " << settings() << juce::newLine;
                air[i - 1] = findPlugin() != nullptr ? findPlugin()->getValue (P::air) : 0.0f;
            }

            r << "changed with each sound: " << (settings() != balanced ? "yes" : "NO") << juce::newLine;
            r << "Bright vs Warm air: " << juce::String (air[1] - air[0], 1) << " dB apart -- "
              << (air[1] - air[0] >= 4.0f ? "clearly audible" : "TOO SUBTLE") << juce::newLine;
            doMatchLoudness();
            r << "Match Loudness: " << settings() << "  [" << status.getText() << "]" << juce::newLine;
            return r;
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            title.setBounds (r.removeFromTop (30));
            r.removeFromTop (8);

            targetLabel.setBounds (r.removeFromTop (18));
            targetBox.setBounds (r.removeFromTop (28));
            r.removeFromTop (10);

            styleLabel.setBounds (r.removeFromTop (18));
            auto row = r.removeFromTop (30);
            const int w = row.getWidth() / styleButtons.size();

            for (auto* b : styleButtons)
                b->setBounds (row.removeFromLeft (w).reduced (2, 0));

            r.removeFromTop (10);
            auto intensityRow = r.removeFromTop (24);
            intensityLabel.setBounds (intensityRow.removeFromLeft (80));
            intensity.setBounds (intensityRow);
            r.removeFromTop (10);

            auto buttons = r.removeFromBottom (30);
            analyseButton.setBounds (buttons.removeFromLeft (90));
            buttons.removeFromLeft (6);
            playButton.setBounds (buttons.removeFromLeft (70));
            buttons.removeFromLeft (6);
            applyButton.setBounds (buttons.removeFromLeft (120));
            removeButton.setBounds (buttons.removeFromRight (80));
            buttons.removeFromRight (6);
            fineTuneButton.setBounds (buttons.removeFromRight (90));
            buttons.removeFromRight (6);
            compareButton.setBounds (buttons.removeFromRight (90));

            r.removeFromBottom (6);
            status.setBounds (r.removeFromBottom (22));
            r.removeFromBottom (4);
            report.setBounds (r);
        }

    private:
        te::Edit& edit;
        std::function<void()> onTargetChanged;

        juce::Label title { {}, "Mastering Assistant" };
        juce::Label targetLabel { {}, "Where is this song going?" }, styleLabel { {}, "What sound do you want?" },
                    intensityLabel { {}, "Intensity" };
        juce::ComboBox targetBox;
        juce::OwnedArray<juce::TextButton> styleButtons;
        juce::Slider intensity;
        juce::TextEditor report;
        juce::Label status;
        juce::TextButton analyseButton { "Analyse" }, playButton { "Play" }, applyButton { "Match Loudness" }, compareButton { "Compare" },
                         fineTuneButton { "Fine-tune..." }, removeButton { "Remove" };

        int styleIndex = 0;
        Analysis analysis;
        Plan plan;
        float loudnessTrim = 0.0f;   // what Match Loudness found the plan's estimate needed (kept for the other sounds)

        void timerCallback() override
        {
            const auto text = edit.getTransport().isPlaying() ? "Stop" : "Play";

            if (playButton.getButtonText() != text)
                playButton.setButtonText (text);
        }

        MasterPanel::Target target() const
        {
            return MasterPanel::getTargets()[(size_t) juce::jlimit (0, (int) MasterPanel::getTargets().size() - 1,
                                                                    targetBox.getSelectedItemIndex())];
        }

        MasteringPlugin* findPlugin() const
        {
            for (auto* p : edit.getMasterPluginList())
                if (auto* m = dynamic_cast<MasteringPlugin*> (p))
                    return m;

            return nullptr;
        }

        void updateButtons()
        {
            const bool has = findPlugin() != nullptr;
            applyButton.setEnabled (analysis.ok && has);
            compareButton.setEnabled (has);
            fineTuneButton.setEnabled (has);
            removeButton.setEnabled (has);

            if (! has)
                compareButton.setToggleState (false, juce::dontSendNotification);
        }

        // Rendering blocks for a moment: show what's happening first.
        void runLater (const juce::String& message, std::function<void()> work)
        {
            status.setText (message, juce::dontSendNotification);
            analyseButton.setEnabled (false);
            applyButton.setEnabled (false);
            edit.getTransport().stop (false, false);   // (it renders the song: not while it plays)
            juce::Component::SafePointer<AssistantComponent> safe (this);

            juce::Timer::callAfterDelay (60, [safe, work]
            {
                if (safe != nullptr)
                {
                    juce::MouseCursor::showWaitCursor();
                    work();
                    juce::MouseCursor::hideWaitCursor();

                    if (safe != nullptr)
                    {
                        safe->analyseButton.setEnabled (true);
                        safe->updateButtons();
                    }
                }
            });
        }

        void refreshPlan()
        {
            if (! analysis.ok)
                return;

            plan = makePlan (analysis, styles[styleIndex], target(), (float) intensity.getValue() / 100.0f);
            report.setText (describe (analysis, plan, styles[styleIndex], target()));
            pushPlan();
        }

        MasteringPlugin* ensurePlugin()
        {
            if (auto* p = findPlugin())
                return p;

            auto created = edit.getPluginCache().createNewPlugin (MasteringPlugin::xmlTypeName, {});
            edit.getMasterPluginList().insertPlugin (created, -1, nullptr);
            MonitorSection::keepLast (edit);
            return findPlugin();
        }

        // The plan, into the master's mastering plugin -- live: what's playing
        // changes at once (the plugin glides to it).
        void pushPlan()
        {
            auto* plugin = analysis.ok ? findPlugin() : nullptr;

            if (plugin == nullptr)
                return;

            using P = MasteringPlugin;
            plugin->setEnabled (true);
            plugin->setValue (P::lowCut, 20.0f);
            plugin->setValue (P::low, plan.eq[0]);
            plugin->setValue (P::lowMid, plan.eq[1]);
            plugin->setValue (P::presence, plan.eq[2]);
            plugin->setValue (P::air, plan.eq[3]);
            plugin->setValue (P::matchAmount, plan.matchAmount);
            plugin->setValue (P::glue, plan.glue);
            plugin->setValue (P::glueLow, plan.glueBand[0]);
            plugin->setValue (P::glueMid, plan.glueBand[1]);
            plugin->setValue (P::glueHigh, plan.glueBand[2]);
            plugin->setValue (P::punch, plan.punch);
            plugin->setValue (P::width, plan.width);
            plugin->setValue (P::character, (float) (int) plan.saturation);
            plugin->setValue (P::warmth, plan.warmth);
            plugin->setValue (P::excite, plan.excite);

            if (plugin->getMatchCurve() != plan.match)
                plugin->setMatchCurve (plan.match);
            plugin->setValue (P::loudness, estimatedDrive() + loudnessTrim);
            plugin->setValue (P::ceiling, plan.ceiling);

            // Compare: the original at about the master's loudness (Match Loudness makes it exact).
            plugin->setValue (P::compareGain, target().lufs - (analysis.lufs + masterFaderDb()));
        }

        float masterFaderDb() const
        {
            auto vp = edit.getMasterVolumePlugin();
            return vp != nullptr ? vp->getVolumeDb() : 0.0f;
        }

        // The limiter drive the plan asks for, the master fader allowed for (the
        // target is what comes out after it); Match Loudness learns the rest.
        float estimatedDrive() const   { return plan.loudness - masterFaderDb(); }

        void doAnalyse()
        {
            juce::AudioBuffer<float> audio;
            double rate = 48000.0;

            if (! renderToBuffer (edit, false, audio, rate))
            {
                analysis = {};
                status.setText ("Nothing to analyse -- the session is empty.", juce::dontSendNotification);
                return;
            }

            analysis = analyse (audio, rate);

            if (! analysis.ok)
            {
                status.setText (analysis.error, juce::dontSendNotification);
                return;
            }

            // Mastered straight away, so every sound can be heard as it's clicked.
            loudnessTrim = 0.0f;
            edit.getUndoManager().beginNewTransaction ("Mastering Assistant");

            if (ensurePlugin() == nullptr)
            {
                status.setText ("Couldn't add the mastering plugin.", juce::dontSendNotification);
                return;
            }

            refreshPlan();

            // Its level set exactly once now, so every sound is heard at the target's
            // loudness (they keep the correction), not judged by being louder.
            const auto level = matchLoudness();
            status.setText ("Mastered " + juce::String (juce::roundToInt (analysis.seconds)) + " s: " + level
                              + ". Press Play and click the sounds to hear each one.", juce::dontSendNotification);
        }

        void doMatchLoudness()
        {
            const auto level = matchLoudness();

            if (level.isNotEmpty())
                status.setText ("Done: " + level + ". Play it, and use Compare.", juce::dontSendNotification);
        }

        // Renders the real master and corrects its level until it lands on the
        // target; what it measures, in words ("" if there's no master to check).
        juce::String matchLoudness()
        {
            auto* plugin = analysis.ok ? findPlugin() : nullptr;

            if (plugin == nullptr)
                return {};

            using P = MasteringPlugin;
            edit.getUndoManager().beginNewTransaction ("Mastering Assistant: match loudness");
            loudnessTrim = 0.0f;
            pushPlan();
            plugin->setValue (P::compare, 0.0f);
            compareButton.setToggleState (false, juce::dontSendNotification);

            // Render the real master and correct until it lands on target.
            const auto t = target();
            float lufs = -100.0f, truePeak = -100.0f;

            for (int pass = 0; pass < 4; ++pass)
            {
                juce::AudioBuffer<float> audio;
                double rate = 48000.0;

                if (! renderToBuffer (edit, true, audio, rate))
                    break;

                lufs = LoudnessMeter::measureIntegrated (audio, rate, &truePeak);
                const float error = t.lufs - lufs;
                const float over = truePeak - t.truePeak;

                if (std::abs (error) < 0.25f && over <= 0.0f)
                    break;

                if (over > 0.0f)
                    plugin->setValue (P::ceiling, plugin->getValue (P::ceiling) - over - 0.1f);

                plugin->setValue (P::loudness, plugin->getValue (P::loudness) + error);
            }

            // Compare: the original, at the master's loudness (both go
            // through the master fader, so it cancels out).
            plugin->setValue (P::compareGain, lufs - (analysis.lufs + masterFaderDb()));
            loudnessTrim = plugin->getValue (P::loudness) - estimatedDrive();   // (the other sounds keep it)

            juce::String done;
            done << juce::String (lufs, 1) << " LUFS, peaks " << juce::String (truePeak, 1) << " dBTP";

            if (std::abs (t.lufs - lufs) > 0.5f)
                done << " (" << juce::String (t.lufs - lufs, 1) << " LU from target -- the limiter is at its limit)";

            updateButtons();
            return done;
        }
    };

    //==============================================================================
    class AssistantWindow : public juce::DocumentWindow
    {
    public:
        AssistantWindow (te::Edit& edit, std::function<void()> targetChanged)
            : juce::DocumentWindow ("Mastering Assistant", PT::panelBg, juce::DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new AssistantComponent (edit, std::move (targetChanged)), true);
            setResizable (true, false);
            setResizeLimits (520, 520, 1200, 1200);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override
        {
            juce::MessageManager::callAsync ([] { MasteringAssistant::close(); });
        }
    };

    std::unique_ptr<AssistantWindow>& window()
    {
        static std::unique_ptr<AssistantWindow> w;
        return w;
    }
}

void MasteringAssistant::show (te::Edit& edit, std::function<void()> onTargetChanged)
{
    if (window() == nullptr)
        window() = std::make_unique<AssistantWindow> (edit, std::move (onTargetChanged));

    window()->toFront (true);
}

void MasteringAssistant::close()
{
    window().reset();
}

juce::String MasteringAssistant::runTest (te::Edit& edit)
{
    AssistantComponent assistant (edit, {});
    return assistant.runTest();
}
