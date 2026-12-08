#include "MasterPanel.h"
#include "MasterTap.h"
#include "MonitorSection.h"
#include "PluginHosting.h"
#include "PluginBrowser.h"
#include "pt/PTColours.h"

namespace
{
    const juce::Identifier targetProp ("tonematicMasterTarget");
    const juce::Identifier referenceProp ("tonematicMasterReference");

    juce::String formatLufs (float v)
    {
        return v <= -69.9f ? juce::String ("--.-") : juce::String (v, 1);
    }

    void drawPanel (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
    {
        g.setColour (PT::panelBg);
        g.fillRoundedRectangle (r.toFloat(), 4.0f);

        if (title.isNotEmpty())
        {
            g.setColour (PT::textDimmed);
            g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
            g.drawText (title, r.reduced (8, 4).removeFromTop (14), juce::Justification::centredLeft);
        }
    }
}

//==============================================================================
const std::vector<MasterPanel::Target>& MasterPanel::getTargets()
{
    static const std::vector<Target> targets
    {
        { "Spotify / YouTube / Tidal  (-14 LUFS)", -14.0f, -1.0f },
        { "Apple Music  (-16 LUFS)",               -16.0f, -1.0f },
        { "Amazon Music  (-14 LUFS, -2 dBTP)",     -14.0f, -2.0f },
        { "SoundCloud / Loud  (-9 LUFS)",           -9.0f, -1.0f },
        { "Club / CD  (-8 LUFS)",                   -8.0f, -0.3f },
        { "Podcast / Spoken word  (-16 LUFS)",     -16.0f, -1.0f },
        { "Broadcast EBU R128  (-23 LUFS)",        -23.0f, -1.0f },
    };

    return targets;
}

MasterPanel::Target MasterPanel::getTarget() const
{
    auto i = juce::jlimit (0, (int) getTargets().size() - 1, (int) edit.state.getProperty (targetProp, 0));
    return getTargets()[(size_t) i];
}

juce::Array<te::Plugin*> MasterPanel::getMasterPlugins (te::Edit& e)
{
    juce::Array<te::Plugin*> plugins;

    for (auto* p : e.getMasterPluginList())
        if (! MonitorSection::isMonitorPlugin (p))   // (the monitor buttons live on the master strip)
            plugins.add (p);

    return plugins;
}

void MasterPanel::addMasterPlugin (te::Edit& e, te::Plugin::Ptr plugin, int index)
{
    if (plugin == nullptr)
        return;

    e.getMasterPluginList().insertPlugin (plugin, index, nullptr);
    MonitorSection::keepLast (e);
    plugin->showWindowExplicitly();
}

//==============================================================================
MasterPanel::MasterPanel (te::Edit& e)
    : edit (e)
{
    for (auto* c : std::initializer_list<juce::Component*> { &targetBox, &resetButton, &loadRefButton, &aButton, &bButton,
                                                            &matchButton, &exportButton, &assistantButton, &masterFader, &reportButton })
        addAndMakeVisible (c);

    reportButton.setTooltip ("The loudness report: copy it, or save it as a text file (for a delivery note)");
    reportButton.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addItem ("Copy Loudness Report", [this] { juce::SystemClipboard::copyTextToClipboard (makeReport()); });
        menu.addItem ("Save Loudness Report...", [this]
        {
            chooser = std::make_shared<juce::FileChooser> ("Save the loudness report",
                                                           (edit.editFileRetriever ? edit.editFileRetriever().getParentDirectory()
                                                                                   : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory))
                                                               .getChildFile (edit.getName() + " - loudness report.txt"), "*.txt");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [sp = juce::Component::SafePointer<MasterPanel> (this)] (const juce::FileChooser& fc)
            {
                if (sp != nullptr && fc.getResult() != juce::File())
                    fc.getResult().withFileExtension ("txt").replaceWithText (sp->makeReport());
            });
        });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (reportButton));
    };

    int id = 1;

    for (auto& t : getTargets())
        targetBox.addItem (t.name, id++);

    targetBox.setSelectedItemIndex ((int) edit.state.getProperty (targetProp, 0), juce::dontSendNotification);
    targetBox.setTooltip ("Where the master is going -- sets the loudness and true-peak targets the meters compare against");
    targetBox.onChange = [this]
    {
        edit.state.setProperty (targetProp, targetBox.getSelectedItemIndex(), nullptr);
        repaint();
    };

    resetButton.setTooltip ("Start measuring again (integrated loudness, loudness range, peak maxima, average spectrum)");
    resetButton.onClick = [this] { resetMeters(); };

    loadRefButton.setTooltip ("Load a finished track to compare your master with (any audio file)");
    loadRefButton.onClick = [this]
    {
        chooser = std::make_shared<juce::FileChooser> ("Load a reference track", juce::File(),
                                                       edit.engine.getAudioFileFormatManager().readFormatManager.getWildcardForAllFormats());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this, sp = juce::Component::SafePointer<MasterPanel> (this)] (const juce::FileChooser& fc)
        {
            if (sp != nullptr && fc.getResult().existsAsFile())
            {
                edit.state.setProperty (referenceProp, fc.getResult().getFullPathName(), nullptr);
                loadReference (fc.getResult());
            }
        });
    };

    aButton.setTooltip ("Hear your mix");
    bButton.setTooltip ("Hear the reference track instead, at the same point in time");
    aButton.onClick = [this] { setB (false); };
    bButton.onClick = [this] { setB (true); };
    matchButton.setToggleState (true, juce::dontSendNotification);
    matchButton.setTooltip ("Play the reference at your mix's loudness, so you compare tone and punch rather than volume");

    exportButton.setTooltip ("Render the master to a file");
    exportButton.onClick = [this] { if (onExport) onExport(); };
    assistantButton.setColour (juce::TextButton::buttonColourId, PT::toolSelected);
    assistantButton.setTooltip ("Let ToneMatic listen to your mix and build a master for it");
    assistantButton.onClick = [this] { if (onAssistant) onAssistant(); };

    masterFader.setSliderStyle (juce::Slider::LinearVertical);
    masterFader.getProperties().set ("tonematicFader", true);   // a console fader with its scale, as in the Mix window
    masterFader.setRange (-60.0, 6.0, 0.1);
    masterFader.setSkewFactorFromMidPoint (-12.0);
    masterFader.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);   // (its level drawn under it, paint())
    masterFader.setDoubleClickReturnValue (true, 0.0);
    masterFader.setScrollWheelEnabled (false);
    masterFader.onValueChange = [this]
    {
        if (auto vp = edit.getMasterVolumePlugin())
            vp->setVolumeDb ((float) masterFader.getValue());

        repaint (faderArea);
    };

    if (auto vp = edit.getMasterVolumePlugin())
        masterFader.setValue (vp->getVolumeDb(), juce::dontSendNotification);

    setB (false);

    if (auto path = edit.state.getProperty (referenceProp).toString(); path.isNotEmpty() && juce::File (path).existsAsFile())
        loadReference (juce::File (path));
}

MasterPanel::~MasterPanel()
{
    stopTimer();
    MasterTap::setAnalysing (false);
    MasterTap::setPlayingReference (false);
    MasterTap::setReference (nullptr);
}

void MasterPanel::visibilityChanged()
{
    const bool showing = isShowing();
    MasterTap::setAnalysing (showing);

    if (showing)
    {
        startTimerHz (30);
    }
    else
    {
        stopTimer();
        setB (false); // leaving the tab always goes back to the mix
    }
}

void MasterPanel::resetMeters()
{
    mixMeter.reset();
    refMeter.reset();
    history.clear();
    std::fill (spectrumSum.begin(), spectrumSum.end(), 0.0);
    std::fill (spectrumPeak.begin(), spectrumPeak.end(), -120.0f);
    spectrumFrames = 0;
    overs = 0;
    overNow = false;
    maxShortTerm = maxMomentary = LoudnessMeter::silence;
    repaint();
}

std::vector<float> MasterPanel::getAverageSpectrumDb (double& binHz) const
{
    binHz = (meterRate > 0.0 ? meterRate : 48000.0) / fftSize;

    if (spectrumFrames == 0)
        return {};

    std::vector<float> db (spectrumSum.size());
    const double scale = 4.0 / fftSize;

    for (size_t i = 0; i < db.size(); ++i)
        db[i] = (float) (10.0 * std::log10 (juce::jmax (1.0e-20, spectrumSum[i] / spectrumFrames * scale * scale)));

    return db;
}

//==============================================================================
void MasterPanel::setB (bool b)
{
    b = b && MasterTap::hasReference();
    MasterTap::setPlayingReference (b);
    aButton.setColour (juce::TextButton::buttonColourId, b ? PT::buttonFace : PT::fxLit.darker (0.3f));
    bButton.setColour (juce::TextButton::buttonColourId, b ? PT::chordColour.darker (0.2f) : PT::buttonFace);
    bButton.setEnabled (MasterTap::hasReference());
    repaint();
}

void MasterPanel::updateReferenceGain()
{
    float gainDb = 0.0f;
    auto mix = mixMeter.getIntegrated();

    if (matchButton.getToggleState() && referenceLufs > -70.0f && mix > -70.0f)
        gainDb = juce::jlimit (-24.0f, 24.0f, mix - referenceLufs);

    MasterTap::setReferenceGain (juce::Decibels::decibelsToGain (gainDb));
}

void MasterPanel::loadReference (const juce::File& file)
{
    loadingReference = true;
    referenceName = file.getFileNameWithoutExtension();
    MasterTap::setPlayingReference (false);
    repaint();

    const auto rate = MasterTap::getSampleRate();
    auto& formats = edit.engine.getAudioFileFormatManager().readFormatManager;
    juce::Component::SafePointer<MasterPanel> safe (this);

    juce::Thread::launch ([safe, file, rate, &formats]
    {
        std::shared_ptr<juce::AudioBuffer<float>> audio;
        float lufs = LoudnessMeter::silence, truePeak = LoudnessMeter::silence;

        if (std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
            reader != nullptr && reader->lengthInSamples > 0 && reader->lengthInSamples < (juce::int64) (reader->sampleRate * 60 * 30))
        {
            const int channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
            juce::AudioBuffer<float> raw (channels, (int) reader->lengthInSamples);
            reader->read (&raw, 0, raw.getNumSamples(), 0, true, channels > 1);

            const double ratio = reader->sampleRate / rate;
            const int outLength = (int) (raw.getNumSamples() / ratio);
            audio = std::make_shared<juce::AudioBuffer<float>> (channels, outLength);

            for (int ch = 0; ch < channels; ++ch)
            {
                juce::LagrangeInterpolator interpolator;
                interpolator.process (ratio, raw.getReadPointer (ch), audio->getWritePointer (ch), outLength);
            }

            lufs = LoudnessMeter::measureIntegrated (*audio, rate, &truePeak);
        }

        auto spectrum = audio != nullptr ? averageSpectrumDb (*audio, rate) : std::vector<float>();

        juce::MessageManager::callAsync ([safe, audio, lufs, truePeak, spectrum]
        {
            if (auto* panel = safe.getComponent())
            {
                panel->loadingReference = false;
                panel->referenceLufs = lufs;
                panel->referenceTruePeak = truePeak;
                panel->referenceSpectrum = spectrum;

                if (audio == nullptr)
                    panel->referenceName = "(couldn't read the file)";

                MasterTap::setReference (audio);
                panel->setB (false);
            }
        });
    });
}

//==============================================================================
void MasterPanel::timerCallback()
{
    const auto rate = MasterTap::getSampleRate();

    if (rate != meterRate)
    {
        meterRate = rate;
        mixMeter.prepare (rate);
        refMeter.prepare (rate);
        history.clear();
    }

    // Keep the reference playing from wherever the transport is.
    auto& transport = edit.getTransport();
    const bool playing = transport.isPlaying();
    const auto seconds = transport.getPosition().inSeconds();
    MasterTap::setTransportPlaying (playing);

    if (! playing || std::abs (MasterTap::getReferencePosition() - seconds) > 0.25)
        MasterTap::setReferencePosition (seconds);

    wasPlaying = playing;

    frames.resize (8192 * 2);

    for (int n; (n = MasterTap::readFrames (frames.data(), 8192)) > 0;)
        analyse (frames.data(), n);

    if (samplesSinceFft >= fftSize / 4)
    {
        samplesSinceFft = 0;
        runFft();
    }

    for (auto& p : peakHold)
        p *= 0.93f;

    updateReferenceGain();

    // The target can also change in the Mastering Assistant.
    if (auto t = (int) edit.state.getProperty (targetProp, 0); t != targetBox.getSelectedItemIndex())
        targetBox.setSelectedItemIndex (t, juce::dontSendNotification);

    // The chain, when it changes (plugins added/removed/bypassed elsewhere).
    juce::String signature;

    for (auto* p : getMasterPlugins (edit))
        signature << p->itemID.toString() << (p->isEnabled() ? "+" : "-");

    if (signature != chainSignature)
    {
        chainSignature = signature;
        repaint (chainArea);
    }

    if (auto vp = edit.getMasterVolumePlugin())
        if (! masterFader.isMouseButtonDown() && std::abs (masterFader.getValue() - vp->getVolumeDb()) > 0.05)
        {
            masterFader.setValue (vp->getVolumeDb(), juce::dontSendNotification);
            repaint (faderArea);
        }

    repaint (readoutArea.getUnion (historyArea).getUnion (scopeArea).getUnion (correlationArea)
                        .getUnion (spectrumArea).getUnion (meterArea).getUnion (refInfoArea));
}

void MasterPanel::analyse (const float* data, int numFrames)
{
    const bool reference = MasterTap::isPlayingReference();
    auto& meter = reference ? refMeter : mixMeter;

    std::vector<float> left ((size_t) numFrames), right ((size_t) numFrames);

    for (int i = 0; i < numFrames; ++i)
    {
        left[(size_t) i] = data[i * 2];
        right[(size_t) i] = data[i * 2 + 1];
    }

    meter.process (left.data(), right.data(), numFrames);

    // Overs and the loudest moments (the mix only).
    if (! reference)
    {
        const float ceiling = juce::Decibels::decibelsToGain (getTarget().truePeak);

        // One over lasts until the output has stayed under the ceiling for 50 ms
        // (a waveform crosses it every cycle while it's too hot).
        const int release = juce::roundToInt (meterRate * 0.05);

        for (int i = 0; i < numFrames; ++i)
        {
            if (std::abs (left[(size_t) i]) > ceiling || std::abs (right[(size_t) i]) > ceiling)
            {
                if (! overNow)
                    ++overs;

                overNow = true;
                samplesUnderCeiling = 0;
            }
            else if (overNow && ++samplesUnderCeiling >= release)
            {
                overNow = false;
            }
        }

        maxShortTerm = juce::jmax (maxShortTerm, meter.getShortTerm());
        maxMomentary = juce::jmax (maxMomentary, meter.getMomentary());
    }

    const double a = std::exp (-1.0 / (0.3 * meterRate)); // ~300 ms correlation window

    for (int i = 0; i < numFrames; ++i)
    {
        const float l = left[(size_t) i], r = right[(size_t) i];
        peakHold[0] = juce::jmax (peakHold[0], std::abs (l));
        peakHold[1] = juce::jmax (peakHold[1], std::abs (r));

        corrLR = a * corrLR + (1.0 - a) * l * r;
        corrLL = a * corrLL + (1.0 - a) * l * l;
        corrRR = a * corrRR + (1.0 - a) * r * r;

        if ((i & 1) == 0)
        {
            scope[(size_t) scopePos] = { (l - r) * 0.7071f, (l + r) * 0.7071f }; // side, mid
            scopePos = (scopePos + 1) % scopeSize;
        }

        spectrumRing[(size_t) spectrumPos] = 0.5f * (l + r);
        spectrumPos = (spectrumPos + 1) % fftSize;
    }

    correlation = corrLL * corrRR > 1.0e-10 ? (float) (corrLR / std::sqrt (corrLL * corrRR)) : 0.0f;
    samplesSinceFft += numFrames;

    samplesSinceHistory += numFrames;
    const int historyStep = juce::roundToInt (meterRate * 0.1);

    while (samplesSinceHistory >= historyStep)
    {
        samplesSinceHistory -= historyStep;
        history.push_back ({ meter.getShortTerm(), meter.getMomentary(), reference });

        while (history.size() > 600) // a minute
            history.pop_front();
    }
}

void MasterPanel::runFft()
{
    for (int i = 0; i < fftSize; ++i)
        fftData[(size_t) i] = spectrumRing[(size_t) ((spectrumPos + i) % fftSize)];

    std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
    window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    const float scale = 4.0f / fftSize; // Hann window, one-sided
    const bool accumulate = edit.getTransport().isPlaying() && ! MasterTap::isPlayingReference();
    bool anySignal = false;

    for (size_t i = 0; i < spectrumDb.size(); ++i)
    {
        const float mag = fftData[i] * scale;
        const float db = juce::Decibels::gainToDecibels (mag, -120.0f);
        spectrumDb[i] = juce::jmax (db, spectrumDb[i] - 2.0f); // fall back gently

        if (! MasterTap::isPlayingReference())
            spectrumPeak[i] = juce::jmax (spectrumPeak[i], db);
        anySignal = anySignal || db > -100.0f;
    }

    if (accumulate && anySignal)
    {
        for (size_t i = 0; i < spectrumSum.size(); ++i)
            spectrumSum[i] += (double) fftData[i] * fftData[i];

        ++spectrumFrames;
    }
}

//==============================================================================
void MasterPanel::resized()
{
    auto r = getLocalBounds().reduced (8);

    // The controls: one row, or two in a narrow window (target and
    // actions, then the reference A/B).
    const bool twoRows = r.getWidth() < 1050;
    auto top = r.removeFromTop (28);
    auto refRow = top;

    if (twoRows)
    {
        r.removeFromTop (6);
        refRow = r.removeFromTop (28);
    }

    targetBox.setBounds (top.removeFromLeft (juce::jmin (270, top.getWidth() / 3)));
    top.removeFromLeft (6);
    resetButton.setBounds (top.removeFromLeft (100));
    assistantButton.setBounds (top.removeFromRight (160));
    top.removeFromRight (6);
    exportButton.setBounds (top.removeFromRight (120));
    top.removeFromRight (6);
    reportButton.setBounds (top.removeFromRight (64));
    top.removeFromRight (6);

    if (! twoRows)
    {
        top.removeFromLeft (16);
        refRow = top;
    }

    loadRefButton.setBounds (refRow.removeFromLeft (124));
    refRow.removeFromLeft (4);
    aButton.setBounds (refRow.removeFromLeft (64));
    bButton.setBounds (refRow.removeFromLeft (100));
    refRow.removeFromLeft (6);
    matchButton.setBounds (refRow.removeFromLeft (100));
    refInfoArea = refRow;

    r.removeFromTop (8);

    chainArea = r.removeFromLeft (juce::jlimit (170, 250, r.getWidth() / 4));
    r.removeFromLeft (8);

    auto strip = r.removeFromRight (100);   // (room for the fader's dB scale)
    r.removeFromRight (8);
    faderArea = strip;
    auto inner = strip.reduced (6).withTrimmedTop (18);
    faderValueArea = inner.removeFromBottom (20);
    meterArea = inner.removeFromRight (26);
    inner.removeFromRight (4);
    masterFader.setBounds (inner);

    readoutRows = r.getWidth() < 760 ? 2 : 1;
    readoutArea = r.removeFromTop (readoutRows == 1 ? 108 : 2 * 92 + 8);
    r.removeFromTop (8);

    spectrumArea = r.removeFromBottom (juce::jmax (120, r.getHeight() * 2 / 5));
    r.removeFromBottom (8);

    auto scopeSide = juce::jmin (r.getHeight(), 260, r.getWidth() / 2);
    auto right = r.removeFromRight (scopeSide);
    correlationArea = right.removeFromBottom (34);
    right.removeFromBottom (4);
    scopeArea = right;
    r.removeFromRight (8);
    historyArea = r;
}

void MasterPanel::paint (juce::Graphics& g)
{
    g.fillAll (PT::windowBg);

    // Reference status, next to the A/B buttons.
    {
        g.setFont (juce::FontOptions (12.0f));
        g.setColour (PT::textSecondary);
        juce::String text;

        if (loadingReference)
            text = "Loading " + referenceName + "...";
        else if (MasterTap::hasReference())
            text = referenceName + "   " + formatLufs (referenceLufs) + " LUFS";
        else
            text = "No reference loaded";

        g.drawText (text, refInfoArea.reduced (6, 0), juce::Justification::centredLeft, true);
    }

    paintChain (g);
    paintReadouts (g);
    paintHistory (g);
    paintScope (g);
    paintSpectrum (g);

    drawPanel (g, faderArea, "MASTER");
    paintMasterMeter (g);

    // The fader's level, in full (a text box under an 80-pixel strip cut it off).
    g.setColour (PT::textPrimary);
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText (juce::String (masterFader.getValue(), 1) + " dB", faderValueArea, juce::Justification::centred);
}

//==============================================================================
juce::Rectangle<int> MasterPanel::chainRowBounds (int row) const
{
    return { chainArea.getX() + 8, chainArea.getY() + 26 + row * (chainRowHeight + 4), chainArea.getWidth() - 16, chainRowHeight };
}

int MasterPanel::chainRowAt (juce::Point<int> p) const
{
    const auto count = getMasterPlugins (edit).size();

    for (int row = 0; row <= count; ++row)
        if (chainRowBounds (row).contains (p))
            return row;

    return -1;
}

void MasterPanel::paintChain (juce::Graphics& g)
{
    drawPanel (g, chainArea, "MASTER CHAIN  (top to bottom)");

    auto plugins = getMasterPlugins (edit);

    for (int i = 0; i <= plugins.size(); ++i)
    {
        auto r = chainRowBounds (i);

        if (r.getBottom() > chainArea.getBottom() - 40)
            break;

        if (i == plugins.size())
        {
            g.setColour (PT::headerBg);
            g.fillRoundedRectangle (r.toFloat(), 3.0f);
            g.setColour (PT::buttonFace.brighter (0.2f));
            g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 3.0f, 1.0f);
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (12.5f));
            g.drawText ("+  Add Plugin...", r, juce::Justification::centred);
            break;
        }

        auto* p = plugins[i];
        const bool on = p->isEnabled();
        const bool dragged = i == dragRow && dropRow >= 0;

        g.setColour ((on ? PT::insertActive : PT::insertBypassed).withAlpha (dragged ? 0.5f : 1.0f));
        g.fillRoundedRectangle (r.toFloat(), 3.0f);

        g.setColour (on ? PT::fxLit : PT::textDimmed);
        g.fillEllipse ((float) r.getX() + 8.0f, (float) r.getCentreY() - 4.0f, 8.0f, 8.0f);

        g.setColour (PT::textDimmed);
        g.setFont (juce::FontOptions (10.5f));
        g.drawText (juce::String (i + 1), r.withTrimmedLeft (22).withWidth (14), juce::Justification::centredLeft);

        g.setColour (on ? PT::textPrimary : PT::textSecondary);
        g.setFont (juce::FontOptions (12.5f));
        g.drawText (p->getName(), r.withTrimmedLeft (38).withTrimmedRight (6), juce::Justification::centredLeft, true);
    }

    if (dragRow >= 0 && dropRow >= 0)
    {
        auto r = chainRowBounds (dropRow);
        g.setColour (PT::fxLit);
        g.fillRect (r.getX(), r.getY() - 3, r.getWidth(), 2);
    }

    g.setColour (PT::textDimmed);
    g.setFont (juce::FontOptions (10.5f));
    g.drawFittedText ("Click: open  |  Dot: bypass  |  Drag: reorder\nRight-click: options. Runs before the master fader.",
                      chainArea.reduced (10, 6).removeFromBottom (30), juce::Justification::bottomLeft, 2);
}

void MasterPanel::mouseDown (const juce::MouseEvent& e)
{
    dragRow = dropRow = -1;
    const auto row = chainRowAt (e.getPosition());

    if (row < 0)
        return;

    auto plugins = getMasterPlugins (edit);

    if (row == plugins.size())
    {
        te::Edit* editPtr = &edit;
        PluginBrowser::show (edit, "Master", false, [editPtr] (te::Plugin::Ptr p) { addMasterPlugin (*editPtr, p); });
        return;
    }

    auto* p = plugins[row];
    auto bounds = chainRowBounds (row);

    if (e.mods.isPopupMenu())
    {
        PluginHosting::showInsertOptionsMenu (*p, *this, localAreaToGlobal (bounds));
    }
    else if (e.x < bounds.getX() + 22)
    {
        edit.getUndoManager().beginNewTransaction (p->isEnabled() ? "Bypass " + p->getName() : "Enable " + p->getName());
        p->setEnabled (! p->isEnabled());
        repaint (chainArea);
    }
    else
    {
        dragRow = row;
        dragStartY = e.y;
    }
}

void MasterPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (dragRow < 0 || (dropRow < 0 && std::abs (e.y - dragStartY) < 5))
        return;

    const auto count = getMasterPlugins (edit).size();
    const auto first = chainRowBounds (0).getY();
    dropRow = juce::jlimit (0, count, (e.y - first + (chainRowHeight + 4) / 2) / (chainRowHeight + 4));
    repaint (chainArea);
}

void MasterPanel::mouseUp (const juce::MouseEvent&)
{
    if (dragRow < 0)
        return;

    auto plugins = getMasterPlugins (edit);

    if (auto* p = plugins[dragRow])
    {
        if (dropRow < 0)
        {
            p->showWindowExplicitly();
        }
        else
        {
            const auto newIndex = juce::jlimit (0, plugins.size() - 1, dropRow > dragRow ? dropRow - 1 : dropRow);

            if (newIndex != dragRow)
            {
                auto parent = p->state.getParent();
                auto& um = edit.getUndoManager();
                um.beginNewTransaction ("Move " + p->getName());
                parent.moveChild (parent.indexOf (p->state), parent.indexOf (plugins[newIndex]->state), &um);
            }
        }
    }

    dragRow = dropRow = -1;
    repaint (chainArea);
}

void MasterPanel::mouseDoubleClick (const juce::MouseEvent&) {}

//==============================================================================
void MasterPanel::paintReadouts (juce::Graphics& g)
{
    const bool reference = MasterTap::isPlayingReference();
    const auto& m = reference ? refMeter : mixMeter;
    const auto target = getTarget();

    auto r = readoutArea;
    const int gap = 8;

    // One row of five, or (narrow) Integrated + Short-term over Momentary,
    // True Peak and Loudness Range.
    auto boxBounds = [&] (int index)
    {
        if (readoutRows == 1)
        {
            const int w = (r.getWidth() - gap * 5) / 6;
            return juce::Rectangle<int> (r.getX() + index * (w + gap), r.getY(), w, r.getHeight());
        }

        // (Narrow: three over three.)
        const int rowHeight = (r.getHeight() - gap) / 2;
        const int w = (r.getWidth() - gap * 2) / 3;
        return juce::Rectangle<int> (r.getX() + (index % 3) * (w + gap), index < 3 ? r.getY() : r.getBottom() - rowHeight, w, rowHeight);
    };

    auto box = [&] (int index, const juce::String& title, const juce::String& value, const juce::String& unit,
                    juce::Colour colour, const juce::String& note, bool big)
    {
        auto b = boxBounds (index);
        drawPanel (g, b, title);
        auto inner = b.reduced (8, 6).withTrimmedTop (16);

        const float size = juce::jlimit (16.0f, big ? 36.0f : 28.0f, (float) inner.getWidth() / 4.2f);
        juce::Font valueFont (juce::FontOptions (size, juce::Font::bold));
        auto valueArea = inner.removeFromTop ((int) size + 8);

        g.setColour (colour);
        g.setFont (valueFont);
        g.drawText (value, valueArea, juce::Justification::centredLeft);

        g.setColour (PT::textDimmed);
        g.setFont (juce::FontOptions (11.0f));
        const int valueWidth = (int) juce::GlyphArrangement::getStringWidth (valueFont, value);
        g.drawText (unit, valueArea.withTrimmedLeft (valueWidth + 5), juce::Justification::centredLeft);

        g.setColour (PT::textSecondary);
        g.drawFittedText (note, inner, juce::Justification::topLeft, 2);
    };

    const auto integrated = m.getIntegrated();
    juce::Colour intColour = PT::textPrimary;
    juce::String intNote = "Target " + juce::String (target.lufs, 1) + " LUFS";

    if (integrated > -70.0f)
    {
        const auto diff = integrated - target.lufs;
        intColour = std::abs (diff) <= 1.0f ? PT::fxLit : diff > 0.0f ? PT::muteLit : PT::monitorLit;
        intNote << "  |  " << (diff >= 0 ? "+" : "") << juce::String (diff, 1) << " LU"
                << (std::abs (diff) <= 1.0f ? "  (on target)" : diff > 0.0f ? "  (louder: will be turned down)" : "  (quieter)");
    }
    else
    {
        intNote << "  |  play the song through";
    }

    box (0, reference ? "INTEGRATED  (REFERENCE)" : "INTEGRATED", formatLufs (integrated), "LUFS", intColour, intNote, true);
    box (1, "SHORT-TERM  (3 s)", formatLufs (m.getShortTerm()), "LUFS", PT::textPrimary, "The loudness right now", false);
    box (2, "MOMENTARY  (0.4 s)", formatLufs (m.getMomentary()), "LUFS", PT::textPrimary, "Hits and transients", false);

    const auto tp = m.getTruePeakDb();
    box (3, "TRUE PEAK  (max)", tp <= -99.0f ? juce::String ("--.-") : juce::String (tp, 1), "dBTP",
         tp > target.truePeak ? PT::recordLit : PT::textPrimary,
         "Ceiling " + juce::String (target.truePeak, 1) + " dBTP" + (tp > target.truePeak ? "  (too hot)" : ""), false);

    const auto lra = m.getLoudnessRange();
    juce::String lraNote = m.getMeasuredSeconds() < 10.0 || integrated <= -70.0f ? "Needs a longer stretch"
                         : lra < 4.0f ? "Very even (heavily compressed)"
                         : lra < 9.0f ? "Typical for pop / rock"
                                      : "Dynamic (lots of contrast)";
    box (4, "LOUDNESS RANGE", m.getMeasuredSeconds() < 3.0 || integrated <= -70.0f ? juce::String ("--") : juce::String (lra, 1), "LU", PT::textPrimary, lraNote, false);

    // Dynamics: PLR (true peak over integrated loudness -- below ~6 dB a master is
    // squashed; streaming services favour more), and the overs above the ceiling.
    const bool havePlr = integrated > -70.0f && tp > -99.0f;
    const float plr = havePlr ? tp - integrated : 0.0f;
    juce::String dynNote = havePlr ? (plr < 6.0f ? "Squashed (little punch left)" : plr < 9.0f ? "Loud and dense" : "Room to breathe")
                                   : "Needs the song playing";
    if (! reference)
        dynNote << "  |  Overs: " << overs;

    box (5, "DYNAMICS  (PLR)", havePlr ? juce::String (plr, 1) : juce::String ("--"), "dB",
         havePlr && plr < 6.0f ? PT::muteLit : PT::textPrimary, dynNote, false);
}

void MasterPanel::paintHistory (juce::Graphics& g)
{
    drawPanel (g, historyArea, "LOUDNESS HISTORY  (last minute, short-term)");

    auto plot = historyArea.reduced (34, 22).withTrimmedTop (4).toFloat();
    const float top = 0.0f, bottom = -42.0f;
    auto yFor = [&] (float lufs) { return juce::jmap (juce::jlimit (bottom, top, lufs), top, bottom, plot.getY(), plot.getBottom()); };

    g.setFont (juce::FontOptions (10.0f));

    for (float v = 0.0f; v >= bottom; v -= 6.0f)
    {
        g.setColour (PT::gridLine.brighter (0.2f));
        g.drawHorizontalLine ((int) yFor (v), plot.getX(), plot.getRight());
        g.setColour (PT::textDimmed);
        g.drawText (juce::String ((int) v), juce::Rectangle<float> (plot.getX() - 32.0f, yFor (v) - 6.0f, 28.0f, 12.0f), juce::Justification::centredRight);
    }

    // The target, dashed.
    {
        auto y = yFor (getTarget().lufs);
        const float dashes[] = { 6.0f, 4.0f };
        g.setColour (PT::fxLit.withAlpha (0.8f));
        g.drawDashedLine ({ plot.getX(), y, plot.getRight(), y }, dashes, 2, 1.2f);
        g.drawText ("target", juce::Rectangle<float> (plot.getRight() - 44.0f, y - 14.0f, 44.0f, 12.0f), juce::Justification::centredRight);
    }

    if (history.size() < 2)
    {
        g.setColour (PT::textDimmed);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Press play -- the meters follow the master output.", plot, juce::Justification::centred);
        return;
    }

    const float step = plot.getWidth() / 599.0f;
    const float x0 = plot.getRight() - step * (float) (history.size() - 1);

    for (int pass = 0; pass < 2; ++pass)
    {
        juce::Path path;
        bool started = false;
        bool lastRef = false;

        auto flush = [&]
        {
            if (! started)
                return;

            g.setColour (pass == 0 ? PT::textDimmed.withAlpha (0.6f) : (lastRef ? PT::chordColour : PT::automationLine));
            g.strokePath (path, juce::PathStrokeType (pass == 0 ? 1.0f : 2.0f));
            path.clear();
            started = false;
        };

        for (size_t i = 0; i < history.size(); ++i)
        {
            auto& h = history[i];
            const float v = pass == 0 ? h.momentary : h.shortTerm;

            if (h.reference != lastRef)
                flush();

            lastRef = h.reference;

            if (v <= -69.9f)
            {
                flush();
                continue;
            }

            const juce::Point<float> pt (x0 + step * (float) i, yFor (v));

            if (! started)
                path.startNewSubPath (pt), started = true;
            else
                path.lineTo (pt);
        }

        flush();
    }
}

void MasterPanel::paintScope (juce::Graphics& g)
{
    drawPanel (g, scopeArea, "STEREO");

    auto square = scopeArea.reduced (10).withTrimmedTop (12);
    auto side = juce::jmin (square.getWidth(), square.getHeight());
    square = square.withSizeKeepingCentre (side, side);
    auto c = square.getCentre().toFloat();
    const float radius = side * 0.5f;

    g.setColour (PT::gridLine.brighter (0.3f));
    g.drawEllipse (square.toFloat(), 1.0f);
    g.drawLine (c.x - radius, c.y, c.x + radius, c.y, 1.0f);
    g.drawLine (c.x, c.y - radius, c.x, c.y + radius, 1.0f);
    const float d = radius * 0.7071f;
    g.drawLine (c.x - d, c.y - d, c.x + d, c.y + d, 0.6f);
    g.drawLine (c.x - d, c.y + d, c.x + d, c.y - d, 0.6f);

    g.setColour (PT::textDimmed);
    g.setFont (juce::FontOptions (10.0f));
    g.drawText ("L", juce::Rectangle<float> (c.x - d - 14.0f, c.y - d - 14.0f, 12.0f, 12.0f), juce::Justification::centred);
    g.drawText ("R", juce::Rectangle<float> (c.x + d + 2.0f, c.y - d - 14.0f, 12.0f, 12.0f), juce::Justification::centred);
    g.drawText ("M", juce::Rectangle<float> (c.x - 6.0f, (float) square.getY() - 12.0f, 12.0f, 12.0f), juce::Justification::centred);

    // Normalise to the loudest recent point, so quiet material still shows
    // its shape (the shape is what matters, not the size).
    float maxAbs = 0.05f;

    for (auto& p : scope)
        maxAbs = juce::jmax (maxAbs, std::abs (p.x), std::abs (p.y));

    const float k = radius * 0.9f / maxAbs;
    g.setColour ((MasterTap::isPlayingReference() ? PT::chordColour : PT::automationLine).withAlpha (0.55f));

    for (auto& p : scope)
        g.fillRect (c.x + p.x * k - 0.75f, c.y - p.y * k - 0.75f, 1.5f, 1.5f);

    // Correlation: +1 mono-compatible, 0 wide, below 0 out of phase.
    auto bar = correlationArea.reduced (2);
    g.setColour (PT::panelBg);
    g.fillRoundedRectangle (bar.toFloat(), 4.0f);
    auto track = bar.reduced (30, 12).toFloat();
    g.setColour (PT::recessedBg);
    g.fillRect (track);
    g.setColour (PT::textDimmed);
    g.drawText ("-1", bar.withWidth (28), juce::Justification::centred);
    g.drawText ("+1", bar.withTrimmedLeft (bar.getWidth() - 28), juce::Justification::centred);
    g.drawVerticalLine ((int) track.getCentreX(), track.getY() - 3.0f, track.getBottom() + 3.0f);

    const float x = juce::jmap (juce::jlimit (-1.0f, 1.0f, correlation), -1.0f, 1.0f, track.getX(), track.getRight());
    g.setColour (correlation < 0.0f ? PT::recordLit : correlation < 0.3f ? PT::soloLit : PT::fxLit);
    g.fillRect (juce::Rectangle<float> (juce::jmin (x, track.getCentreX()), track.getY(), std::abs (x - track.getCentreX()) + 1.0f, track.getHeight()));
    g.fillRect (x - 2.0f, track.getY() - 3.0f, 4.0f, track.getHeight() + 6.0f);

    g.setColour (PT::textSecondary);
    g.setFont (juce::FontOptions (10.0f));
    // (above the bar, clear of the marker)
    g.drawText ("PHASE " + juce::String (correlation, 2), bar.withTrimmedLeft (30).withHeight (11), juce::Justification::centredLeft);
}

void MasterPanel::paintSpectrum (juce::Graphics& g)
{
    drawPanel (g, spectrumArea, "SPECTRUM  (3 dB/oct slope: a balanced mix looks roughly flat)");

    auto plot = spectrumArea.reduced (34, 20).withTrimmedTop (6).toFloat();
    const float minDb = -78.0f, maxDb = -6.0f;
    const double binHz = (meterRate > 0.0 ? meterRate : 48000.0) / fftSize;

    auto xFor = [&] (double hz) { return plot.getX() + plot.getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0)); };
    auto yFor = [&] (float db) { return juce::jmap (juce::jlimit (minDb, maxDb, db), maxDb, minDb, plot.getY(), plot.getBottom()); };

    g.setFont (juce::FontOptions (10.0f));

    for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        auto x = xFor (hz);
        g.setColour (PT::gridLine.brighter (0.2f));
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
        g.setColour (PT::textDimmed);
        g.drawText (hz >= 1000.0 ? juce::String ((int) (hz / 1000)) + "k" : juce::String ((int) hz),
                    juce::Rectangle<float> (x - 16.0f, plot.getBottom() + 2.0f, 32.0f, 12.0f), juce::Justification::centred);
    }

    for (float db = maxDb; db >= minDb; db -= 12.0f)
    {
        g.setColour (PT::gridLine.brighter (0.2f));
        g.drawHorizontalLine ((int) yFor (db), plot.getX(), plot.getRight());
    }

    // One value per pixel column: the loudest bin under it, tilted 3 dB/oct around 1 kHz.
    juce::Path line, fill;
    const int columns = (int) plot.getWidth();

    for (int px = 0; px <= columns; ++px)
    {
        const double f1 = 20.0 * std::pow (1000.0, (double) px / columns);
        const double f2 = 20.0 * std::pow (1000.0, (double) (px + 1) / columns);
        const int b1 = juce::jlimit (1, (int) spectrumDb.size() - 1, (int) (f1 / binHz));
        const int b2 = juce::jlimit (b1, (int) spectrumDb.size() - 1, (int) (f2 / binHz));

        float v = -120.0f;

        for (int b = b1; b <= b2; ++b)
            v = juce::jmax (v, spectrumDb[(size_t) b]);

        v += 3.0f * (float) std::log2 (f1 / 1000.0);
        const juce::Point<float> p (plot.getX() + (float) px, yFor (v));

        if (px == 0)
        {
            line.startNewSubPath (p);
            fill.startNewSubPath (plot.getX(), plot.getBottom());
        }
        else
        {
            line.lineTo (p);
        }

        fill.lineTo (p);
    }

    fill.lineTo (plot.getRight(), plot.getBottom());
    fill.closeSubPath();

    const auto colour = MasterTap::isPlayingReference() ? PT::chordColour : PT::automationLine;
    g.setColour (colour.withAlpha (0.18f));
    g.fillPath (fill);
    g.setColour (colour);
    g.strokePath (line, juce::PathStrokeType (1.5f));

    // Overlays, each one value per column like the live line: the peak hold,
    // the mix's long-term average, and the reference's average -- that one
    // moved to the mix's level (200 Hz - 5 kHz) so only the tone differs.
    auto curve = [&] (const std::vector<float>& db, float offset)
    {
        juce::Path p;

        for (int px = 0; px <= columns; ++px)
        {
            const double f1 = 20.0 * std::pow (1000.0, (double) px / columns);
            const double f2 = 20.0 * std::pow (1000.0, (double) (px + 1) / columns);
            const int b1 = juce::jlimit (1, (int) db.size() - 1, (int) (f1 / binHz));
            const int b2 = juce::jlimit (b1, (int) db.size() - 1, (int) (f2 / binHz));
            float v = -120.0f;

            for (int b = b1; b <= b2; ++b)
                v = juce::jmax (v, db[(size_t) b]);

            const juce::Point<float> pt (plot.getX() + (float) px, yFor (v + offset + 3.0f * (float) std::log2 (f1 / 1000.0)));
            if (px == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }

        return p;
    };

    auto meanDb = [binHz] (const std::vector<float>& db)
    {
        double sum = 0.0;
        int n = 0;

        for (size_t b = 0; b < db.size(); ++b)
            if (const double hz = (double) b * binHz; hz >= 200.0 && hz <= 5000.0)
            {
                sum += db[b];
                ++n;
            }

        return n > 0 ? (float) (sum / n) : 0.0f;
    };

    juce::StringArray legend;

    // Nothing heard yet: say so, as the loudness history does.
    if (std::none_of (spectrumPeak.begin(), spectrumPeak.end(), [] (float v) { return v > -110.0f; }) && referenceSpectrum.empty())
    {
        auto box = plot.withSizeKeepingCentre (330.0f, 22.0f);
        g.setColour (PT::recessedBg);
        g.fillRoundedRectangle (box, 3.0f);   // (over the grid lines)
        g.setColour (PT::textDimmed);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Press play -- the spectrum follows the master output.", box, juce::Justification::centred);
    }

    if (std::any_of (spectrumPeak.begin(), spectrumPeak.end(), [] (float v) { return v > -110.0f; }))
    {
        g.setColour (PT::textSecondary.withAlpha (0.5f));
        g.strokePath (curve (spectrumPeak, 0.0f), juce::PathStrokeType (1.0f));
        legend.add ("grey: peak hold");
    }

    double avgBinHz = 0.0;
    auto average = getAverageSpectrumDb (avgBinHz);

    if (! average.empty() && average.size() == spectrumDb.size())
    {
        g.setColour (PT::fxLit.withAlpha (0.85f));
        juce::Path dashed;
        const float dashes[] = { 5.0f, 3.0f };
        juce::PathStrokeType (1.3f).createDashedStroke (dashed, curve (average, 0.0f), dashes, 2);
        g.fillPath (dashed);
        legend.add ("green: your mix (average)");
    }

    if (! referenceSpectrum.empty() && referenceSpectrum.size() == spectrumDb.size())
    {
        const float offset = average.empty() ? 0.0f : meanDb (average) - meanDb (referenceSpectrum);
        g.setColour (PT::chordColour.withAlpha (0.9f));
        g.strokePath (curve (referenceSpectrum, offset), juce::PathStrokeType (1.3f));
        legend.add ("gold: " + referenceName + " (average, level-matched)");
    }

    if (! legend.isEmpty())
    {
        g.setColour (PT::textSecondary);
        g.setFont (juce::FontOptions (10.5f));
        g.drawText (legend.joinIntoString ("   "), spectrumArea.reduced (10, 4).removeFromTop (14), juce::Justification::centredRight, true);
    }
}

std::vector<float> MasterPanel::averageSpectrumDb (const juce::AudioBuffer<float>& audio, double)
{
    // The same FFT, window and scaling as the live analyser, over the whole of it (mono sum).
    juce::dsp::FFT transform (fftOrder);
    juce::dsp::WindowingFunction<float> hann ((size_t) fftSize, juce::dsp::WindowingFunction<float>::hann);
    std::vector<double> sum ((size_t) fftSize / 2 + 1, 0.0);
    std::vector<float> data ((size_t) fftSize * 2);
    int frames = 0;
    const int channels = audio.getNumChannels();

    for (int start = 0; start + fftSize <= audio.getNumSamples(); start += fftSize / 2)
    {
        for (int i = 0; i < fftSize; ++i)
        {
            float v = 0.0f;

            for (int ch = 0; ch < channels; ++ch)
                v += audio.getSample (ch, start + i);

            data[(size_t) i] = channels > 1 ? v / (float) channels : v;
        }

        std::fill (data.begin() + fftSize, data.end(), 0.0f);
        hann.multiplyWithWindowingTable (data.data(), (size_t) fftSize);
        transform.performFrequencyOnlyForwardTransform (data.data());

        for (size_t b = 0; b < sum.size(); ++b)
            sum[b] += (double) data[b] * data[b];

        ++frames;
    }

    if (frames == 0)
        return {};

    std::vector<float> db (sum.size());
    const double scale = 4.0 / fftSize;

    for (size_t b = 0; b < db.size(); ++b)
        db[b] = (float) (10.0 * std::log10 (juce::jmax (1.0e-20, sum[b] / frames * scale * scale)));

    return db;
}

juce::String MasterPanel::makeReport() const
{
    const auto target = getTarget();
    const auto integrated = mixMeter.getIntegrated();
    const auto tp = mixMeter.getTruePeakDb();
    auto lufs = [] (float v) { return v <= -70.0f ? juce::String ("--") : juce::String (v, 1) + " LUFS"; };

    juce::String r;
    r << "Loudness report: " << edit.getName() << juce::newLine
      << juce::Time::getCurrentTime().toString (true, true, false, true) << juce::newLine << juce::newLine
      << "Target:            " << target.name << " (" << juce::String (target.lufs, 1) << " LUFS, ceiling " << juce::String (target.truePeak, 1) << " dBTP)" << juce::newLine
      << "Measured:          " << juce::String (mixMeter.getMeasuredSeconds(), 1) << " s of the mix" << juce::newLine
      << "Integrated:        " << lufs (integrated);

    if (integrated > -70.0f)
        r << "  (" << (integrated - target.lufs >= 0 ? "+" : "") << juce::String (integrated - target.lufs, 1) << " LU from target)";

    r << juce::newLine
      << "Max short-term:    " << lufs (maxShortTerm) << juce::newLine
      << "Max momentary:     " << lufs (maxMomentary) << juce::newLine
      << "True peak (max):   " << (tp <= -99.0f ? juce::String ("--") : juce::String (tp, 1) + " dBTP") << (tp > target.truePeak ? "  (over the ceiling)" : "") << juce::newLine
      << "Loudness range:    " << (mixMeter.getMeasuredSeconds() < 3.0 || integrated <= -70.0f ? juce::String ("--") : juce::String (mixMeter.getLoudnessRange(), 1) + " LU") << juce::newLine
      << "PLR:               " << (integrated > -70.0f && tp > -99.0f ? juce::String (tp - integrated, 1) + " dB" : juce::String ("--")) << juce::newLine
      << "Overs:             " << overs << " (sample peaks above " << juce::String (target.truePeak, 1) << " dBFS)" << juce::newLine;

    if (referenceName.isNotEmpty() && referenceLufs > -70.0f)
        r << juce::newLine << "Reference:         " << referenceName << ": " << juce::String (referenceLufs, 1) << " LUFS, true peak "
          << juce::String (referenceTruePeak, 1) << " dBTP" << juce::newLine;

    return r;
}

juce::String MasterPanel::runTest()
{
    juce::String report;
    const double rate = 48000.0;
    meterRate = rate;
    mixMeter.prepare (rate);
    resetMeters();
    edit.state.setProperty (targetProp, 0, nullptr);   // (the first target: its ceiling)
    const auto ceiling = getTarget().truePeak;

    // Ten seconds of a 1 kHz tone at -12 dBFS, with three short bursts to -0.1 dBFS.
    const int total = (int) (rate * 10.0), block = 480;
    std::vector<float> interleaved ((size_t) block * 2);
    int64_t n = 0;

    for (int start = 0; start < total; start += block)
    {
        for (int i = 0; i < block; ++i, ++n)
        {
            const double t = (double) n / rate;
            const bool burst = (t > 2.0 && t < 2.05) || (t > 5.0 && t < 5.05) || (t > 8.0 && t < 8.05);
            const float v = (float) ((burst ? 0.989 : 0.251) * std::sin (juce::MathConstants<double>::twoPi * 1000.0 * t));
            interleaved[(size_t) i * 2] = interleaved[(size_t) i * 2 + 1] = v;
        }

        analyse (interleaved.data(), block);
        samplesSinceFft = 0;
        runFft();
    }

    report << "ceiling " << juce::String (ceiling, 1) << " dBTP; three bursts to -0.1 dBFS: overs " << overs << " (expected 3)" << juce::newLine;
    report << "integrated " << juce::String (mixMeter.getIntegrated(), 1) << " LUFS, true peak " << juce::String (mixMeter.getTruePeakDb(), 1)
           << " dBTP, PLR " << juce::String (mixMeter.getTruePeakDb() - mixMeter.getIntegrated(), 1) << " dB" << juce::newLine;

    const double binHz = rate / fftSize;
    const int bin1k = juce::roundToInt (1000.0 / binHz);
    report << "spectrum peak hold at 1 kHz: " << juce::String (spectrumPeak[(size_t) bin1k], 1) << " dB; at 5 kHz: "
           << juce::String (spectrumPeak[(size_t) juce::roundToInt (5000.0 / binHz)], 1) << " dB" << juce::newLine;

    // The reference's average spectrum: pink-ish noise vs a 200 Hz tone.
    juce::AudioBuffer<float> tone (2, (int) rate * 2);

    for (int i = 0; i < tone.getNumSamples(); ++i)
        for (int ch = 0; ch < 2; ++ch)
            tone.setSample (ch, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 200.0 * i / rate));

    auto avg = averageSpectrumDb (tone, rate);
    report << "reference average of a 200 Hz tone: " << juce::String (avg[(size_t) juce::roundToInt (200.0 / binHz)], 1) << " dB at 200 Hz, "
           << juce::String (avg[(size_t) juce::roundToInt (2000.0 / binHz)], 1) << " dB at 2 kHz" << juce::newLine;

    report << juce::newLine << makeReport();
    return report;
}

void MasterPanel::paintMasterMeter (juce::Graphics& g)
{
    const float minDb = -60.0f;
    auto bars = meterArea;
    const int w = (bars.getWidth() - 2) / 2;

    for (int ch = 0; ch < 2; ++ch)
    {
        auto b = juce::Rectangle<int> (bars.getX() + ch * (w + 2), bars.getY(), w, bars.getHeight());
        g.setColour (PT::recessedBg);
        g.fillRect (b);

        const auto db = juce::Decibels::gainToDecibels (peakHold[ch], -100.0f);
        const auto level = juce::jlimit (0.0f, 1.0f, (db - minDb) / -minDb);
        const int h = juce::roundToInt (b.getHeight() * level);

        if (h > 0)
        {
            juce::ColourGradient grad (juce::Colours::limegreen, (float) b.getX(), (float) b.getBottom(),
                                       juce::Colours::red, (float) b.getX(), (float) b.getY(), false);
            grad.addColour (0.8, juce::Colours::yellow);
            g.setGradientFill (grad);
            g.fillRect (b.withTop (b.getBottom() - h));
        }
    }
}
