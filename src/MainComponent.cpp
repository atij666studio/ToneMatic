#include "MainComponent.h"
#include "sandbox/SandboxedPlugin.h"
#include "PluginBrowser.h"
#include "EngineHelpers.h"
#include "pt/PTColours.h"
#include "TimelineMetrics.h"
#include "MidiEditor.h"
#include "Inspector.h"
#include "LowerZone.h"
#include "SessionOverview.h"
#include "StereoPan.h"
#include "RecordingOptions.h"
#include "MixSnapshots.h"
#include "PreFaderMetering.h"
#include "ControlSurfaces.h"
#include "StepSequencer.h"
#include "DrumKit.h"
#include "AmpPlayer.h"
#include "ChordTrack.h"
#include "TakeFolders.h"
#include "TrackInputs.h"
#include "AudioAnalysis.h"
#include "SpeechToText.h"
#include "BatchConvert.h"
#include "DawProject.h"
#include "AlbumAssembly.h"
#include "MasterPrint.h"
#include "MidiGenerators.h"
#include "Assistant.h"
#include "VocalSynth.h"
#include "Ambisonics.h"
#include "Ddp.h"
#include "Aaf.h"
#include "Dialogs.h"
#include "AirwindowsPlugin.h"
#include "TrackStacks.h"
#include "Routing.h"
#include "WarpMarkers.h"
#include "SliceToSampler.h"
#include "Groove.h"
#include "ClipGainLine.h"
#include "SmartTempo.h"
#include "Playlists.h"
#include "LiveLoops.h"
#include "ControllerKeyboards.h"
#include "ConsolePlugin.h"
#include "TrackGroups.h"
#include "ClipTools.h"
#include "Templates.h"
#include "ExportDialog.h"
#include "Fades.h"
#include "PrePostRoll.h"
#include "ActionsWindow.h"
#include "GroupDialog.h"
#include "import/ProjectBuilder.h"
#include "import/LogicImport.h"
#include "MasterTap.h"
#include "MasteringPlugin.h"
#include "RepairPlugin.h"
#include "ClipRepair.h"
#include "UpdateCheck.h"
#include "Language.h"
#include "MainMenuBar.h"
#include "ThemeEditor.h"
#include "StartWindow.h"
#include "MidiFileExport.h"
#include "TunerPlugin.h"
#include "SpatialPanner.h"
#include "Atmos.h"
#include "AnalyzerPlugin.h"
#include "PitchCorrectPlugin.h"
#include "SamplerPlayer.h"
#include "InstrumentPlayer.h"
#include "TestSession.h"
#include "Drummer.h"
#include "DrumKitLibrary.h"
#include "SoundLibrary.h"
#include "LatencyCheck.h"
#include "HardwareInsertEditor.h"
#include "ClapPluginFormat.h"
#include "VideoExport.h"
#include "NoteExpression.h"
#include "SessionPlayers.h"
#include "ImportSessionData.h"
#include "Subprojects.h"
#include "DrumKit.h"
#include "StemSplitter.h"
#include "ScoreView.h"
#include "SpectralEditor.h"
#include "Scripting.h"
#include "CustomActionDialog.h"
#include "InterfaceEditor.h"
#include "VocalPlugins.h"
#include "ScriptFX.h"
#include "Branding.h"
#include "PitchEditor.h"
#include "Varispeed.h"
#include "TrackRender.h"
#include "ClipTempo.h"
#include "MidiLearn.h"
#include "MidiFxPlugins.h"
#include "VideoWindow.h"
#include "ConvolutionPlugin.h"
#include "MasteringAssistant.h"
#include "StartupProfile.h"
#include "ToolbarLayout.h"
#include "ChannelStrip.h"
#include "Themes.h"
#include "pt/PTLookAndFeel.h"

MainComponent::MainComponent (bool conversionOnly)
{
    StartupProfile::mark ("engine and members constructed");
    ControlSurfaces::addHui (engine);   // (before a session is attached to the surfaces)
    NoteExpression::markKnownControllers (engine);   // (MPE controllers record per-note expression)

    // A surface's faders are the Mix window's strips, in order: tracks and
    // stacks, not hidden ones. (Without this the engine maps no track to any
    // fader, and a surface's faders and buttons do nothing.)
    engine.getExternalControllerManager().isVisibleOnControlSurface = [] (const te::Track& t)
    {
        return (dynamic_cast<const te::AudioTrack*> (&t) != nullptr || TrackStacks::isStack (t)) && ! TrackStacks::isHiddenTrack (t);
    };

    // Tracktion's commands (a surface's transport) act on this session, and
    // the HUI's edit buttons run the same actions as the menus and keys.
    if (auto* ui = dynamic_cast<AtijUIBehaviour*> (&engine.getUIBehaviour()))
        ui->focusedEdit = [this] { return edit.get(); };

    HuiControlSurface::runAction = [this] (const juce::String& id) { return actions.run (id); };
    addAndMakeVisible (editViewButton);
    addAndMakeVisible (mixViewButton);
    addAndMakeVisible (masterViewButton);
    addAndMakeVisible (sessionNameLabel);
    addAndMakeVisible (editToolbar);
    editToolbar.interfaceButton.currentDevice = [this] { return engine.getDeviceManager().deviceManager.getCurrentAudioDevice(); };
    editToolbar.interfaceButton.onAudioSettings = [this] { showAudioSettings(); };

    editViewButton.onClick = [this] { showEditView(); };
    mixViewButton.onClick  = [this] { showMixView(); };
    masterViewButton.onClick = [this] { showMasterView(); };
    masterViewButton.setTooltip ("Master: the master chain, loudness and stereo meters, reference A/B and the Mastering Assistant");

    // The Master tab's meters and reference A/B listen at the very end of the output.
    MasterTap::install();

    setWantsKeyboardFocus (true);

    // The counter's format (Bars|Beats, Min:Sec, Samples), as last left.
    TransportBar::counterFormat = getSettings().getIntValue ("counterFormat", TransportBar::barsBeats);
    TransportBar::onCounterFormatChanged = [this] { getSettings().setValue ("counterFormat", TransportBar::counterFormat); };

    TimelineMetrics::insertsColumnOn = getSettings().getBoolValue ("insertsColumnVisible", true);

    // View > Rulers and View > Mix Window Views, as last left.
    TimelineMetrics::showMeterRuler  = getSettings().getBoolValue ("rulerMeter", true);
    TimelineMetrics::showTempoRuler  = getSettings().getBoolValue ("rulerTempo", true);
    TimelineMetrics::showChordsRuler = getSettings().getBoolValue ("rulerChords", true);
    TimelineMetrics::showArrangerRuler = getSettings().getBoolValue ("rulerArranger", true);
    ClipProcess::snapToZeroCrossings = getSettings().getBoolValue ("snapZeroCrossings", false);
    editState.snapToEdges = getSettings().getBoolValue ("snapToEdges", false);
    editState.pixelsPerSecond = &timelineView.pixelsPerSecond;
    MixViews::io      = getSettings().getBoolValue ("mixViewIO", true);
    MixViews::pan     = getSettings().getBoolValue ("mixViewPan", true);
    MixViews::inserts = getSettings().getBoolValue ("mixViewInserts", true);
    MixViews::comments = getSettings().getBoolValue ("mixViewComments", true);
    MixViews::console = getSettings().getBoolValue ("mixViewConsole", true);
    MixViews::narrow  = getSettings().getBoolValue ("mixViewNarrow", false);

    // Which toolbar controls show (ToolbarLayout.h), as last left.
    ToolbarLayout::state().hidden = juce::StringArray::fromTokens (getSettings().getValue ("toolbarHidden"), ",", {});
    ToolbarLayout::state().hidden.removeEmptyStrings();
    // One row (edit tools, transport and the Edit/Mix/Master buttons side by
    // side) is the default: more room for the tracks. (A new key, so a
    // two-row choice saved before it became the default doesn't stick.)
    ToolbarLayout::state().oneRow = getSettings().getBoolValue ("toolbarOneRowV2", true);
    ToolbarLayout::state().onChanged = [this]
    {
        getSettings().setValue ("toolbarHidden", ToolbarLayout::state().hidden.joinIntoString (","));
        getSettings().setValue ("toolbarOneRowV2", ToolbarLayout::state().oneRow);
        toolbarLayoutChanged();
    };

    registerActions();
    StartupProfile::mark ("actions registered");

    recentSessions.setMaxNumberOfItems (10);
    recentSessions.restoreFromString (getSettings().getValue ("recentSessions"));
    juce::Desktop::getInstance().addFocusChangeListener (this);

    sessionNameLabel.setJustificationType (juce::Justification::centredLeft);
    sessionNameLabel.setColour (juce::Label::textColourId, PT::textSecondary);

    // ToneMatic's own plugin types, before any session (which may use them) loads.
    engine.getPluginManager().createBuiltInType<AirwindowsPlugin>();
    engine.getPluginManager().createBuiltInType<DrumKit::Plugin>();
    engine.getPluginManager().createBuiltInType<ClipGainLine::Plugin>();
    engine.getPluginManager().createBuiltInType<ConsolePlugin>();
    engine.getPluginManager().createBuiltInType<TrackAlign::Plugin>();
    engine.getPluginManager().createBuiltInType<StereoPan::Plugin>();
    engine.getPluginManager().createBuiltInType<MonitorSection::Plugin>();
    engine.getPluginManager().createBuiltInType<MonitorSection::TalkGate>();
    engine.getPluginManager().createBuiltInType<ChordTools::TriggerPlugin>();
    engine.getPluginManager().createBuiltInType<NoteExtras::ChancePlugin>();
    engine.getPluginManager().createBuiltInType<Microtuning::Plugin>();
    AmpPlayer::registerType (engine);
    engine.getPluginManager().createBuiltInType<MasteringPlugin>();
    engine.getPluginManager().createBuiltInType<RepairPlugin>();
    engine.getPluginManager().createBuiltInType<TunerPlugin>();
    engine.getPluginManager().createBuiltInType<ScriptFXPlugin>();
    engine.getPluginManager().createBuiltInType<SpatialPanner>();
    engine.getPluginManager().createBuiltInType<AnalyzerPlugin>();
    engine.getPluginManager().createBuiltInType<SandboxedPlugin>();
    engine.getPluginManager().createBuiltInType<PitchCorrectPlugin>();
    engine.getPluginManager().createBuiltInType<SamplerPlayer>();
    engine.getPluginManager().createBuiltInType<InstrumentPlayer>();
    engine.getPluginManager().createBuiltInType<DoublerPlugin>();
    engine.getPluginManager().createBuiltInType<HarmonyPlugin>();
    engine.getPluginManager().createBuiltInType<ArpeggiatorPlugin>();
    engine.getPluginManager().createBuiltInType<RealTimePropsPlugin>();

    if (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_TEST_PLUGINS", {}).isNotEmpty())
        engine.getPluginManager().createBuiltInType<CrashTestPlugin>();

    // A plugin that crashes while playing is caught (Tracktion patch 0004) and
    // skipped; here it's switched off and the user told.
    te::Plugin::crashHandler() = [] (te::Plugin& plugin)
    {
        plugin.setEnabled (false);
        auto* track = plugin.getOwnerTrack();
        const auto where = "\"" + plugin.getName() + "\"" + (track != nullptr ? " on \"" + track->getName() + "\"" : juce::String());
        te::Plugin::Ptr ptr (&plugin);

        // In Safe Mode only its own process stopped: start it again, or leave it off.
        if (dynamic_cast<SandboxedPlugin*> (&plugin) != nullptr)
        {
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::InfoIcon, "A plugin crashed (Safe Mode)",
                where + " crashed in its own process and is switched off. ToneMatic and your session weren't affected.",
                "Restart It", "Leave It Off", nullptr,
                juce::ModalCallbackFunction::create ([ptr] (int result) { if (result == 1) ptr->setEnabled (true); }));
            return;
        }

        // In ToneMatic's own process: offer Safe Mode from now on.
        const bool canSafe = dynamic_cast<te::ExternalPlugin*> (&plugin) != nullptr && SandboxedPlugin::getHostExecutable().existsAsFile();
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "A plugin crashed",
            where + " crashed and has been switched off; ToneMatic kept going." + juce::newLine + juce::newLine
            + (canSafe ? "Reload it in Safe Mode? It then runs in its own process, so if it crashes again it can't take ToneMatic "
                         "down -- and it opens in Safe Mode from now on. (Save your session either way.)"
                       : "Save your session now, then restart ToneMatic before switching that plugin back on."),
            canSafe ? "Reload in Safe Mode" : "OK", canSafe ? "Leave It Off" : "", nullptr,
            juce::ModalCallbackFunction::create ([ptr, canSafe] (int result)
            {
                if (result == 1 && canSafe)
                {
                    ptr->setEnabled (true);
                    PluginHosting::toggleSafeMode (*ptr);
                }
            }));
    };
    engine.getPluginManager().createBuiltInType<ConvolutionPlugin>();
    AmpPlayer::setDefaultAmpTrackMaker ([this] { return addAmpTrack(); });
    StartupProfile::mark ("built-in plugin types");
    engine.getPluginManager().pluginFormatManager.addFormat (std::make_unique<ClapPluginFormat>());   // CLAP beside VST3 and LV2
    PluginHosting::useOutOfProcessScanning (engine);
    PluginHosting::registerBundledPlugins (engine);
    StartupProfile::mark ("bundled plugins registered");

    MidiEditor::setFallbackKeyHandler ([this] (const juce::KeyPress& key) { return keyPressed (key); });
    StepSequencer::setFallbackKeyHandler ([this] (const juce::KeyPress& key) { return keyPressed (key); });

    mediaBrowser = std::make_unique<MediaBrowser> (engine, getSettings(), SessionFiles::getImportWildcard (engine));
    mediaBrowser->getSessionTempo = [this]
    {
        MediaBrowser::SessionTempo t;

        if (edit != nullptr)
        {
            auto& transport = edit->getTransport();
            auto now = transport.getPosition();
            t.bpm = edit->tempoSequence.getTempoAt (now).getBpm();
            t.beat = edit->tempoSequence.toBeats (now).inBeats();
            t.playing = transport.isPlaying();
        }

        return t;
    };
    addChildComponent (*mediaBrowser);
    StartupProfile::mark ("workspace browser");
    mediaBrowser->setVisible (getSettings().getBoolValue ("mediaBrowserVisible", false));

    setSize (960, 640); // (keyboard focus is taken once the window shows -- see Main.cpp)

    TimelineMetrics::showTrackNumbers = getSettings().getBoolValue ("showTrackNumbers", true);
    TimelineMetrics::waveformZoom = juce::jlimit (1.0f, TimelineMetrics::maxWaveformZoom, (float) getSettings().getDoubleValue ("waveformZoom", 1.0));

    // The MIDI, Pitch and Spectral editors dock under the tracks (View > Dock Editors).
    LowerZone::setDockingOn (getSettings().getBoolValue ("midiEditorDocked", true));
    LowerZone::setHeight (getSettings().getIntValue ("midiEditorDockHeight", 340));
    LowerZone::setHost ([this]
    {
        getSettings().setValue ("midiEditorDockHeight", LowerZone::getHeight());
        resized();
    });
    addChildComponent (LowerZone::getComponent());
    midiDockHosted = true;

    // Start with a ready-to-go untitled session so the app is immediately
    // usable -- no forced "choose a save location" dialog before you can
    // even see the transport.
    if (conversionOnly)
        return; // leave the shared Untitled session file alone

    offerRecoveryFromLastRun();   // (reads last run's note before this run writes its own)
    createNewEdit (getUntitledFile());
    StartupProfile::mark ("untitled session created");
    startTimerHz (4);

    controllerKeyboards = std::make_unique<ControllerKeyboards> (engine);
    controllerKeyboards->onButton = [this] (ControllerKeyboards::Button b)
    {
        if (edit == nullptr)
            return;

        switch (b)
        {
            case ControllerKeyboards::Button::play:    actions.run ("play"); break;
            case ControllerKeyboards::Button::record:  actions.run ("record"); break;
            case ControllerKeyboards::Button::stop:    edit->getTransport().stop (false, false); break;
            case ControllerKeyboards::Button::scene:
            {
                const int scenes = juce::jmax (1, edit->getSceneList().getNumScenes());
                LiveLoops::launchScene (*edit, nextLoopScene % scenes);
                showStatus ("Live Loops: scene " + juce::String (nextLoopScene % scenes + 1));
                nextLoopScene = (nextLoopScene + 1) % scenes;
                break;
            }
        }
    };
}

juce::File MainComponent::getRunningNote()
{
    return getSettings().getFile().getSiblingFile ("Running.txt");
}

juce::File MainComponent::getBackupFolder()
{
    return isUntitled() ? getSettings().getFile().getSiblingFile ("Recovery") : juce::File();
}

void MainComponent::writeRunningNote()
{
    auto note = currentEditFile.getFullPathName() + juce::newLine + getBackupFolder().getFullPathName();

    if (note != lastRunningNote)
    {
        lastRunningNote = note;
        getRunningNote().replaceWithText (note);
    }
}

void MainComponent::offerRecoveryFromLastRun()
{
    auto noteFile = getRunningNote();

    if (! noteFile.existsAsFile())
        return;

    auto lines = juce::StringArray::fromLines (noteFile.loadFileAsString());
    noteFile.deleteFile();
    const juce::File session (lines[0]);
    const auto folder = lines[1].isNotEmpty() ? juce::File (lines[1]) : juce::File();
    auto backup = SessionFiles::findNewestBackup (session, folder);

    if (! backup.existsAsFile() || (session.existsAsFile() && session.getLastModificationTime() >= backup.getLastModificationTime()))
        return;

    // Keep it out of the way of this run's backups (an untitled one shares the name).
    auto keep = getSettings().getFile().getSiblingFile ("Recovery").getChildFile ("Recovered " + backup.getFileName());
    keep.getParentDirectory().createDirectory();
    backup.copyFileTo (keep);
    recoveryOffered = true;

    juce::Component::SafePointer<MainComponent> sp (this);
    juce::Timer::callAfterDelay (1500, [sp, keep, name = session.getFileNameWithoutExtension(), when = backup.getLastModificationTime()]
    {
        if (sp == nullptr)
            return;

        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Recover Session",
            "ToneMatic didn't close properly last time. There's a backup of \"" + name + "\" from "
              + when.toString (true, true, false) + ", newer than its last save." + juce::newLine + juce::newLine
              + "Open the backup? (Then use Save As to keep it.)",
            "Open Backup", "Not Now", nullptr,
            juce::ModalCallbackFunction::create ([sp, keep] (int result)
            {
                if (sp != nullptr && result == 1)
                    sp->openSessionFile (keep);
            }));
    });
}

MainComponent::~MainComponent()
{
    MixViews::toggleConsole = nullptr;   // (it calls back into this)
    ThemeEditor::close();                // (it calls back into this too)
    StartWindow::close();
    UpdateCheck::shutdown();

    if (mixWindow != nullptr)   // (remembering where it was, for next time)
        getSettings().setValue ("mixWindowBounds", mixWindow->getWindowStateAsString());

    mixWindow.reset();   // before the mixer it shows
    if (auto* ui = dynamic_cast<AtijUIBehaviour*> (&engine.getUIBehaviour()))
        ui->focusedEdit = nullptr;

    HuiControlSurface::runAction = nullptr;
    remote.reset();   // (it reads the session)
    osc.reset();
    masterPrint.reset();
    syncIn.reset();
    link.reset();
    tabButtons.clear();
    sessionTabs.clear();   // the other tabs' sessions, while the engine's all here
    controllerKeyboards.reset();   // off the MIDI devices first
    delete statusBubble.getComponent();   // a status message still showing
    juce::Desktop::getInstance().removeFocusChangeListener (this);
    MidiEditor::setFallbackKeyHandler (nullptr);
    StepSequencer::setFallbackKeyHandler (nullptr);
    MidiEditor::closeAll(); // they point into the Edit, which goes next
    if (midiDockHosted)
        LowerZone::setHost (nullptr);   // (frees the docked editor, a child of this window, while the Edit's still here)
    Drummer::closeEditor();
    SessionPlayers::closeEditor();
    Atmos::closeWindow();
    ScoreView::closeAll();
    SpectralEditor::closeAll();
    LiveLoops::closeAll();
    StepSequencer::closeAll();
    AmpPlayer::closeBrowser();
    PluginBrowser::close();
    MasteringAssistant::close();
    ChannelStrip::closeAll();
    PitchEditor::closeAll();
    MidiLearn::setEdit (engine, nullptr);   // off the MIDI devices before the engine goes

    // A control surface lets go of the session and its selection before they go.
    if (edit != nullptr)
        engine.getExternalControllerManager().detachFromEdit (edit.get());

    engine.getExternalControllerManager().detachFromSelectionManager (&controlSurfaceSelection);
    VideoWindow::close();
    AmpPlayer::setDefaultAmpTrackMaker (nullptr);
    saveFloatingTransportState();
    floatingTransport.reset();
    TransportBar::onCounterFormatChanged = nullptr;
    actionsWindow.reset();

    if (lastRunningNote.isNotEmpty())
        getRunningNote().deleteFile();   // a normal quit: nothing to recover
}

void MainComponent::globalFocusChanged (juce::Component* focused)
{
    if (dynamic_cast<juce::Button*> (focused) != nullptr && isParentOf (focused))
    {
        // The browser's own buttons hand focus to its file list instead, so
        // holding Space still previews rather than starting the transport.
        const bool inBrowser = mediaBrowser != nullptr && mediaBrowser->isParentOf (focused);

        juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MainComponent> (this), inBrowser]
        {
            if (sp == nullptr)
                return;

            if (inBrowser) sp->mediaBrowser->focusFileList();
            else           sp->grabKeyboardFocus();
        });
    }
}

juce::File MainComponent::getSessionFile() const
{
    return edit != nullptr && edit->editFileRetriever ? edit->editFileRetriever() : juce::File();
}

void MainComponent::openAudioDevices()
{
    if (audioDevicesOpened)
        return;

    audioDevicesOpened = true;
    StartupProfile::mark ("opening audio devices");
    engine.getDeviceManager().initialise (engine.getEngineBehaviour().shouldOpenAudioInputByDefault()
                                              ? te::DeviceManager::defaultNumChannelsToOpen : 0,
                                          te::DeviceManager::defaultNumChannelsToOpen);

    // The session was built before there were devices: give it fresh
    // playback (outputs, inputs, track input assignments) now.
    if (edit != nullptr)
    {
        auto& transport = edit->getTransport();
        transport.freePlaybackContext();
        transport.ensureContextAllocated();
        edit->restartPlayback();

        // The fresh Untitled session's track couldn't get an input before
        // there were inputs: give it one now (a new session is ready to
        // record), still unchanged as far as Save is concerned.
        giveUntitledSessionInputs (20);
    }

    StartupProfile::mark ("audio devices open");
}

// The fresh Untitled session's track couldn't get an input before there
// were inputs: give it one now, so a new session is ready to record, and
// still unchanged as far as Save is concerned. Tracktion lists the inputs
// a moment after the device opens, so this looks again every 250 ms for a
// few seconds.
void MainComponent::giveUntitledSessionInputs (int triesLeft)
{
    if (edit == nullptr || ! isUntitled() || edit->hasChangedSinceSaved())
        return;

    if (engine.getDeviceManager().getNumWaveInDevices() == 0)
    {
        if (triesLeft > 0)
            juce::Timer::callAfterDelay (250, [sp = juce::Component::SafePointer<MainComponent> (this), triesLeft]
            {
                if (sp != nullptr)
                    sp->giveUntitledSessionInputs (triesLeft - 1);
            });

        return;
    }

    for (auto* t : te::getAudioTracks (*edit))
        TrackInputs::assignDefaultInput (*t);

    edit->getUndoManager().clearUndoHistory();
    edit->resetChangedStatus();

    if (trackListPanel != nullptr)
        trackListPanel->tracksChangedExternally();
}

void MainComponent::toggleInsertsColumn()
{
    TimelineMetrics::insertsColumnOn = ! TimelineMetrics::insertsColumnOn;
    getSettings().setValue ("insertsColumnVisible", TimelineMetrics::insertsColumnOn);
    resized();

    if (rulerBar != nullptr)
        rulerBar->repaint();
}

void MainComponent::toggleMediaBrowser()
{
    auto show = ! isShowingMediaBrowser();
    mediaBrowser->setVisible (show);
    getSettings().setValue ("mediaBrowserVisible", show);
    resized();

    if (show) mediaBrowser->focusFileList();
    else      grabKeyboardFocus();
}

void MainComponent::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("MainComponent::paint");
    g.fillAll (PT::windowBg);

    // The console panel behind the Edit / Mix / Master keys (the toolbar
    // and transport paint their own).
    if (editViewButton.isVisible())
        HardwareStyle::drawPanelStrip (g, getLocalBounds().withHeight (editViewButton.getBottom() + juce::jmax (2, editViewButton.getY())));
}

void MainComponent::resized()
{
    auto r = getLocalBounds();

    if (sessionTabs.size() > 1)
    {
        auto strip = r.removeFromTop (24).reduced (4, 2);
        newTabButton.setBounds (strip.removeFromRight (26));
        const int w = juce::jlimit (90, 220, strip.getWidth() / juce::jmax (1, tabButtons.size()));

        for (auto* b : tabButtons)
            b->setBounds (strip.removeFromLeft (w).reduced (1, 0));
    }

    // The transport sits in the main window unless it's floating (PT's
    // Transport window, Ctrl+1) -- then the main window gets the room.
    const bool transportDocked = transportBar != nullptr && ! isShowingFloatingTransport();

    if (transportBar != nullptr)
        transportBar->setVisible (transportDocked);

    // The theme's layout may put the transport along the bottom (Reaper, Cubase).
    if (transportDocked && PT::transportAtBottom)
        transportBar->setBounds (r.removeFromBottom (44));

    const bool transportInRow = transportDocked && ! PT::transportAtBottom;

    // Edit tools and transport side by side on one row (the default, when
    // the window is wide enough), with the Edit/Mix/Master buttons at its
    // end if they fit too -- the session's name is in the window's title.
    // Otherwise Pro Tools' stacked rows.
    constexpr int viewButtonsWidth = 64 + 52 + 52 + 8;
    const int toolsWidth = editToolbar.getPreferredWidth();
    const int transportWidth = transportInRow ? transportBar->getMinimumWidth() : 0;
    const bool oneRow = ToolbarLayout::state().oneRow && toolsWidth + transportWidth <= r.getWidth();
    const bool viewsInRow = oneRow && toolsWidth + transportWidth + viewButtonsWidth <= r.getWidth();

    sessionNameLabel.setVisible (! viewsInRow);

    if (! viewsInRow)
    {
        auto top = r.removeFromTop (26);
        masterViewButton.setBounds (top.removeFromRight (64).reduced (2));
        mixViewButton.setBounds (top.removeFromRight (52).reduced (2));
        editViewButton.setBounds (top.removeFromRight (52).reduced (2));
        sessionNameLabel.setBounds (top);
    }

    if (oneRow)
    {
        auto row = r.removeFromTop (48);

        if (viewsInRow)
        {
            auto views = row.removeFromRight (viewButtonsWidth).withTrimmedRight (6).withSizeKeepingCentre (viewButtonsWidth - 6, 26);
            masterViewButton.setBounds (views.removeFromRight (64).reduced (2, 0));
            mixViewButton.setBounds (views.removeFromRight (52).reduced (2, 0));
            editViewButton.setBounds (views.removeFromRight (52).reduced (2, 0));
        }

        editToolbar.setBounds (row.removeFromLeft (toolsWidth));

        if (transportInRow)
            transportBar->setBounds (row);
    }
    else
    {
        editToolbar.setBounds (r.removeFromTop (48));

        if (transportInRow)
            transportBar->setBounds (r.removeFromTop (44));
    }

    // The Master tab gets the whole width (the Workspace comes back on leaving it).
    if (mediaBrowser != nullptr)
        mediaBrowser->setVisible (! showingMasterView && getSettings().getBoolValue ("mediaBrowserVisible", false));

    if (isShowingMediaBrowser())
        mediaBrowser->setBounds (r.removeFromRight (juce::jmin (mediaBrowserWidth, r.getWidth() / 2)));

    constexpr int minTimelineWidth = 600;   // the clips' room the side panels leave (or they hide)

    // PT's Tracks/Groups list on the left (Edit and Mix), Clips list on the right (Edit).
    if (tracksSidebar != nullptr)
    {
        // (Edit window: only while the clips keep room -- on a laptop screen
        // the side panels would otherwise leave the timeline a sliver.)
        const bool roomForIt = showingMixView ? r.getWidth() > 900
                                              : r.getWidth() - 170 - TimelineMetrics::trackHeaderWidth() >= minTimelineWidth;
        tracksSidebar->setVisible (! showingMasterView && getSettings().getBoolValue ("tracksListVisible", true) && roomForIt);

        if (tracksSidebar->isVisible())   // (the theme's layout may swap the side lists)
            tracksSidebar->setBounds (PT::tracksListRight ? r.removeFromRight (170) : r.removeFromLeft (170));
    }

    // The Inspector, between the Tracks list and the tracks (Edit window) --
    // or, with the side lists swapped, between the Clips list and the tracks.
    auto layOutInspector = [&]
    {
        if (inspector == nullptr)
            return;

        inspector->setVisible (! showingMixView && ! showingMasterView && getSettings().getBoolValue ("inspectorVisible", true)
                               && r.getWidth() - Inspector::preferredWidth - TimelineMetrics::trackHeaderWidth() >= minTimelineWidth);

        if (inspector->isVisible())
            inspector->setBounds (r.removeFromLeft (Inspector::preferredWidth));
    };

    auto layOutClipsList = [&]
    {
        if (clipsSidebar == nullptr)
            return;

        clipsSidebar->setVisible (! showingMixView && ! showingMasterView && getSettings().getBoolValue ("clipsListVisible", true)
                                  && r.getWidth() - 170 - TimelineMetrics::trackHeaderWidth() >= minTimelineWidth);

        if (clipsSidebar->isVisible())
            clipsSidebar->setBounds (PT::tracksListRight ? r.removeFromLeft (170) : r.removeFromRight (170));
    };

    if (PT::tracksListRight)
    {
        layOutClipsList();
        layOutInspector();
    }
    else
    {
        layOutInspector();
        layOutClipsList();
    }

    // The docked MIDI Editor, under the tracks (Edit window only).
    if (midiDockHosted)
    {
        auto& dock = LowerZone::getComponent();
        dock.setVisible (LowerZone::isOpen() && ! showingMixView && ! showingMasterView);

        if (dock.isVisible())
            dock.setBounds (r.removeFromBottom (juce::jlimit (juce::jmin (160, r.getHeight() / 2), juce::jmax (160, r.getHeight() - 140),
                                                              LowerZone::getHeight())));
    }

    // The Inserts column takes what room the window has (the header's
    // width is shared by the ruler and every track row).
    auto headerChanged = TimelineMetrics::fitInsertsColumn (r.getWidth());

    // The overview strip, above the ruler (Edit window).
    if (overview != nullptr)
    {
        overview->setVisible (! showingMixView && ! showingMasterView && getSettings().getBoolValue ("overviewVisible", true));

        if (overview->isVisible())
            overview->setBounds (r.removeFromTop (SessionOverview::preferredHeight));
    }

    if (rulerBar && rulerBar->isVisible())
        rulerBar->setBounds (r.removeFromTop (TimelineMetrics::rulerHeight()));

    if (trackListPanel)
        trackListPanel->setBounds (r);

    if (headerChanged)
    {
        if (trackListPanel)
            trackListPanel->headerWidthChanged();

        if (rulerBar)
            rulerBar->repaint();
    }

    if (mixPanel && mixWindow == nullptr)
        mixPanel->setBounds (r);

    if (masterPanel)
        masterPanel->setBounds (r);
}

void MainComponent::createNewEdit (juce::File file)
{
    if (file == juce::File())
    {
        if (edit != nullptr && edit->hasChangedSinceSaved())
        {
            runAfterConfirmingUnsavedChanges ([this]
            {
                edit->resetChangedStatus(); // already confirmed -- don't ask twice
                createNewEdit();
            });
            return;
        }

        // Like Logic and Reaper (and ToneMatic at launch): straight into a
        // ready-to-go Untitled session; its first Save asks where it goes.
        createNewEdit (getUntitledFile());
        return;
    }

    te::setDefaultPanLaw (te::PanLawLinear);   // a new session's pan law (Options > Pan Law)
    setEdit (te::createEmptyEdit (engine, file));
    setEditFile (file);

    // The session file has to exist on disk before anything is recorded
    // or imported into it: Tracktion stores clip paths relative to it via
    // juce::File::getRelativePathFrom, which only treats the session file
    // as "its folder" when the file exists -- otherwise it measures from
    // the file as if it were a folder ("..\Audio Files\x.wav"), and every
    // new clip in a never-saved session showed up offline immediately.
    file.getParentDirectory().createDirectory();
    AtijEngine::freezeTrackNames (*edit); // "Audio 1", not a position-derived "Track 1"

    // Ready to record: the starter track takes the first input (if the
    // audio device is open yet -- see openAudioDevices).
    for (auto* t : te::getAudioTracks (*edit))
        TrackInputs::assignDefaultInput (*t);

    edit->getUndoManager().clearUndoHistory();
    te::EditFileOperations (*edit).writeToFile (file, false);

    edit->resetChangedStatus();
    rebuildEditUI();
}

void MainComponent::openSession()
{
    if (edit != nullptr && edit->hasChangedSinceSaved())
    {
        runAfterConfirmingUnsavedChanges ([this]
        {
            edit->resetChangedStatus();
            openSession();
        });
        return;
    }

    activeChooser = std::make_shared<juce::FileChooser> ("Open Session",
                                                           juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                           "*.tracktionedit");

    activeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                 [this] (const juce::FileChooser& fc)
                                 {
                                     auto f = fc.getResult();

                                     if (f.existsAsFile())
                                         loadEdit (f);
                                 });
}

void MainComponent::openForeignProject()
{
    if (edit != nullptr && edit->hasChangedSinceSaved())
    {
        runAfterConfirmingUnsavedChanges ([this]
        {
            edit->resetChangedStatus();
            openForeignProject();
        });
        return;
    }

    activeChooser = std::make_shared<juce::FileChooser> ("Open Project from Another DAW",
                                                           juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                           Import::getSupportedWildcard());

    activeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                [this] (const juce::FileChooser& fc)
                                {
                                    if (auto f = fc.getResult(); f.existsAsFile())
                                        openForeignProjectFile (f);
                                });
}

void MainComponent::importSessionData()
{
    if (! edit) return;

    activeChooser = std::make_shared<juce::FileChooser> ("Import Session Data: a session or project to take tracks from",
                                                           currentEditFile.existsAsFile() ? currentEditFile.getParentDirectory()
                                                                                          : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                           "*.tracktionedit;" + Import::getSupportedWildcard());

    activeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                [sp = juce::Component::SafePointer<MainComponent> (this)] (const juce::FileChooser& fc)
                                {
                                    if (auto f = fc.getResult(); sp != nullptr && f.existsAsFile())
                                        sp->importSessionDataFrom (f);
                                });
}

void MainComponent::importSessionDataFrom (const juce::File& file)
{
    if (! edit) return;

    // Another DAW's project: converted to a session in the temp folder first.
    auto sessionFile = file;

    if (! file.hasFileExtension ("tracktionedit"))
    {
        sessionFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ToneMatic Import Session Data")
                          .getChildFile (file.getFileNameWithoutExtension()).getChildFile (file.getFileNameWithoutExtension() + ".tracktionedit");
        juce::String report;

        if (! convertForeignProject (file, sessionFile, report))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import Session Data", report);
            return;
        }
    }

    auto source = ImportSessionData::read (sessionFile);

    if (source.tracks.isEmpty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import Session Data",
                                                file.getFileName() + " has no tracks ToneMatic can bring in.");
        return;
    }

    const auto audioFolder = currentEditFile.existsAsFile() && ! isUntitled() ? SessionFiles::getAudioFolder (currentEditFile) : juce::File();
    ImportSessionData::showDialog (*edit, std::move (source), file.getFileName(), audioFolder,
                                   [sp = juce::Component::SafePointer<MainComponent> (this)] (const juce::String& report)
    {
        if (sp == nullptr)
            return;

        if (sp->trackListPanel) sp->trackListPanel->tracksChangedExternally();
        sp->showStatus (report);
    });
}

bool MainComponent::bounceSession (const juce::File& sessionFile, const juce::File& out, juce::String& report)
{
    auto session = te::loadEditFromFile (engine, sessionFile);

    if (session == nullptr)
    {
        report = "Couldn't open " + sessionFile.getFullPathName();
        return false;
    }

    juce::BigInteger tracksToRender;
    auto tracks = te::getAllTracks (*session);

    for (int i = 0; i < tracks.size(); ++i)
        if (dynamic_cast<te::AudioTrack*> (tracks[i]) == nullptr || tracks[i]->shouldBePlayed())
            tracksToRender.setBit (i);

    out.getParentDirectory().createDirectory();
    auto ok = Export::renderMix (*session, out, { te::TimePosition(), te::TimePosition() + session->getLength() }, tracksToRender);
    report = ok ? "Bounced to " + out.getFullPathName() : juce::String ("Nothing was written (silent?)");
    return ok;
}

bool MainComponent::pitchTestSession (const juce::File& sessionFile, const juce::File& out, const juce::File& png, juce::String& report)
{
    auto session = te::loadEditFromFile (engine, sessionFile);

    if (session == nullptr)
    {
        report = "Couldn't open " + sessionFile.getFullPathName();
        return false;
    }

    for (auto* t : te::getAudioTracks (*session))
        for (auto* c : t->getClips())
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (c))
            {
                report = PitchEditor::correctAllForTest (*wave, png) + juce::newLine;
                juce::BigInteger all;
                all.setRange (0, te::getAllTracks (*session).size(), true);
                return Export::renderMix (*session, out, { te::TimePosition(), te::TimePosition() + session->getLength() }, all);
            }

    report = "No audio clip in " + sessionFile.getFileName();
    return false;
}

// The play test runs off timers: Tracktion finishes starting an audio device on
// the message thread, so it mustn't be blocked while the blocks are fed in.
namespace
{
    struct PlayTest : juce::Timer
    {
        te::Engine& engine;
        std::unique_ptr<te::Edit> session;
        juce::File out;
        double percent = 100.0, seconds = 4.0;
        bool keepPitch = true, started = false;
        std::function<void (bool, juce::String)> done;
        juce::AudioBuffer<float> all, buffer;
        juce::MidiBuffer midi;
        int written = 0;
        double next = 0.0, startedAt = 0.0;
        juce::String report;
        static constexpr double rate = 48000.0;
        static constexpr int block = 512;

        explicit PlayTest (te::Engine& e) : engine (e) {}

        void begin()
        {
            auto& hosted = engine.getDeviceManager().getHostedAudioDeviceInterface();
            te::HostedAudioDeviceInterface::Parameters params;
            params.sampleRate = rate;
            params.blockSize = block;
            params.inputChannels = 0;
            params.outputChannels = 2;
            hosted.initialise (params);
            all.setSize (2, (int) (seconds * rate) + block);
            all.clear();
            buffer.setSize (2, block);
            startTimer (600);   // let the device finish starting
        }

        void timerCallback() override
        {
            auto& hosted = engine.getDeviceManager().getHostedAudioDeviceInterface();

            if (! started)
            {
                started = true;

                for (auto* t : te::getAudioTracks (*session))
                    t->getOutput().setOutputToDefaultDevice (false);

                Varispeed::set (*session, percent, keepPitch);
                auto& transport = session->getTransport();
                transport.ensureContextAllocated (true);
                Varispeed::apply (*session);
                transport.setPosition (te::TimePosition());
                transport.play (false);
                next = startedAt = juce::Time::getMillisecondCounterHiRes();

                // TONEMATIC_PLAY_TEST_SCENE=n: launch Live Loops scene n as it starts.
                if (auto scene = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_PLAY_TEST_SCENE", {}); scene.isNotEmpty())
                    LiveLoops::launchScene (*session, scene.getIntValue());

                if (VideoWindow::getVideoFile (*session).existsAsFile())
                    VideoWindow::show (*session);
                startTimer (5);
                return;
            }

            // Feed as many blocks as real time says are due.
            const auto now = juce::Time::getMillisecondCounterHiRes();

            while (next <= now && written + block <= all.getNumSamples())
            {
                buffer.clear();
                midi.clear();
                hosted.processBlock (buffer, midi);

                for (int ch = 0; ch < 2; ++ch)
                    all.copyFrom (ch, written, buffer, ch, 0, block);

                written += block;
                next += 1000.0 * block / rate;
            }

            if (written + block <= all.getNumSamples())
                return;

            stopTimer();
            auto& transport = session->getTransport();
            const auto reached = transport.getPosition().inSeconds();

            if (VideoWindow::isShowing())
            {
                report << VideoWindow::describeState() << " -- playhead " << juce::String (reached, 2) << " s" << juce::newLine;
                VideoWindow::saveShownFrame (out.withFileExtension ("frame.png"));
                VideoWindow::close();
            }
            transport.stop (false, false);
            report << "played " << juce::String (seconds, 1) << " s at " << juce::String (percent, 0) << "% ("
                   << (keepPitch ? "keep pitch" : "tape") << "); playhead reached " << juce::String (reached, 2) << " s, output peak "
                   << juce::String (juce::Decibels::gainToDecibels (all.getMagnitude (0, written)), 1) << " dB";

            for (auto* t : te::getAudioTracks (*session))
            {
                report << juce::newLine << t->getName() << ":";

                for (auto* p : t->pluginList)
                    report << " " << p->getPluginType() << (p->hasCrashed ? " (CRASHED)" : "") << (p->isEnabled() ? "" : " (off)");
            }

            out.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> writer;

            if (std::unique_ptr<juce::OutputStream> stream { out.createOutputStream() })
                writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));

            if (writer != nullptr)
                writer->writeFromAudioSampleBuffer (all, 0, written);

            writer.reset();
            session.reset();
            auto callback = done;
            auto text = report;
            const bool ok = written > 0;
            juce::MessageManager::callAsync ([callback, ok, text] { callback (ok, text); });
        }
    };
}

void MainComponent::startPlayTest (const juce::File& sessionFile, const juce::File& out, double percent, bool keepPitch,
                                   double seconds, std::function<void (bool, juce::String)> done)
{
    auto test = std::make_shared<PlayTest> (engine);
    test->session = te::loadEditFromFile (engine, sessionFile);

    if (test->session == nullptr)
    {
        done (false, "Couldn't open " + sessionFile.getFullPathName());
        return;
    }

    test->out = out;
    test->percent = percent;
    test->keepPitch = keepPitch;
    test->seconds = seconds;
    test->done = std::move (done);
    playTest = test;
    test->begin();
}

bool MainComponent::snapshotPluginWindow (const juce::File& sessionFile, const juce::String& pluginType,
                                          const juce::File& out, juce::String& report)
{
    auto session = te::loadEditFromFile (engine, sessionFile);

    if (session == nullptr)
    {
        report = "Couldn't open " + sessionFile.getFullPathName();
        return false;
    }

    // Not in the session: made on its first track, to see its window.
    const auto plugins = te::getAllPlugins (*session, false);

    if (std::none_of (plugins.begin(), plugins.end(), [&] (auto* p) { return p->getPluginType() == pluginType; }))
        if (auto* track = te::getAudioTracks (*session).getFirst())
            if (auto made = session->getPluginCache().createNewPlugin (pluginType, {}))
                track->pluginList.insertPlugin (made, 0, nullptr);

    for (auto* plugin : te::getAllPlugins (*session, false))
    {
        if (plugin->getPluginType() != pluginType)
            continue;

        auto editor = PluginHosting::createEditorFor (*plugin);

        if (editor == nullptr)
        {
            report = pluginType + " has no window of its own";
            return false;
        }

        editor->resized();

        out.deleteFile();
        juce::FileOutputStream stream (out);
        const bool ok = stream.openedOk()
                     && juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), stream);
        report = ok ? "Wrote " + out.getFullPathName() : juce::String ("Couldn't write ") + out.getFullPathName();
        return ok;
    }

    report = "No " + pluginType + " plugin in " + sessionFile.getFileName();
    return false;
}

// --batch osc (asynchronous: OSC over UDP arrives through the message loop).
void MainComponent::runOscTest (const juce::File& sessionFile, const juce::File&, std::function<void (juce::String, bool)> done)
{
    auto session = std::shared_ptr<te::Edit> (te::loadEditFromFile (engine, sessionFile).release());
    OscControl::test (*session, [session, done] (juce::String report) { done (report, true); });
}

// --batch clip-process (asynchronous: reversed, transposed and stretched clips
// play from proxies Tracktion makes in the background). A decaying tone
// reversed; a 440 Hz tone up an octave, then stretched to twice its length.
void MainComponent::runClipProcessTest (const juce::File& sessionFile, const juce::File& out, std::function<void (juce::String, bool)> done)
{
    struct Test
    {
        std::unique_ptr<te::Edit> edit;
        te::AudioTrack* decay = nullptr;
        te::AudioTrack* tone = nullptr;
        juce::String report;
        juce::File out;
        double renderRate = 48000.0;   // (whatever the engine renders at)
        std::function<void (juce::String, bool)> done;
    };

    auto t = std::make_shared<Test>();
    t->done = std::move (done);
    t->out = out;
    t->edit = te::loadEditFromFile (engine, sessionFile);
    auto& edit = *t->edit;
    const double rate = 48000.0;
    auto folder = sessionFile.getParentDirectory().getChildFile ("Audio Files");
    folder.createDirectory();

    auto writeTone = [&] (const juce::String& name, double seconds, double hz, bool decay)
    {
        juce::AudioBuffer<float> b (1, (int) (seconds * rate));

        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (0, i, (float) (0.25 * std::sin (juce::MathConstants<double>::twoPi * hz * i / rate) * (decay ? std::exp (-3.0 * i / rate) : 1.0)));

        auto f = folder.getChildFile (name + ".wav");
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (f.createOutputStream().release());

        if (auto w = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)))
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());

        return f;
    };

    auto newTrack = [&] (const juce::String& name, const juce::File& f, double start)
    {
        auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);
        track->setName (name);
        track->insertWaveClip (name, f, { { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (start + te::AudioFile (edit.engine, f).getLength()) } }, false);
        return track.get();
    };

    for (auto* track : te::getAudioTracks (edit))
        track->setMute (true);

    t->decay = newTrack ("Decay", writeTone ("decay", 2.0, 220.0, true), 0.0);
    t->tone = newTrack ("Tone", writeTone ("tone440", 2.0, 440.0, false), 4.0);
    t->decay->setMute (false);
    t->tone->setMute (false);

    // One track alone over a range, left channel.
    auto render = [t] (te::AudioTrack& track, double from, double to)
    {
        juce::BigInteger bits;
        bits.setBit (te::getAllTracks (*t->edit).indexOf (&track));
        auto f = t->out.getSiblingFile ("clip_process_render.wav");
        Export::renderMix (*t->edit, f, { te::TimePosition::fromSeconds (from), te::TimePosition::fromSeconds (to) }, bits);
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        juce::AudioBuffer<float> b (2, r != nullptr ? (int) r->lengthInSamples : 0);

        if (r != nullptr)
        {
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            t->renderRate = r->sampleRate;
        }

        return b;
    };

    // The strongest frequency (FFT peak, ~0.7 Hz bins, refined between bins).
    auto hz = [t] (const juce::AudioBuffer<float>& b, double from, double to)
    {
        constexpr int order = 16, size = 1 << order;
        const double sr = t->renderRate;
        const int a = (int) (from * sr), z = juce::jmin (b.getNumSamples(), (int) (to * sr));
        std::vector<float> data ((size_t) size * 2, 0.0f);

        for (int i = a; i < z && i - a < size; ++i)
            data[(size_t) (i - a)] = b.getSample (0, i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) (i - a) / (float) (z - a)));

        juce::dsp::FFT (order).performFrequencyOnlyForwardTransform (data.data());
        int peak = 1;

        for (int k = 2; k < size / 2 - 1; ++k)
            if (data[(size_t) k] > data[(size_t) peak])
                peak = k;

        const double y0 = data[(size_t) peak - 1], y1 = data[(size_t) peak], y2 = data[(size_t) peak + 1];
        const double d = y0 - 2.0 * y1 + y2;
        return (peak + (std::abs (d) > 1.0e-12 ? 0.5 * (y0 - y2) / d : 0.0)) * sr / size;
    };

    auto halves = [] (const juce::AudioBuffer<float>& b)
    {
        const int half = b.getNumSamples() / 2;
        return half > 0 ? b.getRMSLevel (0, 0, half) / juce::jmax (1.0e-6f, b.getRMSLevel (0, half, half)) : 0.0f;
    };

    const auto before = render (*t->decay, 0.0, 2.0);
    ClipProcess::setReversed (*dynamic_cast<te::AudioClipBase*> (t->decay->getClips().getFirst()), true);

    ClipProcess::whenProxiesReady (edit, [t, render, hz, halves, before]
    {
        const auto after = render (*t->decay, 0.0, 2.0);
        t->report << "reverse: first half / second half RMS " << juce::String (halves (before), 2) << " -> " << juce::String (halves (after), 2) << juce::newLine;

        auto* tone = dynamic_cast<te::AudioClipBase*> (t->tone->getClips().getFirst());
        ClipProcess::transpose (*tone, 12.0f);

        ClipProcess::whenProxiesReady (*t->edit, [t, render, hz, tone]
        {
            const auto up = render (*t->tone, 4.0, 6.0);
            t->report << "transpose +12: " << juce::String (hz (up, 0.3, 1.7), 1) << " Hz (from 440)" << juce::newLine;
            ClipProcess::transpose (*tone, 0.0f);
            ClipProcess::stretchTo (*tone, te::TimeDuration::fromSeconds (4.0));

            ClipProcess::whenProxiesReady (*t->edit, [t, render, hz, tone]
            {
                const auto stretched = render (*t->tone, 4.0, 8.0);
                const auto endDb = juce::Decibels::gainToDecibels (stretched.getRMSLevel (0, (int) (3.5 * t->renderRate), (int) (0.4 * t->renderRate)), -100.0f);
                t->report << "stretch to 4 s: clip " << juce::String (tone->getPosition().getLength().inSeconds(), 2) << " s, "
                          << juce::String (hz (stretched, 0.3, 3.4), 1) << " Hz, level 3.5-3.9 s " << juce::String (endDb, 1) << " dB" << juce::newLine;
                auto done = t->done;
                done (t->report, true);
            });
        });
    });
}

// --batch warp (asynchronous: the warped audio is rendered in the background,
// which needs the message loop running). Warp markers at the first audio
// clip's transients; one dragged 100 ms later -- that hit moves, the pinned
// ones around it don't.
void MainComponent::runWarpTest (const juce::File& sessionFile, const juce::File& out, std::function<void (juce::String, bool)> done)
{
    struct Test
    {
        std::unique_ptr<te::Edit> edit;
        te::AudioClipBase::Ptr clip;
        juce::BigInteger bits;
        te::TimeRange range;
        juce::String report;
        juce::File before, after;
        std::function<void (juce::String, bool)> done;
    };

    auto t = std::make_shared<Test>();
    t->done = std::move (done);
    t->edit = te::loadEditFromFile (engine, sessionFile);
    auto all = te::getAllTracks (*t->edit);

    for (int i = 0; i < all.size() && t->clip == nullptr; ++i)
        if (auto* at = dynamic_cast<te::AudioTrack*> (all[i]))
            for (auto* c : at->getClips())
                if (auto* ac = dynamic_cast<te::WaveAudioClip*> (c))
                {
                    t->clip = ac;
                    t->bits.setBit (i);
                    break;
                }

    if (t->clip == nullptr)
        return t->done ("No audio clip.", false);

    t->range = t->clip->getEditTimeRange();
    t->before = out.getSiblingFile (out.getFileNameWithoutExtension() + "_before.wav");
    t->after = out.getSiblingFile (out.getFileNameWithoutExtension() + "_after.wav");

    // Onsets in a rendered file (edit seconds), 5 ms windows rising 12 dB.
    auto onsets = [t] (const juce::File& f)
    {
        juce::String result;
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

        if (r == nullptr)
            return juce::String ("(unreadable)");

        const int w = (int) (r->sampleRate * 0.005);
        juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        std::vector<float> db;

        for (int i = 0; i + w <= b.getNumSamples(); i += w)
            db.push_back (juce::Decibels::gainToDecibels (b.getMagnitude (i, w), -150.0f));

        double last = -1.0;
        int count = 0;

        for (size_t i = 4; i < db.size() && count < 8; ++i)
        {
            const float prior = juce::jmax (db[i - 1], db[i - 2], db[i - 3], db[i - 4]);
            const double at = t->range.getStart().inSeconds() + (double) i * w / r->sampleRate;

            if (db[i] > -45.0f && db[i] - prior >= 12.0f && at - last > 0.05)
            {
                result << juce::String (at, 3) << " ";
                last = at;
                ++count;
            }
        }

        return result;
    };

    // Asks for the warped copy (rendered in the background) and carries on
    // once the clip plays it.
    auto whenWarped = [] (std::shared_ptr<Test> test, std::function<void (bool)> then)
    {
        WarpMarkers::sync (*test->clip);
        auto poll = std::make_shared<std::function<void (int)>>();
        *poll = [test, then, poll] (int waited)
        {
            const auto wanted = WarpMarkers::getRenderFile (*test->clip);
            const bool ready = wanted.existsAsFile() && test->clip->getSourceFileReference().getFile() == wanted;

            if (ready || waited > 60000)
            {
                then (ready);
                *poll = nullptr;   // breaks the cycle
                return;
            }

            juce::Timer::callAfterDelay (100, [poll, waited] { if (*poll) (*poll) (waited + 100); });
        };
        (*poll) (0);
    };

    WarpMarkers::setOn (*t->clip, true);
    const int added = WarpMarkers::addAtTransients (*t->clip);
    t->report << "\"" << t->clip->getName() << "\": " << added << " warp markers at transients" << juce::newLine;

    whenWarped (t, [t, onsets, whenWarped] (bool ready)
    {
        t->report << "Warped copy " << (ready ? "ready" : "NOT ready") << " (" << t->clip->getSourceFileReference().getFile().getFileName() << ")" << juce::newLine;
        Export::renderMix (*t->edit, t->before, t->range, t->bits);
        auto markers = WarpMarkers::getMarkers (*t->clip);

        if (markers.size() < 5)
            return t->done (t->report + "Too few transients to move one.", false);

        const int index = 3;
        const auto wasAt = WarpMarkers::warpToEditTime (*t->clip, markers[index].warp);
        WarpMarkers::moveTo (*t->clip, index, wasAt + 0.1);
        markers = WarpMarkers::getMarkers (*t->clip);
        t->report << "Marker " << index << " moved from " << juce::String (wasAt, 3) << " to "
                  << juce::String (WarpMarkers::warpToEditTime (*t->clip, markers[index].warp), 3) << juce::newLine;

        whenWarped (t, [t, onsets] (bool ready2)
        {
            t->report << "Warped copy " << (ready2 ? "ready" : "NOT ready") << " (" << t->clip->getSourceFileReference().getFile().getFileName() << ")" << juce::newLine;
            Export::renderMix (*t->edit, t->after, t->range, t->bits);
            t->report << "Onsets before: " << onsets (t->before) << juce::newLine
                      << "Onsets after:  " << onsets (t->after) << juce::newLine;
            // Then audio quantize to the beat: the dragged hit goes back on it.
            auto& ts = t->edit->tempoSequence;
            const int moved = WarpMarkers::quantize (*t->clip, [&ts] (double sec)
            {
                return ts.toTime (te::BeatPosition::fromBeats (std::round (ts.toBeats (te::TimePosition::fromSeconds (sec)).inBeats()))).inSeconds();
            });
            WarpMarkers::sync (*t->clip, true);
            auto quantised = t->before.getSiblingFile (t->before.getFileNameWithoutExtension().replace ("_before", "_quantised") + ".wav");
            Export::renderMix (*t->edit, quantised, t->range, t->bits);
            t->report << "Quantised to the beat (" << moved << " markers moved): " << onsets (quantised) << juce::newLine;

            te::EditFileOperations (*t->edit).writeToFile (t->before.getSiblingFile ("warped.tracktionedit"), false);
            auto report = t->report;
            auto done = t->done;
            t->clip = nullptr;
            t->edit.reset();
            done (report, ready2);
        });
    });
}

bool MainComponent::batchProcessSession (const juce::String& action, const juce::File& sessionFile,
                                         const juce::File& out, juce::String& report, te::TimeRange range)
{
    auto session = te::loadEditFromFile (engine, sessionFile);

    // Bounce in Place on the first track with clips, then the mix (the original
    // now muted, the bounce playing) -- checking the bounce sounds the same.
    // Opens and closes the window of the session's first crash-test plugin
    // (whose window crashes as it closes): the app should carry on.
    if (session != nullptr && action == "editor-crash")
    {
        for (auto* p : te::getAllPlugins (*session, false))
            if (p->getPluginType() == juce::String (CrashTestPlugin::xmlTypeName) || p->getPluginType() == "tonematicTune")
            {
                p->showWindowExplicitly();
                report << "window open: " << (p->windowState->isWindowShowing() ? "yes" : "no") << juce::newLine;
                p->windowState->closeWindowExplicitly();
                report << "closed; app still here; plugin marked crashed: " << (p->hasCrashed ? "yes" : "no") << juce::newLine;
                return true;
            }

        report << "no crash-test plugin";
        return false;
    }

    // Plugins by name (TONEMATIC_PLUGIN_CHECK="DiodeCrush,TheMachine"): each loaded on the first track,
    // the mix rendered with it, its window opened and closed -- for checking newly added plugins.
    if (session != nullptr && action == "plugin-check")
    {
        auto names = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_PLUGIN_CHECK", {}), ",", {});
        names.trim();
        names.removeEmptyStrings();
        auto* track = TrackStacks::getMixerTracks (*session).getFirst();

        if (track == nullptr || names.isEmpty())
            return false;

        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (6.0, session->getLength().inSeconds())) };
        auto render = [&] (const juce::String& tag)
        {
            juce::BigInteger bits;
            bits.setRange (0, te::getAllTracks (*session).size(), true);
            auto f = out.getSiblingFile ("plugin-check-" + tag + ".wav");

            for (auto* t : te::getAudioTracks (*session))
                t->setSolo (t == track);

            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
        };

        const float dry = render ("dry");
        report << track->getName() << " alone, no plugin: " << juce::String (dry, 2) << " dB" << juce::newLine;
        bool allOk = true;

        for (auto& name : names)
        {
            std::unique_ptr<juce::PluginDescription> found;

            for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
                if (d.name.equalsIgnoreCase (name))
                    found = std::make_unique<juce::PluginDescription> (d);

            if (found == nullptr)
            {
                report << name << ": not in the scanned plugin list" << juce::newLine;
                allOk = false;
                continue;
            }

            auto plugin = session->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, *found);
            auto* external = dynamic_cast<te::ExternalPlugin*> (plugin.get());

            if (external == nullptr || external->getAudioPluginInstance() == nullptr)
            {
                report << name << ": didn't load" << (external != nullptr ? " (" + external->getLoadError() + ")" : juce::String()) << juce::newLine;
                allOk = false;
                continue;
            }

            track->pluginList.insertPlugin (plugin, 0, nullptr);
            const float wet = render (name);
            plugin->showWindowExplicitly();
            const bool shown = plugin->windowState->isWindowShowing();
            plugin->windowState->closeWindowExplicitly();

            report << name << " (" << found->manufacturerName << ", " << found->category << ", " << found->numInputChannels << " in / " << found->numOutputChannels
                   << " out, " << external->getAutomatableParameters().size() << " parameters, latency " << external->getLatencySeconds() * 1000.0 << " ms): "
                   << juce::String (wet, 2) << " dB through it (" << (wet > -100.0f ? "audio passes" : "SILENT") << ", " << juce::String (wet - dry, 2)
                   << " dB vs dry); window " << (shown ? "opened and closed" : "didn't open") << "; crashed: " << (plugin->hasCrashed ? "yes" : "no") << juce::newLine;

            allOk = allOk && wet > -100.0f && ! plugin->hasCrashed;
            plugin->deleteFromParent();
        }

        return allOk;
    }

    // The plugin window's chain list and Audition: three inserts on the first track (the EQ bypassed),
    // the Compressor's window opened and photographed (out.png), then audition the Doubler, move the
    // audition to the EQ, end it (all back as they were), and move the Doubler to the top.
    if (session != nullptr && action == "plugin-chain")
    {
        auto* track = te::getAudioTracks (*session).getFirst();

        if (track == nullptr)
            return false;

        auto add = [&] (const char* type)
        {
            auto p = PluginHosting::createFromCatalogue (*session, "builtin:" + juce::String (type));
            track->pluginList.insertPlugin (p, PluginHosting::getInserts (*track).size(), nullptr);
            return p;
        };

        auto eq = add (te::EqualiserPlugin::xmlTypeName), comp = add (te::CompressorPlugin::xmlTypeName), doubler = add (DoublerPlugin::xmlTypeName);

        if (eq == nullptr || comp == nullptr || doubler == nullptr)
            return false;

        eq->setEnabled (false);
        auto states = [&]
        {
            juce::String s;

            for (auto* p : { eq.get(), comp.get(), doubler.get() })
                s << PluginHosting::getDisplayName (*p) << (p->isEnabled() ? " on" : " off") << ", ";

            return s.dropLastCharacters (2);
        };

        report << "names: " << states() << juce::newLine;
        comp->showWindowExplicitly();
        bool shot = false;

        for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
            if (auto* w = dynamic_cast<juce::DocumentWindow*> (juce::Desktop::getInstance().getComponent (i)))
                if (w->getName().contains ("Compressor") && w->getContentComponent() != nullptr)
                {
                    auto* content = w->getContentComponent();
                    report << "window: " << content->getWidth() << " x " << content->getHeight() << juce::newLine;
                    auto image = content->createComponentSnapshot (content->getLocalBounds(), true, 1.0f);
                    const auto png = out.getSiblingFile (out.getFileNameWithoutExtension() + ".png");
                    png.deleteFile();
                    juce::FileOutputStream stream (png);
                    juce::PNGImageFormat().writeImageToStream (image, stream);
                    shot = true;
                }

        comp->windowState->closeWindowExplicitly();
        const auto before = states();

        PluginHosting::toggleAudition (*track, *doubler);
        const auto a1 = states();
        PluginHosting::toggleAudition (*track, *eq);
        const auto a2 = states();
        const bool auditioningEq = PluginHosting::getAuditioned (*track) == eq.get();
        PluginHosting::toggleAudition (*track, *eq);   // (the same one again ends it)
        const auto after = states();

        report << "before:              " << before << juce::newLine
               << "audition Doubler:    " << a1 << juce::newLine
               << "audition EQ:         " << a2 << juce::newLine
               << "ended:               " << after << juce::newLine;

        PluginHosting::moveInsert (*track, *doubler, 0);
        const bool moved = PluginHosting::getInserts (*track).getFirst() == doubler.get();
        report << "Doubler moved to the top: " << (moved ? "yes" : "no") << juce::newLine;

        // Photographs of a window by part of its name (out's folder, "<out>-<tag>.png").
        auto photograph = [&] (const juce::String& titlePart, const juce::String& tag)
        {
            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* w = dynamic_cast<juce::DocumentWindow*> (juce::Desktop::getInstance().getComponent (i)))
                    if (w->getName().contains (titlePart) && w->getContentComponent() != nullptr)
                    {
                        auto* content = w->getContentComponent();
                        report << tag << ": " << content->getWidth() << " x " << content->getHeight() << juce::newLine;
                        const auto png = out.getSiblingFile (out.getFileNameWithoutExtension() + "-" + tag + ".png");
                        png.deleteFile();
                        juce::FileOutputStream stream (png);
                        juce::PNGImageFormat().writeImageToStream (content->createComponentSnapshot (content->getLocalBounds(), true, 1.0f), stream);
                        return true;
                    }

            return false;
        };

        // The Plugin Browser, with its menus.
        PluginBrowser::show (*session, "Test", false, [] (te::Plugin::Ptr) {});
        photograph ("Plugins --", "browser");
        PluginBrowser::close();

        // A long chain (25): the window stays a sensible height and the list scrolls.
        for (int i = 0; i < 22; ++i)
            add (te::DelayPlugin::xmlTypeName);

        comp->showWindowExplicitly();
        photograph ("Compressor", "long");
        comp->windowState->closeWindowExplicitly();

        const bool ok = shot && a1 == "ToneMatic 4-Band EQ off, ToneMatic Compressor/Limiter off, ToneMatic Doubler on"
                        && a2 == "ToneMatic 4-Band EQ on, ToneMatic Compressor/Limiter off, ToneMatic Doubler off"
                        && auditioningEq && after == before && PluginHosting::getAuditioned (*track) == nullptr && moved;
        report << (ok ? "PASS" : "FAIL");
        return ok;
    }

    // Every built-in plugin's window, drawn offscreen into one contact sheet (out.png) and one PNG each
    // (in out's folder, "gallery-<name>.png") -- for designing and checking the panels.
    // TONEMATIC_GALLERY="name,name": only those (by catalogue name, or part of it).
    if (session != nullptr && action == "plugin-gallery")
    {
        auto* track = te::getAudioTracks (*session).getFirst();
        auto only = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_GALLERY", {}), ",", {});
        only.trim();
        only.removeEmptyStrings();
        std::vector<std::pair<juce::String, juce::Image>> shots;

        for (auto& entry : PluginHosting::getCatalogue (engine, true))
        {
            // (Airwindows effects only when named: "aw:Name" picks one exactly.)
            const bool airwindows = entry.key.startsWith ("aw:");

            if ((! entry.key.startsWith ("builtin:") && ! airwindows) || entry.key.contains (te::InsertPlugin::xmlTypeName))
                continue;

            if (airwindows ? std::none_of (only.begin(), only.end(), [&] (auto& n) { return n == "aw:" + entry.name; })
                           : ! only.isEmpty() && std::none_of (only.begin(), only.end(), [&] (auto& n) { return entry.name.containsIgnoreCase (n); }))
                continue;

            auto plugin = PluginHosting::createFromCatalogue (*session, entry.key);

            if (plugin == nullptr)
                continue;

            track->pluginList.insertPlugin (plugin, 0, nullptr);
            auto editor = PluginHosting::createEditorFor (*plugin);

            if (editor == nullptr)
                continue;

            const int w = juce::jmax (200, editor->getWidth()), h = juce::jmax (120, editor->getHeight());
            editor->setSize (w, h);
            auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
            shots.push_back ({ entry.name, image });

            const auto file = out.getSiblingFile ("gallery-" + juce::File::createLegalFileName (entry.name).replaceCharacter (' ', '_') + ".png");
            file.deleteFile();
            juce::FileOutputStream s (file);
            juce::PNGImageFormat().writeImageToStream (image, s);
            report << entry.name << ": " << w << " x " << h << juce::newLine;
            editor.reset();
            plugin->deleteFromParent();
        }

        // The contact sheet: rows of shots, each captioned.
        const int sheetWidth = 2200, gap = 16, caption = 22;
        int x = gap, y = gap, rowHeight = 0, height = gap;

        for (auto& [name, img] : shots)
        {
            if (x + img.getWidth() + gap > sheetWidth) { x = gap; y += rowHeight + caption + gap; rowHeight = 0; }
            x += img.getWidth() + gap;
            rowHeight = juce::jmax (rowHeight, img.getHeight());
        }

        height = y + rowHeight + caption + gap;
        juce::Image sheet (juce::Image::ARGB, sheetWidth, juce::jmax (100, height), true, juce::SoftwareImageType());
        {
            juce::Graphics g (sheet);   // (finished before the image is written)
            g.fillAll (juce::Colour (0xff202124));
            x = gap; y = gap; rowHeight = 0;

            for (auto& [name, img] : shots)
            {
                if (x + img.getWidth() + gap > sheetWidth) { x = gap; y += rowHeight + caption + gap; rowHeight = 0; }
                g.setColour (juce::Colours::white);
                g.setFont (14.0f);
                g.drawText (name, x, y, img.getWidth(), caption, juce::Justification::centredLeft);
                g.drawImageAt (img.convertedToFormat (juce::Image::ARGB), x, y + caption);
                x += img.getWidth() + gap;
                rowHeight = juce::jmax (rowHeight, img.getHeight());
            }
        }

        out.deleteFile();
        juce::FileOutputStream s (out);
        juce::PNGImageFormat().writeImageToStream (sheet, s);
        return ! shots.empty();
    }

    // The session's video soundtrack extracted (the blocking part of Import Audio from Video).
    if (session != nullptr && action == "video-audio")
    {
        juce::String error;
        auto wav = VideoWindow::extractSoundtrack (*session, error);
        report << (wav.existsAsFile() ? "extracted " + wav.getFullPathName() : error) << juce::newLine;

        if (wav.existsAsFile())
            wav.copyFileTo (out);

        return wav.existsAsFile();
    }

    // A VCA around the first track with clips, set to -12 dB, then the mix.
    // Mix snapshots: save A, change the mix, save B, recall A, check; then
    // saved and reloaded, recall B and check.
    if (session != nullptr && action == "mix-snapshots")
    {
        auto tracks = TrackStacks::getMixerTracks (*session);

        if (tracks.size() < 2)
            return false;

        auto* vp0 = TrackStacks::getVolumePlugin (*tracks[0]);
        auto describe = [&] (te::Edit& e)
        {
            auto ts = TrackStacks::getMixerTracks (e);
            auto* v = TrackStacks::getVolumePlugin (*ts[0]);
            return ts[0]->getName() + " " + juce::String (v->getVolumeDb(), 1) + " dB pan " + juce::String (v->getPan(), 2)
                   + (ts[1]->isMuted (false) ? ", " + ts[1]->getName() + " muted" : ", " + ts[1]->getName() + " on");
        };

        MixSnapshots::save (*session, 0);
        report << "A: " << describe (*session) << juce::newLine;
        vp0->setVolumeDb (-12.0f);
        vp0->setPan (-0.5f);
        tracks[1]->setMute (true);
        MixSnapshots::save (*session, 1);
        report << "B: " << describe (*session) << juce::newLine;
        MixSnapshots::recall (*session, 0);
        report << "Recall A: " << describe (*session) << juce::newLine;

        te::EditFileOperations (*session).writeToFile (out, false);
        auto reloaded = te::loadEditFromFile (engine, out);
        report << "Reloaded, snapshots kept: " << (MixSnapshots::has (*reloaded, 0) && MixSnapshots::has (*reloaded, 1) ? "A and B" : "NO") << juce::newLine;
        MixSnapshots::recall (*reloaded, 1);
        report << "Recall B: " << describe (*reloaded) << juce::newLine;
        MixSnapshots::recall (*reloaded, MixSnapshots::beforeRecallSlot);
        report << "Back to before the recall: " << describe (*reloaded) << juce::newLine;
        return true;
    }

    // Clip groups: group Kick's and Snare's clips, move one, see both move.
    if (session != nullptr && action == "clip-groups")
    {
        auto tracks = te::getAudioTracks (*session);
        juce::Array<te::Clip*> clips;

        for (auto* t : { tracks[0], tracks[1] })
            if (t != nullptr && ! t->getClips().isEmpty())
                clips.add (t->getClips().getFirst());

        if (clips.size() < 2)
            return false;

        for (auto* c : clips)
            c->state.setProperty (TrackGroups::clipGroupProp, "test", nullptr);

        auto describe = [&]
        {
            juce::String s;

            for (auto* c : clips)
                s << c->getTrack()->getName() << " @ " << juce::String (c->getPosition().getStart().inSeconds(), 2) << "s  ";

            return s;
        };

        report << "Grouped:  " << describe() << juce::newLine;
        report << "Kick's partners: " << TrackGroups::getEditPartners (*clips[0]).size() << juce::newLine;

        // What a drag does: the clip and its partners by the same amount.
        auto delta = te::TimeDuration::fromSeconds (1.0);
        for (auto* c : TrackGroups::getEditPartners (*clips[0]))
            c->setStart (c->getPosition().getStart() + delta, false, true);
        clips[0]->setStart (clips[0]->getPosition().getStart() + delta, false, true);
        report << "Moved 1s: " << describe() << juce::newLine;
        return true;
    }

    // Pitch Editor timing: a sung-like melody (five notes, a little vibrato,
    // gaps between), then PitchEditor::timingTest on it.
    if (action == "pitch-timing")
    {
        const double rate = 44100.0;
        const float notes[] = { 57.2f, 60.1f, 62.0f, 64.3f, 60.0f };
        const int noteLen = (int) (0.6 * rate), gap = (int) (0.15 * rate);
        juce::AudioBuffer<float> melody (1, 5 * (noteLen + gap) + gap);
        melody.clear();
        double phase = 0.0;

        for (int k = 0; k < 5; ++k)
            for (int i = 0; i < noteLen; ++i)
            {
                const double midi = notes[k] + 0.15 * std::sin (2.0 * juce::MathConstants<double>::pi * 5.5 * i / rate);
                phase += 2.0 * juce::MathConstants<double>::pi * 440.0 * std::pow (2.0, (midi - 69.0) / 12.0) / rate;
                const float env = juce::jmin (1.0f, juce::jmin (i, noteLen - i) / (float) (0.02 * rate));
                const float v = (float) (0.35 * std::sin (phase) + 0.12 * std::sin (2.0 * phase) + 0.06 * std::sin (3.0 * phase)) * env;
                melody.setSample (0, gap + k * (noteLen + gap) + i, v);
            }

        auto wav = out.getSiblingFile ("Melody.wav");
        wav.deleteFile();

        if (std::unique_ptr<juce::OutputStream> stream { wav.createOutputStream() })
        {
            juce::WavAudioFormat format;

            if (auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)))
            {
                writer->writeFromAudioSampleBuffer (melody, 0, melody.getNumSamples());
            }
        }

        report << PitchEditor::timingTest (wav, melody.getNumSamples() / rate);
        return true;
    }

    // Loop sync: write a 2-bar 120 BPM click loop, then the browser's synced
    // render of it at 90 BPM.
    if (action == "loop-sync")
    {
        auto loop = out.getSiblingFile ("Click Loop 120bpm.wav");
        const double rate = 44100.0;
        const int length = (int) (rate * 4.0);   // 8 beats at 120
        juce::AudioBuffer<float> clicks (1, length);
        clicks.clear();

        for (int beat = 0; beat < 8; ++beat)
            for (int i = 0; i < 400; ++i)
                clicks.setSample (0, beat * (int) (rate / 2.0) + i, 0.8f * std::sin (i * 0.3f) * (1.0f - i / 400.0f));

        loop.deleteFile();

        if (std::unique_ptr<juce::OutputStream> stream { loop.createOutputStream() })
        {
            juce::WavAudioFormat wav;

            if (auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)))
            {
                writer->writeFromAudioSampleBuffer (clicks, 0, length);
            }
        }

        MediaBrowser browser (engine, getSettings(), "*.wav");
        report << browser.testLoopSync (loop, 90.0);
        return true;
    }

    // Real-Time Properties: notes through it with transpose +5, velocity 50% +10
    // and 100 ms of delay, in 10 ms blocks; then playback quantize on a clip.
    if (session != nullptr && action == "realtime-props")
    {
        auto plugin = session->getPluginCache().createNewPlugin (RealTimePropsPlugin::xmlTypeName, {});
        auto* rtp = dynamic_cast<RealTimePropsPlugin*> (plugin.get());

        if (rtp == nullptr)
            return false;

        rtp->transpose->setParameter (5.0f, juce::dontSendNotification);
        rtp->velocityScale->setParameter (50.0f, juce::dontSendNotification);
        rtp->velocityOffset->setParameter (10.0f, juce::dontSendNotification);
        rtp->delay->setParameter (100.0f, juce::dontSendNotification);
        rtp->reset();

        // C4 on at 5 ms, the transpose changes, C4 off at 25 ms.
        for (int block = 0; block < 20; ++block)
        {
            te::MidiMessageArray midi;
            if (block == 0) midi.addMidiMessage (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0.005, {});
            if (block == 1) rtp->transpose->setParameter (7.0f, juce::dontSendNotification);
            if (block == 2) midi.addMidiMessage (juce::MidiMessage::noteOff (1, 60), 0.005, {});

            rtp->process (midi, 0.01);

            for (auto& m : midi)
                report << "  at " << juce::String (block * 10.0 + m.getTimeStamp() * 1000.0, 1) << " ms: " << m.getDescription() << juce::newLine;
        }

        // Playback quantize: an off-grid note, then 1/16 quantize.
        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (auto* mc = dynamic_cast<te::MidiClip*> (c))
                {
                    mc->getSequence().addNote (90, te::BeatPosition::fromBeats (0.13), te::BeatDuration::fromBeats (0.2), 100, 0, nullptr);
                    auto startOf90 = [mc]
                    {
                        // Beats from the clip's start, quantised as it plays.
                        for (auto* e : mc->getSequence().exportToPlaybackMidiSequence (*mc, te::MidiList::TimeBase::beats, false))
                            if (e->message.isNoteOn() && e->message.getNoteNumber() == 90)
                                return e->message.getTimeStamp();

                        return -1.0;
                    };

                    report << "Off-grid note plays at beat " << juce::String (startOf90(), 3);
                    mc->getQuantisation().setType ("1/4 beat");
                    report << "; with 1/16 playback quantize: " << juce::String (startOf90(), 3)
                           << "; the stored note still at " << [mc]
                           {
                               for (auto* n : mc->getSequence().getNotes())
                                   if (n->getNoteNumber() == 90)
                                       return n->getStartBeat().inBeats();
                               return -1.0;
                           }() << juce::newLine;
                    return true;
                }

        return false;
    }

    // Safe Mode: a bundled plugin (ZAM's compressor, deterministic) on the first
    // track with clips, rendered normally, then in Safe Mode (should match),
    // then with its host crashed (ToneMatic carries on, the plugin silenced).
    if (session != nullptr && action == "safe-mode")
    {
        juce::PluginDescription desc;
        bool found = false;

        // A plugin file not in the list (TONEMATIC_SAFE_TEST_FILE), e.g. one moved aside.
        if (auto path = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_SAFE_TEST_FILE", {}); path.isNotEmpty())
            for (auto* format : engine.getPluginManager().pluginFormatManager.getFormats())
                if (format->fileMightContainThisPluginType (path))
                {
                    juce::OwnedArray<juce::PluginDescription> types;
                    format->findAllTypesForFile (types, path);

                    if (auto* d = types.getFirst())
                    {
                        desc = *d;
                        found = true;
                        break;
                    }
                }

        for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
            if (found)
                break;
            else
            if (d.name.equalsIgnoreCase (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_SAFE_TEST_PLUGIN", "ZamComp")))
            {
                desc = d;
                found = true;
                break;
            }

        if (! found)
        {
            report << "The test plugin isn't in the plugin list";
            return false;
        }

        te::AudioTrack* track = nullptr;

        for (auto* t : te::getAudioTracks (*session))
            if (! t->getClips().isEmpty() && dynamic_cast<te::WaveAudioClip*> (t->getClips().getFirst()) != nullptr)
            {
                track = t;
                break;
            }

        if (track == nullptr)
            return false;

        for (auto* t : te::getAudioTracks (*session))   // just that track in the mix
            t->setMute (t != track);

        auto plugin = session->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, desc);
        track->pluginList.insertPlugin (plugin, 0, nullptr);

        for (auto* p : plugin->getAutomatableParameters())   // (ZamComp) threshold down and some makeup, so it compresses audibly
        {
            if (p->getParameterName() == "Threshold")  p->setParameter (0.3f, juce::sendNotificationSync);
            if (p->getParameterName() == "Makeup")     p->setParameter (0.4f, juce::sendNotificationSync);
        }

        juce::BigInteger all;
        all.setRange (0, te::getAllTracks (*session).size(), true);
        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (12.0, session->getLength().inSeconds())) };
        const auto base = out.withFileExtension ("");

        Export::renderMix (*session, base.getSiblingFile (base.getFileName() + "_normal.wav"), range, all);
        report << "normal: " << plugin->getName() << juce::newLine;

        for (auto* p : plugin->getAutomatableParameters())
            report << "   " << p->getParameterName() << " = " << p->getCurrentValue() << " (" << p->getCurrentValueAsString() << ")" << juce::newLine;

        PluginHosting::toggleSafeMode (*plugin);
        auto* safe = dynamic_cast<SandboxedPlugin*> (track->pluginList[0]);

        if (safe == nullptr || ! safe->isRunning())
        {
            auto attempt = session->getPluginCache().createNewPlugin (SandboxedPlugin::createState (desc));
            auto* sb = dynamic_cast<SandboxedPlugin*> (attempt.get());
            report << "Safe Mode didn't start: " << (sb != nullptr ? sb->getLoadError() : juce::String ("no plugin"));
            return false;
        }

        report << "safe mode: running, " << safe->getAutomatableParameters().size() << " parameters" << juce::newLine;

        for (auto* p : safe->getAutomatableParameters())
            report << "   " << p->getParameterName() << " = " << p->getCurrentValue() << juce::newLine;

        // Having switched it, a new insert of the same plugin starts in Safe Mode.
        {
            auto again = PluginHosting::createExternal (*session, desc);
            report << "next insert of it: " << (dynamic_cast<SandboxedPlugin*> (again.get()) != nullptr ? "Safe Mode" : "normal") << juce::newLine;
        }

        Export::renderMix (*session, base.getSiblingFile (base.getFileName() + "_safe.wav"), range, all);
        report << "safe render: " << safe->blocksProcessed.load() << " blocks through the host, " << safe->blocksTimedOut.load() << " timed out" << juce::newLine;

        // Its window: the plugin's own, from the host, embedded.
        // Open and close its window three times (N4 used to crash ToneMatic on closing).
        for (int i = 0; i < 3; ++i)
            if (auto e = PluginHosting::createEditorFor (*safe))
                e.reset();

        report << "after opening and closing its window 3 times: running " << (safe->isRunning() ? "yes" : "no (it crashed in its own process)") << juce::newLine;

        if (auto editor = PluginHosting::createEditorFor (*safe))
        {
            report << "window: " << editor->getWidth() << " x " << editor->getHeight() << ", "
                  #if JUCE_WINDOWS
                   << (dynamic_cast<juce::HWNDComponent*> (editor->getNumChildComponents() > 0 ? editor->getChildComponent (0) : nullptr) != nullptr
                         ? "the plugin's own, embedded" : "ToneMatic's panel")
                  #endif
                   << juce::newLine;
            editor.reset();
        }

        juce::ValueTree crash ("cmd");
        crash.setProperty ("cmd", "crashForTest", nullptr);
        safe->request (crash, 3000);
        juce::Thread::sleep (500);
        Export::renderMix (*session, base.getSiblingFile (base.getFileName() + "_crashed.wav"), range, all);
        report << "after the host crashed: ToneMatic still here, plugin running: " << (safe->isRunning() ? "yes (NOT detected)" : "no (detected)")
               << juce::newLine;
        return true;
    }

    // The analyzer: a 1 kHz tone at -6 dBFS and 100 Hz at -20 dBFS through
    // it, then its window as a PNG.
    if (session != nullptr && action == "analyzer")
    {
        auto plugin = session->getPluginCache().createNewPlugin (AnalyzerPlugin::xmlTypeName, {});
        auto* analyzer = dynamic_cast<AnalyzerPlugin*> (plugin.get());

        if (analyzer == nullptr)
            return false;

        std::vector<float> tone (AnalyzerPlugin::ringSize);
        for (size_t i = 0; i < tone.size(); ++i)
            tone[i] = 0.5f * std::sin (juce::MathConstants<float>::twoPi * 1000.0f * (float) i / 48000.0f)
                    + 0.1f * std::sin (juce::MathConstants<float>::twoPi * 100.0f * (float) i / 48000.0f);

        analyzer->pushForTest (tone.data(), (int) tone.size(), 48000.0);
        auto editor = analyzer->createEditor();
        editor->setSize (700, 320);
        out.deleteFile();
        juce::FileOutputStream stream (out);
        return juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), stream);
    }

    // Interface software: what the toolbar button would open for each of
    // these device names (the ASIO names as their drivers register them).
    if (action == "interface-editor")
    {
        for (auto* name : { "Avid Eleven Rack ASIO (64-bit)", "Universal Audio Volt", "Blackstar USB Audio", "TONEX",
                            "Focusrite USB ASIO", "ASIO4ALL v2" })
        {
            auto app = InterfaceEditor::findFor (name, true);
            report << name << " -> " << app.shortName << " | " << app.fullName << " | "
                   << (app.executable == juce::File() ? juce::String ("(ASIO control panel)") : app.executable.getFullPathName()) << juce::newLine;
        }

        // Every app for the Eleven Rack, the button's first.
        for (auto& app : InterfaceEditor::findAllFor ("Avid Eleven Rack ASIO (64-bit)"))
            report << "  Eleven Rack app: " << app.fullName << " | " << app.executable.getFullPathName() << juce::newLine;

        // A hand-picked app wins; forgetting it goes back to the automatic one.
        const juce::String testDevice ("ToneMatic Test Interface");
        const auto picked = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        InterfaceEditor::setChosenApp (testDevice, picked);
        report << "picked: " << InterfaceEditor::findFor (testDevice, true).executable.getFileName() << juce::newLine;
        InterfaceEditor::setChosenApp (testDevice, {});
        report << "forgotten: " << InterfaceEditor::findFor (testDevice, true).shortName << juce::newLine;

        // An .exe dropped in the Interface Apps folder, named after the maker.
        auto dropped = InterfaceEditor::getAppsFolder().getChildFile ("ToneMatic Test Editor.exe");
        dropped.getParentDirectory().createDirectory();
        picked.copyFileTo (dropped);
        report << "from the folder: " << InterfaceEditor::findFor (testDevice, true).executable.getFullPathName() << juce::newLine;
        dropped.deleteFile();

        return true;
    }

    // ToneMatic Panel: a scanned plugin (TONEMATIC_PANEL_PLUGIN=part of its
    // name) shown as ToneMatic's knob panel instead of its own GUI; lists
    // what the panel shows and snapshots it to <out>.
    if (session != nullptr && action == "panel")
    {
        const auto wanted = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_PANEL_PLUGIN", "Dragonfly Hall");

        for (auto& desc : engine.getPluginManager().knownPluginList.getTypes())
        {
            if (! desc.name.containsIgnoreCase (wanted))
                continue;

            auto plugin = PluginHosting::createExternal (*session, desc);

            if (plugin == nullptr)
                continue;

            te::getAudioTracks (*session).getFirst()->pluginList.insertPlugin (plugin, 0, nullptr);
            plugin->state.setProperty ("tonematicPanel", true, nullptr);
            report << desc.name << " (" << desc.pluginFormatName << ", " << desc.manufacturerName << ", " << desc.category << "): "
                   << plugin->getAutomatableParameters().size() << " parameters" << juce::newLine;

            if (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_PANEL_LIST", {}).isNotEmpty())
                for (auto* param : plugin->getAutomatableParameters())
                    report << "  [" << param->paramID << "] " << param->getParameterName() << " = " << param->getCurrentValueAsStringWithLabel()
                           << "  (" << param->getValueRange().getStart() << " .. " << param->getValueRange().getEnd() << ")" << juce::newLine;

            auto editor = PluginHosting::createEditorFor (*plugin);
            editor->resized();
            out.deleteFile();
            juce::FileOutputStream stream (out);
            juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), stream);
            report << "panel " << editor->getWidth() << " x " << editor->getHeight() << juce::newLine;

            // Do the controls move the plugin? Turn the first knob up, click
            // the first LED button, and list what changed.
            if (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_PANEL_CLICK", {}).isNotEmpty())
            {
                auto snapshot = [&plugin]
                {
                    std::map<juce::String, float> v;

                    for (auto* param : plugin->getAutomatableParameters())
                        v[param->getParameterName()] = param->getCurrentValue();

                    return v;
                };

                auto changes = [] (const std::map<juce::String, float>& before, const std::map<juce::String, float>& after)
                {
                    juce::StringArray names;

                    for (auto& [name, value] : after)
                        if (auto it = before.find (name); it != before.end() && std::abs (it->second - value) > 1.0e-4f)
                            names.add (name + " " + juce::String (it->second, 3) + " -> " + juce::String (value, 3));

                    return names.joinIntoString (", ");
                };

                std::function<juce::Component* (juce::Component&, std::function<bool (juce::Component&)>)> find;
                find = [&find] (juce::Component& c, std::function<bool (juce::Component&)> wanted) -> juce::Component*
                {
                    for (auto* child : c.getChildren())
                    {
                        if (wanted (*child))
                            return child;

                        if (auto* f = find (*child, wanted))
                            return f;
                    }

                    return nullptr;
                };

                auto before = snapshot();

                if (auto* slider = dynamic_cast<juce::Slider*> (find (*editor, [] (juce::Component& c) { return dynamic_cast<juce::Slider*> (&c) != nullptr; })))
                    slider->setValue (slider->getMaximum(), juce::sendNotificationSync);

                auto afterKnob = snapshot();
                report << "first knob turned up: " << changes (before, afterKnob) << juce::newLine;

                auto* led = find (*editor, [] (juce::Component& c)
                {
                    auto* tip = dynamic_cast<juce::SettableTooltipClient*> (&c);
                    return tip != nullptr && dynamic_cast<juce::Button*> (&c) == nullptr && dynamic_cast<juce::Slider*> (&c) == nullptr
                           && dynamic_cast<juce::Label*> (&c) == nullptr && tip->getTooltip().isNotEmpty();
                });

                if (led != nullptr)
                {
                    auto source = juce::Desktop::getInstance().getMainMouseSource();
                    const auto centre = led->getLocalBounds().getCentre().toFloat();
                    led->mouseDown (juce::MouseEvent (source, centre, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0, 0, 0, 0,
                                                      led, led, juce::Time::getCurrentTime(), centre, juce::Time::getCurrentTime(), 1, false));
                    report << "first LED button clicked: " << changes (afterKnob, snapshot()) << juce::newLine;
                }
            }

            return true;
        }

        report << "no scanned plugin named like " << wanted;
        return false;
    }

    // Stem Splitter: TONEMATIC_STEMS_FILE (or the session's first audio file) split into four.
    if (session != nullptr && action == "stems")
    {
        auto file = juce::File (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_STEMS_FILE", {}));

        if (! file.existsAsFile())
            for (auto* t : te::getAudioTracks (*session))
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst()))
                {
                    file = ac->getSourceFileReference().getFile();
                    break;
                }

        report << StemSplitter::test (engine, file, out.getSiblingFile ("stems"));
        return true;
    }

    // Six stems: the six-stem model (downloaded first if it isn't here) on the Pad's clip.
    if (session != nullptr && action == "stems6")
    {
        if (! StemSplitter::isModelInstalled (6))
        {
            const auto error = StemSplitter::downloadModel ({}, 6);
            report << "download: " << (error.isEmpty() ? juce::String ("ok") : error) << juce::newLine;
        }

        int stems = 0;
        report << "check: " << (StemSplitter::checkModel (StemSplitter::getModelFile (6), &stems).isEmpty() ? juce::String (stems) + " stems" : juce::String ("not usable")) << juce::newLine;

        for (auto* t : te::getAudioTracks (*session))
            if (t->getName() == "Pad")
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst()))
                    report << StemSplitter::test (engine, ac->getSourceFileReference().getFile(), out.getSiblingFile ("stems6"), 6);

        return true;
    }

    // Scripts: the examples run on the session, a custom action, an error caught.
    // Script FX: each example in the Effects folder through it (level, time per second of audio),
    // a knob, then a typo, a run-time error and an endless loop.
    if (session != nullptr && action == "script-fx")
    {
        auto plugin = session->getPluginCache().createNewPlugin (ScriptFXPlugin::xmlTypeName, {});

        if (auto* sfx = dynamic_cast<ScriptFXPlugin*> (plugin.get()))
        {
            report << sfx->test();
            sfx->loadFile (ScriptFXPlugin::getEffectsFolder().getChildFile ("Lowpass.lua"));
            sfx->compileNow();

            // The code window, photographed and closed.
            sfx->openScriptEditor();

            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* w = dynamic_cast<juce::DocumentWindow*> (juce::Desktop::getInstance().getComponent (i)); w != nullptr && w->getName().startsWith ("Script --"))
                {
                    const auto png = out.getSiblingFile (out.getFileNameWithoutExtension() + "-code.png");
                    png.deleteFile();
                    juce::FileOutputStream stream (png);
                    juce::PNGImageFormat().writeImageToStream (w->getContentComponent()->createComponentSnapshot (w->getContentComponent()->getLocalBounds()), stream);
                    delete w;
                    break;
                }

            if (auto editor = PluginHosting::createEditorFor (*sfx))
            {
                // (The script compiles on the message loop; the editor shows what's compiled.)
                const auto png = out.withFileExtension ("png");
                png.deleteFile();
                juce::FileOutputStream stream (png);
                juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), stream);
            }

            return ! report.contains ("CHANGED") && report.contains ("passes through");
        }

        return false;
    }

    if (session != nullptr && action == "scripts")
    {
        Scripting::Context context;
        context.edit = session.get();
        context.actions = &actions;
        context.status = [&report] (const juce::String& m) { report << "  status: " << m << juce::newLine; };

        auto names = [&session]
        {
            juce::StringArray n;
            for (auto* t : te::getAudioTracks (*session)) n.add (t->getName());
            return n.joinIntoString (", ");
        };

        report << "scripts: " << Scripting::getScripts().size() << " in " << Scripting::getScriptsFolder().getFullPathName() << juce::newLine;
        report << "before: " << names() << juce::newLine;

        for (auto* name : { "Number the tracks", "Add a vocal tracking set" })
        {
            auto error = Scripting::runFile (Scripting::getScriptsFolder().getChildFile (juce::String (name) + ".lua"), context);
            report << name << ": " << (error.isEmpty() ? juce::String ("ok") : error) << juce::newLine;
        }

        report << "after: " << names() << juce::newLine;

        juce::String log;
        auto error = Scripting::run ("tm.setVolume(1, -6); tm.setTempo(90); print('kick', tm.volume(1), 'dB at', tm.tempo(), 'BPM')",
                                     "inline", context, &log);
        report << "inline: " << (error.isEmpty() ? log.trim() : error) << juce::newLine;

        // A script is one undo step (fader moves aren't undoable in the engine, so: a track add).
        const int tracksBefore = te::getAudioTracks (*session).size();
        Scripting::run ("tm.addTrack('Undo me'); tm.addTrack('And me')", "two tracks", context);
        const int tracksAfter = te::getAudioTracks (*session).size();
        session->getUndoManager().undo();
        report << "script added " << (tracksAfter - tracksBefore) << " tracks; one undo removed " << (tracksAfter - te::getAudioTracks (*session).size()) << juce::newLine;

        report << "a typo: " << Scripting::run ("tm.nosuch()", "typo", context) << juce::newLine;
        report << "an endless loop: " << Scripting::run ("while true do end", "loop", context) << juce::newLine;
        report << "os.execute: " << Scripting::run ("os.execute('calc')", "unsafe", context) << juce::newLine;

        // Plugins, markers and clips from a script.
        juce::String fxLog;
        auto fxError = Scripting::run (R"lua(
            local t = tm.addTrack('FX test')
            local d = tm.addFX(t, 'ToneMatic Delay')
            local c = tm.addFX(t, 'ToneMatic Compressor/Limiter')
            local a = tm.addFX(t, 'aw:Density')
            print('fx:', tm.fxCount(t), tm.fxName(t, 1), tm.fxName(t, 2), tm.fxName(t, 3))
            local names = tm.fxParams(t, c)
            print('compressor params:', #names, names[1])
            local lo, hi = tm.fxParamRange(t, c, 1)
            tm.fxParam(t, c, 1, -20)
            print('threshold:', tm.fxParam(t, c, 1), tm.fxParamText(t, c, 1), 'range', lo, hi)
            tm.audition(t, a)
            print('audition Density:', tm.fxEnabled(t, 1), tm.fxEnabled(t, 2), tm.fxEnabled(t, 3))
            tm.audition(t)
            print('ended:', tm.fxEnabled(t, 1), tm.fxEnabled(t, 2), tm.fxEnabled(t, 3))
            tm.moveFX(t, 3, 1)
            tm.renameFX(t, 1, 'My Density')
            print('moved and renamed:', tm.fxName(t, 1), tm.fxName(t, 2))
            tm.saveChain(t, 'Script test chain')
            local t2 = tm.addTrack('Chain copy')
            print('chain loaded:', tm.loadChain(t2, 'Script test chain'), 'plugins;', tm.fxName(t2, 1))
            tm.removeFX(t2, 1)
            print('after remove:', tm.fxCount(t2))
            local m = tm.addMarker(4, 'Chorus')
            tm.addMarker(2, 'Verse')
            print('markers:', tm.markers(), tm.marker(1).name, tm.marker(1).time, tm.marker(2).name)
            tm.removeMarker(1)
            print('after removing one:', tm.markers(), tm.marker(1).name)
            for i = 1, tm.tracks() do
                if tm.clips(i) > 0 then
                    local before = tm.clips(i)
                    local cl = tm.clip(i, 1)
                    local right = tm.splitClip(i, 1, cl.start + cl.length / 2)
                    tm.setClipName(i, 1, 'Left half')
                    print('split track', i, ':', before, '->', tm.clips(i), 'clips; first:', tm.clip(i, 1).name)
                    tm.deleteClip(i, right)
                    print('deleted the right half:', tm.clips(i))
                    break
                end
            end
        )lua", "fx api", context, &fxLog);
        report << "plugins, markers, clips:" << juce::newLine << (fxError.isEmpty() ? fxLog : "ERROR: " + fxError) << juce::newLine;
        PluginHosting::getChainsFolder (engine).getChildFile ("Script test chain.tonechain").deleteFile();

        auto custom = Scripting::makeCustomAction ("ToneMatic test action", { "toggleLoop", "toggleClick" });
        report << "custom action file:" << juce::newLine << custom.loadFileAsString();
        custom.deleteFile();
        return fxError.isEmpty();
    }

    // Split into Stems on a clip in the session (the Pad's): the four tracks, lined up, the clip muted.
    if (session != nullptr && action == "stems-clip")
    {
        // (Needs the 4-stem model, a separate download: without it there's nothing to test.)
        if (! StemSplitter::isModelInstalled (4))
        {
            report << "skipped: the 4-stem model isn't installed (Split into Stems offers to download it)" << juce::newLine;
            return true;
        }

        for (auto* t : te::getAudioTracks (*session))
            if (t->getName() == "Pad")
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst()))
                {
                    auto error = StemSplitter::splitClipNow (*ac);
                    report << "split: " << (error.isEmpty() ? juce::String ("ok") : error) << juce::newLine;

                    for (auto* track : te::getAudioTracks (*session))
                        if (track->getName().startsWith ("Pad "))
                            if (auto* c = dynamic_cast<te::AudioClipBase*> (track->getClips().getFirst()))
                                report << track->getName() << ": " << c->getSourceFileReference().getFile().getFileName() << " at "
                                       << juce::String (c->getPosition().getStart().inSeconds(), 3) << " s, " << juce::String (c->getPosition().getLength().inSeconds(), 2)
                                       << " s long, file " << (c->getSourceFileReference().getFile().existsAsFile() ? "found" : "MISSING") << juce::newLine;

                    report << "original muted: " << (ac->isMuted() ? "yes" : "no") << juce::newLine;
                    te::EditFileOperations (*session).writeToFile (sessionFile, false);
                    return error.isEmpty();
                }

        report << "no Pad clip";
        return false;
    }

    // Import: TONEMATIC_IMPORT_FILE onto a new track, as a drop does; what the engine makes of it.
    if (session != nullptr && action == "import-file")
    {
        juce::File f (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_IMPORT_FILE", {}));
        te::AudioFile af (engine, f);
        const auto info = af.getInfo();
        report << f.getFileName() << ": valid " << (af.isValid() ? "yes" : "no") << ", " << info.sampleRate << " Hz, " << info.numChannels
               << " ch, " << juce::String (af.getLength(), 2) << " s, format " << (info.format != nullptr ? info.format->getFormatName() : juce::String ("none"))
               << ", needs cached proxy " << (info.needsCachedProxy ? "yes" : "no") << juce::newLine;

        auto* track = AtijEngine::getOrAddAudioTrack (*session, (int) te::getAudioTracks (*session).size());
        auto error = SessionFiles::importAudio (*track, f, 0.0);
        report << "import: " << (error.isEmpty() ? juce::String ("ok") : error) << juce::newLine;

        if (auto* clip = dynamic_cast<te::WaveAudioClip*> (track->getClips().getFirst()))
        {
            auto pf = clip->getPlaybackFile();
            report << "clip " << clip->getName() << " at " << clip->getPosition().getStart().inSeconds() << " s, " << juce::String (clip->getPosition().getLength().inSeconds(), 2)
                   << " s; source " << clip->getSourceFileReference().getFile().getFullPathName() << " (exists " << (clip->getSourceFileReference().getFile().existsAsFile() ? "yes" : "no")
                   << "); playback file " << pf.getFile().getFullPathName() << " valid " << (pf.isValid() ? "yes" : "no") << juce::newLine;
        }

        te::EditFileOperations (*session).writeToFile (sessionFile, false);
        return true;
    }

    // Recorded drum kits: every kit downloaded and installed; what each drum came from.
    if (action == "install-kits")
    {
        for (auto& source : DrumKitLibrary::sources())
        {
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            auto error = DrumKitLibrary::install (source.kit);
            report << "== " << DrumKit::kits[source.kit].name << " (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1) << " s): "
                   << (error.isEmpty() ? juce::String ("ok") : error) << juce::newLine;

            if (error.isEmpty())
                report << DrumKitLibrary::getFolder (source.kit).getChildFile ("LICENSE.txt").loadFileAsString().fromFirstOccurrenceOf ("Author:", true, false) << juce::newLine;
        }

        return DrumKitLibrary::allInstalled();
    }

    // Score: the session's first MIDI clip as notation, to <out> (a PNG).
    if (session != nullptr && action == "score")
    {
        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (auto* mc = dynamic_cast<te::MidiClip*> (c))
                {
                    juce::String stats;
                    auto image = ScoreView::render (*mc, 1200, 1.4f, 1, &stats);
                    out.deleteFile();
                    juce::FileOutputStream stream (out);
                    juce::PNGImageFormat().writeImageToStream (image, stream);
                    report << t->getName() << " / " << mc->getName() << ": " << mc->getSequence().getNumNotes() << " notes -> " << stats << juce::newLine;

                    // The whole session, as MusicXML (read back) and PDF.
                    const auto xml = out.getSiblingFile ("score.musicxml"), pdf = out.getSiblingFile ("score.pdf");
                    report << "MusicXML: " << (ScoreView::exportSession (*session, xml).isEmpty() ? "written" : "FAILED");

                    if (auto doc = juce::XmlDocument::parse (xml))
                    {
                        int parts = 0, measures = 0, notes = 0, rests = 0, ties = 0;

                        for (auto* part : doc->getChildWithTagNameIterator ("part"))
                        {
                            ++parts;

                            for (auto* m : part->getChildWithTagNameIterator ("measure"))
                            {
                                ++measures;

                                for (auto* n : m->getChildWithTagNameIterator ("note"))
                                {
                                    if (n->getChildByName ("rest") != nullptr) ++rests;
                                    else if (n->getChildByName ("chord") == nullptr) ++notes;
                                    if (n->getChildByName ("tie") != nullptr) ++ties;
                                }
                            }
                        }

                        report << ", parses: " << doc->getTagName() << ", " << parts << " parts (";

                        for (auto* sp : doc->getChildByName ("part-list")->getChildWithTagNameIterator ("score-part"))
                            report << sp->getChildElementAllSubText ("part-name", {}) << " ";

                        report.trimEnd();
                        report << "), " << measures << " measures, " << notes << " notes and chords, " << rests << " rests, " << ties << " tied" << juce::newLine;
                    }

                    report << "PDF: " << (ScoreView::exportSession (*session, pdf).isEmpty() ? "written" : "FAILED");
                    juce::MemoryBlock bytes;
                    pdf.loadFileAsData (bytes);
                    const std::string raw ((const char*) bytes.getData(), bytes.getSize());
                    int pages = 0;

                    for (auto at = raw.find ("/Type /Page /Parent"); at != std::string::npos; at = raw.find ("/Type /Page /Parent", at + 1))
                        ++pages;

                    report << ", " << (int) (bytes.getSize() / 1024) << " KB, starts " << juce::String (raw.substr (0, 8))
                           << ", ends " << (raw.find ("%%EOF", raw.size() - 8) != std::string::npos ? "%%EOF" : "BADLY") << ", " << pages << " page(s)" << juce::newLine;
                    return true;
                }

        report << "no MIDI clip";
        return false;
    }

    // Spectral editing: a box over one tone of two; the window on the Snare clip.
    if (action == "spectral")
    {
        report << SpectralEditor::test (out.getSiblingFile ("spectral"));

        if (session != nullptr)
            for (auto* t : te::getAudioTracks (*session))
                if (t->getName() == "Snare")
                    if (auto* ac = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst()))
                    {
                        juce::FileOutputStream stream (out.getSiblingFile ("spectral").getChildFile ("window.png"));
                        juce::PNGImageFormat().writeImageToStream (SpectralEditor::renderEditor (*ac), stream);
                    }
        return true;
    }

    // The Drummer: a Drummer track, every style, the pad, takes, half-time, follow.
    if (session != nullptr && action == "drummer")
    {
        report << Drummer::test (*session);
        te::EditFileOperations (*session).writeToFile (sessionFile, false);

        for (auto* t : te::getAudioTracks (*session))
            if (auto* mc = dynamic_cast<te::MidiClip*> (t->getClips().getFirst()); mc != nullptr && Drummer::isDrummerClip (*mc))
            {
                out.deleteFile();
                juce::FileOutputStream stream (out);
                juce::PNGImageFormat().writeImageToStream (Drummer::renderEditor (*mc), stream);
                break;
            }
        return true;
    }

    // Import Session Data: two tracks of this session's own file, back in (with
    // their audio copied), then undone; and a Reaper project's tracks.
    if (session != nullptr && action == "import-session-data")
    {
        auto source = ImportSessionData::read (sessionFile);
        report << "source: " << source.tracks.size() << " tracks" << juce::newLine;
        const auto before = te::getAudioTracks (*session).size();
        const auto copyTo = sessionFile.getSiblingFile ("Imported Audio");
        report << ImportSessionData::importTracks (*session, source, { 0, 3 }, copyTo) << juce::newLine;

        for (auto* t : te::getAudioTracks (*session))
            if (te::getAudioTracks (*session).indexOf (t) >= before)
                for (auto* c : t->getClips())
                    if (auto* ac = dynamic_cast<te::AudioClipBase*> (c))
                        report << "  " << t->getName() << " / " << c->getName() << ": " << ac->getSourceFileReference().getFile().getFileName()
                               << (ac->getSourceFileReference().getFile().isAChildOf (copyTo) ? " (copied in)" : "")
                               << (ac->getAudioFile().isValid() ? ", plays" : ", MISSING") << juce::newLine;

        report << "tracks now " << te::getAudioTracks (*session).size() << " (were " << before << ")";
        session->getUndoManager().undo();
        report << ", after undo " << te::getAudioTracks (*session).size() << juce::newLine;
        return true;
    }

    // Subprojects: a copy of this session inserted as one, its file saved again
    // (later), refreshed.
    if (session != nullptr && action == "subprojects")
    {
        auto subFolder = sessionFile.getParentDirectory().getSiblingFile (sessionFile.getParentDirectory().getFileName() + " sub");
        subFolder.deleteRecursively();
        sessionFile.getParentDirectory().copyDirectoryTo (subFolder);
        auto sub = subFolder.getChildFile ("Verse.tracktionedit");
        subFolder.getChildFile (sessionFile.getFileName()).moveFileTo (sub);

        auto render = [this] (const juce::File& s, const juce::File& o) { return renderSubproject (s, o); };
        const auto audioFolder = SessionFiles::getAudioFolder (sessionFile);
        juce::String r;
        auto* clip = Subprojects::insert (*session, sub, te::TimePosition::fromSeconds (4.0), audioFolder, render, r);
        report << r << juce::newLine;

        if (clip != nullptr)
        {
            report << "clip: " << clip->getName() << " at " << juce::String (clip->getPosition().getStart().inSeconds(), 2) << " s, "
                   << juce::String (clip->getPosition().getLength().inSeconds(), 2) << " s long, subproject: "
                   << (Subprojects::isSubproject (*clip) ? Subprojects::sourceOf (*clip).getFileName() : juce::String ("no")) << juce::newLine;
            report << "refresh, unchanged: " << Subprojects::refresh (*session, audioFolder, render).size() << " bounced again" << juce::newLine;
            sub.setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::minutes (1));   // (saved since)
            const auto updated = Subprojects::refresh (*session, audioFolder, render);
            report << "refresh, saved since: " << updated.joinIntoString (", ") << " bounced again" << juce::newLine;

            for (auto* t : te::getAudioTracks (*session))
                for (auto* c : t->getClips())
                    if (Subprojects::isSubproject (*c))
                        report << "  the clip now plays " << juce::File (c->state[te::IDs::source].toString()).getFileName()
                               << ", " << juce::String (c->getPosition().getLength().inSeconds(), 2) << " s" << juce::newLine;
        }

        subFolder.deleteRecursively();
        return true;
    }

    // Session Players: the Bass and Keyboard Players' styles over Am-F-C-G.
    if (session != nullptr && action == "session-players")
    {
        report << SessionPlayers::test (*session);

        for (auto* t : te::getAudioTracks (*session))
            if (auto* mc = dynamic_cast<te::MidiClip*> (t->getClips().getFirst()); mc != nullptr && SessionPlayers::isPlayerClip (*mc))
            {
                auto png = out.withFileExtension (t->getName().containsIgnoreCase ("bass") ? "bass.png" : "keys.png");
                png.deleteFile();
                juce::FileOutputStream stream (png);
                juce::PNGImageFormat().writeImageToStream (SessionPlayers::renderEditor (*mc), stream);
            }

        return true;
    }

    // Control surfaces: which drivers the engine made.
    if (action == "control-surfaces")
    {
        for (auto* c : engine.getExternalControllerManager().getControllers())
            report << c->getName() << (c->isEnabled() ? " (on)" : " (off)") << juce::newLine;

        report << "Mackie found: " << (ControlSurfaces::findMackie (engine) != nullptr ? "yes" : "no") << juce::newLine;
        report << "HUI found: " << (ControlSurfaces::findHui (engine) != nullptr ? "yes" : "no") << juce::newLine;

        // A Mackie surface's fader 1 and Play button reach the session (they
        // didn't: no track was mapped to any fader, and Play had no session).
        if (auto* mackie = ControlSurfaces::findMackie (engine); mackie != nullptr && session != nullptr)
        {
            auto& ecm = engine.getExternalControllerManager();
            auto* ui = dynamic_cast<AtijUIBehaviour*> (&engine.getUIBehaviour());
            auto focused = ui != nullptr ? ui->focusedEdit : nullptr;

            if (ui != nullptr)
                ui->focusedEdit = [s = session.get()] { return s; };

            ecm.setCurrentEdit (session.get(), nullptr);
            mackie->currentEditChanged (session.get());
            auto* first = te::getAudioTracks (*session).getFirst();
            const auto before = first->getVolumePlugin()->getVolumeDb();
            auto& surface = mackie->getControlSurface();
            surface.acceptMidiMessage (0, juce::MidiMessage::noteOn (1, 0x68, (juce::uint8) 127));   // fader 1 touched
            surface.acceptMidiMessage (0, juce::MidiMessage::pitchWheel (1, juce::roundToInt (te::decibelsToVolumeFaderPosition (-6.0f) * 16383.0f)));
            surface.acceptMidiMessage (0, juce::MidiMessage::noteOn (1, 0x68, (juce::uint8) 0));
            surface.acceptMidiMessage (0, juce::MidiMessage::noteOn (1, 0x5e, (juce::uint8) 127));   // Play
            report << "Mackie fader 1 (" << first->getName() << "): " << juce::String (before, 1) << " -> "
                   << juce::String (first->getVolumePlugin()->getVolumeDb(), 1) << " dB; Play: "
                   << (session->getTransport().isPlaying() ? "playing" : "NOT playing") << juce::newLine;
            session->getTransport().stop (false, false);
            mackie->currentEditChanged (nullptr);
            ecm.setCurrentEdit (nullptr, nullptr);

            if (ui != nullptr)
                ui->focusedEdit = focused;
        }

        {
            // The Options > Control Surface panel, next to the report.
            ControlSurfaces::Panel panel (engine);
            const auto png = out.getSiblingFile (out.getFileNameWithoutExtension() + "_panel.png");
            png.deleteFile();
            juce::FileOutputStream stream (png);
            juce::PNGImageFormat().writeImageToStream (panel.createComponentSnapshot (panel.getLocalBounds()), stream);
        }

        return ControlSurfaces::findMackie (engine) != nullptr && ControlSurfaces::findHui (engine) != nullptr;
    }

    // Track Stacks from several picked tracks: a summing stack (its fader
    // carries their sound), a folder stack (a VCA over theirs, no summing),
    // moving tracks in and out, the picked-tracks rule, undo.
    if (session != nullptr && action == "stacks")
    {
        auto byName = [&] (const juce::String& n) -> te::AudioTrack*
        {
            for (auto* t : te::getAudioTracks (*session))
                if (t->getName() == n)
                    return t;

            return nullptr;
        };

        auto* kick = byName ("Kick");
        auto* snare = byName ("Snare");
        auto* hats = byName ("Hats");
        auto* bass = byName ("Bass");
        auto* pad = byName ("Pad");
        auto* keys = byName ("Keys");

        if (kick == nullptr || snare == nullptr || hats == nullptr || bass == nullptr || pad == nullptr || keys == nullptr)
            return false;

        auto names = [] (te::FolderTrack& stack)
        {
            juce::StringArray n;
            for (auto* t : stack.getAllSubTracks (false))
                n.add (t->getName());
            return n.joinIntoString (", ");
        };

        // The picked tracks: Hats, then Ctrl+click Kick and Snare (order of picking doesn't matter).
        AtijEdit::State picks;
        picks.selectOnlyTrack (hats->itemID);
        picks.selectedTracks = { hats->itemID, kick->itemID, snare->itemID };
        picks.selectedTrackID = snare->itemID;
        report << "picked: " << picks.numSelectedTracks() << " tracks";
        picks.selectedTrackID = bass->itemID;   // (selected elsewhere, e.g. in the mixer: the old picks don't count)
        report << "; after another track is selected on its own: " << picks.numSelectedTracks() << juce::newLine;
        picks.selectedTrackID = snare->itemID;

        auto& um = session->getUndoManager();
        um.beginNewTransaction ("New Summing Stack");
        auto* drums = TrackStacks::createStackFrom (TrackStacks::getTracks (*session, picks.getSelectedTrackIDs()), true);

        if (drums == nullptr)
            return false;

        report << drums->getName() << ": summing " << (drums->isSubmixFolder() ? "yes" : "no") << ", holds " << names (*drums) << juce::newLine;

        um.beginNewTransaction ("New Folder Stack");
        auto* folder = TrackStacks::createStackFrom ({ pad, bass }, false);

        if (folder == nullptr)
            return false;

        report << folder->getName() << ": summing " << (folder->isSubmixFolder() ? "yes" : "no") << ", VCA " << (TrackStacks::isVca (*folder) ? "yes" : "no")
               << ", holds " << names (*folder) << juce::newLine;

        // What comes out: only one stack's tracks playing, its fader at 0 dB and then right down.
        auto all = te::getAllTracks (*session);
        juce::BigInteger bits;
        bits.setRange (0, all.size(), true);
        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (8.0, session->getLength().inSeconds())) };

        auto rmsDb = [&] (te::Edit& e)
        {
            auto f = out.getSiblingFile ("stacks.wav");
            Export::renderMix (e, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
        };

        auto soloStack = [] (te::Edit& e, te::FolderTrack& stack)
        {
            for (auto* t : te::getAudioTracks (e))
                t->setMute (! t->isAChildOf (stack));
        };

        // Saved and opened again (a new folder links its VCA a moment later,
        // after the message loop -- which --batch doesn't run; opening links it at once).
        const auto saved = sessionFile.getSiblingFile ("stacks_saved.tracktionedit");
        te::EditFileOperations (*session).writeToFile (saved, false);
        auto reopened = te::loadEditFromFile (engine, saved);
        te::FolderTrack* drums2 = nullptr;
        te::FolderTrack* folder2 = nullptr;

        for (auto* st : TrackStacks::getStacks (*reopened))
        {
            if (st->getName() == drums->getName())  drums2 = st;
            if (st->getName() == folder->getName()) folder2 = st;
        }

        if (drums2 == nullptr || folder2 == nullptr)
        {
            report << "reopened " << saved.getFullPathName() << " (" << (saved.existsAsFile() ? "written" : "NOT written") << "): "
                   << te::getAllTracks (*reopened).size() << " tracks, " << TrackStacks::getStacks (*reopened).size() << " stacks" << juce::newLine;

            for (auto* t : te::getAllTracks (*reopened))
                report << "  " << t->getName() << (dynamic_cast<te::FolderTrack*> (t) != nullptr ? " (folder)" : "") << juce::newLine;

            return false;
        }

        report << "saved and reopened: " << drums2->getName() << " (" << names (*drums2) << "), " << folder2->getName() << " (" << names (*folder2) << ")" << juce::newLine;

        soloStack (*reopened, *drums2);
        const auto drumsUp = rmsDb (*reopened);
        drums2->getVolumePlugin()->setVolumeDb (-100.0f);
        const auto drumsDown = rmsDb (*reopened);
        report << "drums alone, stack fader 0 dB: " << juce::String (drumsUp, 1) << " dB RMS; fader down: " << juce::String (drumsDown, 1) << " dB" << juce::newLine;

        soloStack (*reopened, *folder2);
        const auto folderUp = rmsDb (*reopened);
        folder2->getVCAPlugin()->setVolumeDb (-12.0f);
        const auto folderVca = rmsDb (*reopened);
        report << "folder alone, VCA 0 dB: " << juce::String (folderUp, 1) << " dB RMS; VCA -12 dB: " << juce::String (folderVca, 1)
               << " dB; Bass's own fader still " << juce::String (bass->getVolumePlugin()->getVolumeDb(), 1) << " dB" << juce::newLine;
        reopened.reset();
        saved.deleteFile();

        // Keys dropped onto the drums' header, then Kick and Keys out again (in order).
        um.beginNewTransaction ("Move into Stack");
        TrackStacks::moveIntoStack (juce::Array<te::Track*> { keys }, *drums);
        report << "Keys into " << drums->getName() << ": " << names (*drums) << juce::newLine;

        um.beginNewTransaction ("Remove from Stack");
        juce::Array<te::Track*> leaving { kick, keys };
        for (int i = leaving.size(); --i >= 0;)
            TrackStacks::removeFromStack (*leaving[i]);

        juce::StringArray top;
        for (auto* t : te::getAllTracks (*session))
            if (t->getParentFolderTrack() == nullptr && (dynamic_cast<te::AudioTrack*> (t) != nullptr || TrackStacks::isStack (*t)))
                top.add (t->getName());

        report << "Kick and Keys out: " << drums->getName() << " holds " << names (*drums) << "; top level: " << top.joinIntoString (", ") << juce::newLine;

        // Undo, step by step, back to no stacks.
        for (int i = 0; i < 4; ++i)
            um.undo();

        report << "after 4 undos: " << TrackStacks::getStacks (*session).size() << " stacks" << juce::newLine;
        return true;
    }

    // A summing stack's own output (to another track, kept when its tracks
    // change, saved), and a track in it that doesn't play into it (send to
    // parent off) -- heard through renders.
    if (session != nullptr && action == "stack-routing")
    {
        auto byName = [] (te::Edit& e, const juce::String& n) -> te::AudioTrack*
        {
            for (auto* t : te::getAudioTracks (e))
                if (t->getName() == n)
                    return t;

            return nullptr;
        };

        auto* kick = byName (*session, "Kick");
        auto* snare = byName (*session, "Snare");
        auto* hats = byName (*session, "Hats");
        auto* pad = byName (*session, "Pad");

        if (kick == nullptr || snare == nullptr || hats == nullptr || pad == nullptr)
            return false;

        auto& um = session->getUndoManager();
        um.beginNewTransaction ("stack");
        auto* drums = TrackStacks::createStackFrom ({ kick, snare, hats }, true);

        if (drums == nullptr)
            return false;

        juce::BigInteger bits;
        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (8.0, session->getLength().inSeconds())) };

        auto rmsDb = [&] (te::Edit& e)
        {
            bits.clear();
            bits.setRange (0, te::getAllTracks (e).size(), true);
            auto f = out.getSiblingFile ("stack_routing.wav");
            Export::renderMix (e, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
        };

        auto playOnly = [] (te::Edit& e, std::initializer_list<juce::String> names)
        {
            for (auto* t : te::getAudioTracks (e))
                t->setMute (std::find (names.begin(), names.end(), t->getName()) == names.end());
        };

        auto db = [] (float v) { return juce::String (v, 1) + " dB"; };

        // 1. The stack into the Pad track (Pad's own clips muted and its inserts off,
        // so only the drums come through it, untouched).
        for (auto* c : pad->getClips())
            c->setMuted (true);

        for (auto* plugin : PluginHosting::getInserts (*pad))
            plugin->setEnabled (false);

        playOnly (*session, { "Kick", "Snare", "Hats", "Pad" });
        const auto toMaster = rmsDb (*session);
        um.beginNewTransaction ("Output");
        drums->getOrCreateOwnOutput().setOutputToTrack (pad);
        const auto throughPad = rmsDb (*session);
        pad->getVolumePlugin()->setVolumeDb (-100.0f);
        const auto padDown = rmsDb (*session);
        pad->getVolumePlugin()->setVolumeDb (0.0f);
        report << "drums -> Master " << db (toMaster) << "; stack output " << Routing::getOutputName (*drums) << ": " << db (throughPad)
               << "; Pad's fader down: " << db (padDown) << juce::newLine;

        // 2. Its first track leaves: the stack keeps its output (it used to be the first track's).
        um.beginNewTransaction ("out");
        TrackStacks::removeFromStack (*kick);
        report << "Kick out of the stack: stack output " << Routing::getOutputName (*drums) << ", Kick's " << Routing::getOutputName (*kick) << juce::newLine;
        um.undo();
        kick = byName (*session, "Kick");   // (undoing a move makes the track's object anew: look it up again)
        report << "(undone: Kick back in " << (kick != nullptr && TrackStacks::getStack (*kick) == drums ? drums->getName() : juce::String ("?")) << ")" << juce::newLine;

        // 3. Saved and opened again.
        const auto saved = sessionFile.getSiblingFile ("stack_routing_saved.tracktionedit");
        te::EditFileOperations (*session).writeToFile (saved, false);

        {
            auto reopened = te::loadEditFromFile (engine, saved);
            te::FolderTrack* drums2 = nullptr;

            for (auto* st : TrackStacks::getStacks (*reopened))
                if (st->getName() == drums->getName())
                    drums2 = st;

            playOnly (*reopened, { "Kick", "Snare", "Hats", "Pad" });

            if (drums2 != nullptr)
                report << "saved and reopened: stack output " << Routing::getOutputName (*drums2) << ", " << db (rmsDb (*reopened)) << juce::newLine;
        }

        saved.deleteFile();

        // 4. Snare not into the stack (send to parent off), out to the Master itself.
        um.beginNewTransaction ("Output");
        drums->getOrCreateOwnOutput().setOutputToDefaultDevice (false);
        playOnly (*session, { "Snare" });
        const auto snareAlone = rmsDb (*session);
        drums->getVolumePlugin()->setVolumeDb (-100.0f);
        const auto summedStackDown = rmsDb (*session);
        um.beginNewTransaction ("Output");
        snare->setExcludedFromParentSubmix (true);
        snare->getOutput().setOutputToDefaultDevice (false);
        const auto ownStackDown = rmsDb (*session);
        report << "Snare alone " << db (snareAlone) << "; stack fader down, Snare into the stack: " << db (summedStackDown)
               << "; Snare not into it: " << db (ownStackDown) << " (its output " << Routing::getOutputName (*snare)
               << ", still in " << (TrackStacks::getStack (*snare) != nullptr ? TrackStacks::getStack (*snare)->getName() : juce::String ("none")) << ")" << juce::newLine;
        snare->setExcludedFromParentSubmix (false);
        report << "Snare back into the stack: " << db (rmsDb (*session)) << ", output " << Routing::getOutputName (*snare) << juce::newLine;
        drums->getVolumePlugin()->setVolumeDb (0.0f);

        // 5. Undo, all the way: no stack, and nothing left silent.
        for (int i = 0; i < 12 && um.canUndo(); ++i)
            um.undo();

        kick = byName (*session, "Kick");   // (made anew by the undos)

        if (kick == nullptr)
            return false;

        playOnly (*session, { "Kick", "Snare", "Hats" });
        report << "undone: " << TrackStacks::getStacks (*session).size() << " stacks; drums " << db (rmsDb (*session))
               << ", Kick's output " << Routing::getOutputName (*kick) << juce::newLine;
        return true;
    }

    // Polarity and track delay: two copies of the kick cancel when one is
    // flipped; a copy 1 ms late, played 1 ms early, cancels again.
    if (session != nullptr && action == "track-align")
    {
        te::AudioTrack* kick = nullptr;

        for (auto* t : te::getAudioTracks (*session))
            if (t->getName() == "Kick")
                kick = t;

        auto* source = kick != nullptr ? dynamic_cast<te::WaveAudioClip*> (kick->getClips().getFirst()) : nullptr;

        if (source == nullptr)
            return false;

        const auto file = source->getAudioFile().getFile();
        const auto pos = source->getPosition();
        juce::Array<te::AudioTrack*> copies;
        session->getUndoManager().beginNewTransaction ("Copies");

        for (auto* name : { "A", "B" })
        {
            auto t = session->insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (*session).getLast()), nullptr);
            t->setName (name);
            t->insertWaveClip (name, file, { pos.time, pos.offset }, false);
            copies.add (t.get());
        }

        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (6.0, session->getLength().inSeconds())) };

        auto rmsDb = [&]
        {
            juce::BigInteger bits;
            bits.setRange (0, te::getAllTracks (*session).size(), true);
            auto f = out.getSiblingFile ("track_align.wav");
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
        };

        auto db = [] (float v) { return juce::String (v, 1) + " dB"; };

        for (auto* t : te::getAudioTracks (*session))
            t->setMute (! copies.contains (t));

        auto* a = copies[0];
        auto* b = copies[1];
        report << "A + B: " << db (rmsDb());
        TrackAlign::setInverted (*b, true);
        report << "; B flipped: " << db (rmsDb()) << " (plugin hidden from inserts: " << (PluginHosting::getInserts (*b).isEmpty() ? "yes" : "no") << ")" << juce::newLine;

        TrackAlign::setDelayMs (*b, 1.0f);
        report << "B flipped, +1 ms: " << db (rmsDb());

        // B's clip 1 ms late, the track 1 ms early: lined up again.
        session->getUndoManager().beginNewTransaction ("Move");
        b->getClips().getFirst()->setStart (pos.getStart() + te::TimeDuration::fromSeconds (0.001), false, true);
        TrackAlign::setDelayMs (*b, -1.0f);
        report << "; B's clip 1 ms late, track -1 ms: " << db (rmsDb()) << " (" << TrackAlign::describeDelay (TrackAlign::getDelayMs (*b)) << ")" << juce::newLine;

        session->getUndoManager().undo();   // the -1 ms
        session->getUndoManager().undo();   // the clip move
        session->getUndoManager().undo();   // the +1 ms
        session->getUndoManager().undo();   // the flip
        report << "undone: flipped " << (TrackAlign::isInverted (*b) ? "yes" : "no") << ", delay " << TrackAlign::describeDelay (TrackAlign::getDelayMs (*b))
               << ", A + B " << db (rmsDb()) << "; A on its own: ";
        b->setMute (true);
        report << db (rmsDb()) << juce::newLine;
        juce::ignoreUnused (a);
        return true;
    }

    // Ableton Link (Batch 5).
    if (session != nullptr && action == "link")
    {
        report << LinkSync::test (*session);
        return true;
    }

    // Album assembly (Batch 5).
    if (action == "album")
    {
        report << AlbumAssembly::test (out.getParentDirectory().getChildFile ("album"));
        return true;
    }

    // DAWproject export (Batch 5).
    if (session != nullptr && action == "dawproject")
    {
        report << DawProject::test (*session, out.getParentDirectory().getChildFile ("dawproject"));
        return true;
    }

    // Projects from other DAWs: tempo maps, sends, bus outputs, automation; a DAWproject round trip.
    // The Inspector's fields, typed into (Start / End / Length in bars|beats and min:sec, fades, names, gain).
    // The overview strip: its whole-session range, and a click centring the view there.
    if (session != nullptr && action == "overview")
    {
        TimelineMetrics::TimelineView testView;
        SessionOverview strip (*session, testView);
        strip.getTimelineWidth = [] { return 1000; };
        strip.setSize (1400, SessionOverview::preferredHeight);
        const auto total = strip.totalSeconds();
        report << "session " << juce::String (session->getLength().inSeconds(), 2) << " s; overview spans " << juce::String (total, 2) << " s" << juce::newLine;

        for (auto f : { 0.0, 0.25, 0.5, 0.9 })
        {
            const auto centre = strip.testClickAt (f);
            report << "click at " << juce::String (f * 100.0, 0) << "%: view centred on " << juce::String (centre, 2) << " s (expected "
                   << juce::String (juce::jmax (f * total, 0.5 * 1000 / testView.pixelsPerSecond), 2) << "), scrolled to "
                   << juce::String (testView.scrollSeconds, 2) << " s" << juce::newLine;
        }

        // Magnetic snapping: near a clip edge (within 8 px at 40 px/s = 0.2 s) it lands there; farther, it doesn't.
        AtijEdit::State snapState;
        double pps = 40.0;
        snapState.pixelsPerSecond = &pps;
        snapState.mode = AtijEdit::Mode::slip;
        te::Clip* first = nullptr;

        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (first == nullptr && c->getPosition().getEnd().inSeconds() > 1.0)
                    first = c;

        if (first != nullptr)
        {
            const auto edge = first->getPosition().getEnd().inSeconds();
            report << "clip edge at " << juce::String (edge, 3) << " s; off: " << juce::String (snapState.maybeSnap (*session, edge + 0.1), 3);
            snapState.snapToEdges = true;
            report << "; on, 0.1 s away: " << juce::String (snapState.maybeSnap (*session, edge + 0.1), 3)
                   << "; on, 0.5 s away: " << juce::String (snapState.maybeSnap (*session, edge + 0.5), 3);
            pps = 400.0;   // zoomed in: 8 px is 0.02 s
            report << "; zoomed in, 0.1 s away: " << juce::String (snapState.maybeSnap (*session, edge + 0.1), 3) << juce::newLine;
        }
        else
        {
            report << "no clip ending after 1 s to snap to" << juce::newLine;
        }

        return true;
    }

    // The Mix window's strips: selection, I, automation mode, insert slots, the peak readout.
    // Stereo width and dual pan: what each mode does to a signal on the left only.
    if (session != nullptr && action == "stereo-pan")
    {
        report << StereoPan::runTest (*session);
        return true;
    }

    // The Master window's tools: overs, PLR, spectrum peak hold, a reference's average spectrum, the report.
    if (session != nullptr && action == "recording-options")
    {
        report << RecordingOptions::runTest (*session);
        return true;
    }

    if (session != nullptr && action == "plugin-browser")
    {
        report << PluginBrowser::runTest (*session);
        return true;
    }

    if (session != nullptr && action == "plugin-header")
    {
        report << PluginHosting::testPluginHeader (*session, out.getSiblingFile ("plugin-header.png"));
        return true;
    }

    // Options > Language (Language.h): each built-in language covers the menus
    // (all but names, numbers and what's made on the fly), English puts them back.
    if (session != nullptr && action == "languages")
    {
        bool ok = true;
        juce::StringArray texts;
        {
            MainMenuBar bar (*this);
            auto names = bar.getMenuBarNames();
            texts.addArray (names);

            for (int i = 0; i < names.size(); ++i)
                Language::collectTexts (bar.getMenuForIndex (i, names[i]), texts);
        }

        // Left as they are in every language: theme names, numbers, letters, the user's own files and scripts.
        auto ownNames = Language::available();

        for (auto& f : Scripting::getScripts())
            ownNames.add (f.getFileNameWithoutExtension());

        auto keepsItsName = [&ownNames] (const juce::String& t)
        {
            return t.containsOnly ("0123456789%. -bitABCDE") || t.contains ("   (in ") || t.startsWith ("Recording time left")
                   || Themes::find (t) != nullptr || ownNames.contains (t);
        };

        const auto languages = Language::available();
        report << "languages: " << languages.joinIntoString (", ") << juce::newLine;
        ok = ok && languages.contains (juce::String (juce::CharPointer_UTF8 ("Espa\xc3\xb1ol"))) && languages.contains ("Bahasa Indonesia");

        for (auto& language : languages)
        {
            if (language == "English")
                continue;

            Language::apply (language);
            int checked = 0, translated = 0;
            juce::StringArray missing;

            for (auto& t : texts)
            {
                if (keepsItsName (t))
                    continue;

                ++checked;

                if (Language::translate (t) != t || t == "Zoom" || t == "Tempo" || t == "Pan" || t == "Mix" || t == "Master" || t == "Video"
                     || t == "Shuffle" || t == "Slip" || t == "Spot" || t == "Scrub" || t == "I/O" || t == "No" || t == "OK" || t.startsWith ("Varispeed")
                     || t.contains ("Ableton Link") || t == "Scripts" || t == "Grid" || t == "Event" || t == "Transport" || t.startsWith ("Preset ")
                     || t == "Pre/Post-Roll" || t == "Jumbo" || t == "Bit Depth" || t == "32-bit float" || t == "Smart Controls" || t == "Pan Law"
                     || t == "Step Sequencer..." || t == "Tap Tempo" || t == "Channel Strip (Analog Obsession)..." || t == "Control Surface (Mackie Control / HUI)..."
                     || t == "1 Bar" || t == "Clip")
                    ++translated;
                else
                    missing.add (t);
            }

            const bool menuBar = Language::translate ("File") != "File" && Language::translate ("Interface Size (100%)").endsWith ("(100%)")
                                 && Language::translate ("Interface Size (100%)") != "Interface Size (100%)";
            report << language << ": " << translated << " of " << checked << " menu texts" << (menuBar ? "" : ", MENU BAR / DETAIL NOT TRANSLATED")
                   << (missing.isEmpty() ? juce::String() : "; not yet: " + missing.joinIntoString (" | ")) << juce::newLine;
            ok = ok && menuBar && missing.isEmpty();

            // Text drawn by the look and feel: a button reading "Close" looks exactly like one reading its translation.
            auto drawn = [] (const juce::String& text)
            {
                juce::TextButton button (text);
                button.setSize (160, 28);
                return button.createComponentSnapshot (button.getLocalBounds(), true, 1.0f);
            };

            const auto inLanguage = drawn ("Close");
            const auto translation = Language::display ("Close");
            const auto shownAs = Language::display ("Bypass this plugin (lit while bypassed)");
            Language::apply ("English");
            const auto reference = drawn (translation);
            Language::apply (language);

            bool same = translation != "Close" && shownAs != "Bypass this plugin (lit while bypassed)";

            for (int y = 0; same && y < reference.getHeight(); ++y)
                for (int x = 0; same && x < reference.getWidth(); ++x)
                    same = inLanguage.getPixelAt (x, y) == reference.getPixelAt (x, y);

            report << "  drawn: \"Close\" as \"" << translation << "\", a tooltip as \"" << shownAs << "\"" << (same ? "" : "  NOT AS DRAWN")
                   << juce::newLine;
            ok = ok && same;
        }

        Language::apply ("English");
        const bool english = Language::translate ("File") == "File" && Language::current() == "English";
        report << "back to English: " << (english ? "yes" : "NO") << juce::newLine;
        return ok && english;
    }

    // Help > Check for Updates (UpdateCheck.h): versions compared, a manifest read from a file:// address.
    if (action == "update-check")
    {
        bool ok = false;
        report << UpdateCheck::test (out.getParentDirectory(), ok);
        return ok;
    }

    // De-click and de-clip (dsp/AudioRepair.h, ClipRepair.h): clicks found and rebuilt, music and drums left alone, clipped peaks restored.
    if (action == "audio-repair")
    {
        bool ok = false;
        report << ClipRepair::test (ok);
        return ok;
    }

    // File > Export MIDI File (MidiFileExport.h): tempo map, time signatures, markers and notes, read back.
    if (session != nullptr && action == "midi-export")
    {
        bool ok = false;
        report << MidiFileExport::runTest (*session, out.getParentDirectory(), ok);
        return ok;
    }

    // Themes (Themes.h): every built-in one survives a theme file unchanged;
    // a theme of the user's is saved, found, applied (colours, elements and
    // layout) and deleted again.
    if (action == "themes")
    {
        bool ok = true;
        const auto before = Themes::currentName();

        for (auto& t : Themes::builtIns())
        {
            auto copy = Themes::fromValueTree (Themes::toValueTree (t));
            const bool same = Themes::toValueTree (copy).isEquivalentTo (Themes::toValueTree (t));
            report << t.name << ": " << (same ? "round trip ok" : "ROUND TRIP DIFFERS") << "\n";
            ok = ok && same;
        }

        Themes::Theme mine = *Themes::find ("Logic Pro");
        mine.file = juce::File();
        mine.name = Themes::uniqueName ("Regression Test Theme");
        mine.palette.toolSelected = 0xff12ab34;
        mine.elements.buttons = PT::ButtonLook::glossy;
        mine.elements.cornerRadius = 7.5f;
        mine.layout.transportAtBottom = true;
        mine.layout.mixerInsertsFirst = true;

        const bool saved = Themes::saveUserTheme (mine);
        const auto* found = Themes::find (mine.name);
        report << "saved: " << (saved ? "yes" : "NO") << ", file " << mine.file.getFileName()
               << ", found again: " << (found != nullptr && ! found->isBuiltIn() ? "yes" : "NO") << "\n";
        ok = ok && saved && found != nullptr && ! found->isBuiltIn();

        if (found != nullptr)
        {
            Themes::apply (*found);
            const bool applied = PT::toolSelected == juce::Colour (0xff12ab34) && PT::buttonLook == PT::ButtonLook::glossy
                                 && std::abs (PT::cornerRadius - 7.5f) < 0.01f && PT::transportAtBottom && PT::mixerInsertsFirst
                                 && PT::muteSoloFirst && PT::clipLook == PT::ClipLook::solid && PT::fontName == "Segoe UI";
            report << "applied (accent, glossy buttons, 7.5 px corners, transport at the bottom, inserts first, M S R I, solid clips, font): "
                   << (applied ? "yes" : "NO") << "\n";
            ok = ok && applied;
        }

        const bool deleted = Themes::deleteUserTheme (mine) && Themes::find (mine.name) == nullptr;
        report << "deleted: " << (deleted ? "yes" : "NO") << "\n";
        ok = ok && deleted;

        Themes::apply (before);
        return ok;
    }

    // The mastering chain's DSP on its own (dsp/MasterChain.h): flat when
    // neutral, the match EQ where it's asked, the true-peak ceiling held
    // when driven hard, every character clean (no NaNs, no overs).
    if (action == "master-chain")
    {
        using Chain = tonematic::dsp::MasterChain;
        constexpr double rate = 48000.0;
        bool ok = true;

        auto run = [] (Chain::Settings s, std::function<float (int)> source, int samples)
        {
            Chain chain;
            chain.prepare (rate);
            juce::AudioBuffer<float> audio (2, samples);

            for (int i = 0; i < samples; ++i)
                audio.setSample (0, i, source (i)), audio.setSample (1, i, source (i));

            for (int start = 0; start < samples; start += 512)
                chain.process (audio.getWritePointer (0, start), audio.getWritePointer (1, start), juce::jmin (512, samples - start), s);

            return audio;
        };

        auto sine = [] (double hz, float gain) { return [hz, gain] (int i) { return gain * (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / rate); }; };
        auto rmsDb = [] (const juce::AudioBuffer<float>& a, int from) { return juce::Decibels::gainToDecibels (a.getRMSLevel (0, from, a.getNumSamples() - from)); };
        const int n = (int) rate * 2, settle = (int) rate / 2;
        const float inDb = juce::Decibels::gainToDecibels (0.1f / std::sqrt (2.0f));

        report << "neutral (all bands sum back flat):";

        for (double hz : { 50.0, 200.0, 1000.0, 3000.0, 10000.0 })
        {
            const float diff = rmsDb (run ({}, sine (hz, 0.1f), n), settle) - inDb;
            report << "  " << juce::String (hz, 0) << " Hz " << juce::String (diff, 2) << " dB";
            ok = ok && std::abs (diff) < 0.25f;
        }

        Chain::Settings matched;
        matched.match[5] = 4.0f;
        const float boost = rmsDb (run (matched, sine (1000.0, 0.1f), n), settle) - inDb;
        report << "\nmatch EQ +4 dB at 1 kHz: " << juce::String (boost, 2) << " dB";
        ok = ok && std::abs (boost - 4.0f) < 0.3f;

        juce::Random random (7);
        auto noise = [&random] (int) { return (random.nextFloat() * 2.0f - 1.0f) * 0.25f; };

        for (int c = 0; c < 4; ++c)
        {
            Chain::Settings hot;
            hot.loudnessDb = 18.0f;
            hot.ceilingDb = -1.0f;
            hot.glue = 0.7f;
            hot.punch = 1.0f;
            hot.warmth = 1.0f;
            hot.excite = 1.0f;
            hot.widthPercent = 140.0f;
            hot.character = (Chain::Character) c;

            for (int b = 0; b < Chain::matchBands; ++b)
                hot.match[b] = (b % 2 == 0 ? 3.0f : -3.0f);

            auto out = run (hot, noise, n);
            float truePeak = -100.0f;
            LoudnessMeter::measureIntegrated (out, rate, &truePeak);
            bool finite = true;

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < out.getNumSamples(); ++i)
                    finite = finite && std::isfinite (out.getSample (ch, i));

            report << "\n" << Chain::characterNames[c] << ", driven 18 dB into a -1 dBTP ceiling: true peak "
                   << juce::String (truePeak, 2) << " dBTP" << (finite ? "" : ", NOT FINITE");
            ok = ok && finite && truePeak <= -0.8f;
        }

        report << "\n" << (ok ? "all as expected" : "FAILED");
        return ok;
    }

    if (session != nullptr && action == "mastering-live")
    {
        report << MasteringAssistant::runTest (*session);
        return report.contains ("changed with each sound: yes") && report.contains ("clearly audible") && report.contains ("Match Loudness: air");
    }

    if (session != nullptr && action == "master-tools")
    {
        MasterPanel panel (*session);
        report << panel.runTest();
        return true;
    }

    if (session != nullptr && action == "mix-strips")
    {
        MixPanel mixer (*session);
        report << mixer.runTest();
        return true;
    }

    if (session != nullptr && action == "inspector")
    {
        AtijEdit::State testState;
        Inspector inspector (*session, testState);
        inspector.setSize (Inspector::preferredWidth, 700);
        report << inspector.runTest();
        return true;
    }

    if (session != nullptr && action == "import-formats")
    {
        report << Import::test (*session, out.getParentDirectory().getChildFile ("import-formats"));
        return true;
    }

    // MIDI Sync In (Batch 5).
    if (session != nullptr && action == "sync-in")
    {
        report << SyncIn::test (*session);
        return true;
    }

    // Batch File Converter (Batch 5).
    if (session != nullptr && action == "batch-convert")
    {
        report << BatchConvert::test (out.getParentDirectory().getChildFile ("convert"));
        return true;
    }

    // Speech to text (Batch 4): TONEMATIC_SPEECH_FILE.
    if (session != nullptr && action == "speech")
    {
        report << SpeechToText::test (*session, juce::File (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_SPEECH_FILE", {})));
        return true;
    }

    // Key and chords from audio (Batch 4).
    if (session != nullptr && action == "analysis")
    {
        report << AudioAnalysis::test (*session, sessionFile.getParentDirectory().getChildFile ("Audio Files"));
        return true;
    }

    // Batch 3 of the feature audit: modulators, automation items, clip
    // aliases, arranger alternatives, versions, resampling a track's output.
    if (session != nullptr && action == "batch3")
    {
        auto byName = [&] (const juce::String& name) -> te::AudioTrack*
        {
            for (auto* t : te::getAudioTracks (*session))
                if (t->getName() == name)
                    return t;

            return nullptr;
        };

        auto* kick = byName ("Kick");
        auto* keys = byName ("Keys");
        auto* keysClip = keys != nullptr ? dynamic_cast<te::MidiClip*> (keys->getClips().getFirst()) : nullptr;

        if (kick == nullptr || keysClip == nullptr || kick->getVolumePlugin() == nullptr)
            return false;

        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (6.0, session->getLength().inSeconds())) };

        auto rmsDb = [&]
        {
            juce::BigInteger bits;
            bits.setRange (0, te::getAllTracks (*session).size(), true);
            auto f = out.getSiblingFile ("batch3.wav");
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
        };

        auto db = [] (float v) { return juce::String (v, 1) + " dB"; };

        // 1. Modulators: an LFO on the kick's fader, all the way down -- the kick gets quieter.
        for (auto* t : te::getAudioTracks (*session))
            t->setMute (t != kick);

        const auto plain = rmsDb();
        auto& volume = *kick->getVolumePlugin()->volParam;

        if (auto* lfo = Modulators::add (*kick, Modulators::Kind::lfo))
        {
            Modulators::assign (*lfo, volume, -1.0f);
            report << "modulator: " << Modulators::nameOf (*kick, *lfo) << " moves " << Modulators::targetsOf (*session, *lfo).size()
                   << " parameter(s) at " << juce::String (Modulators::amountOf (*lfo, volume) * 100.0f, 0) << " %; kick " << db (plain)
                   << " -> " << db (rmsDb());
            Modulators::remove (*kick, *lfo);
            report << "; removed: " << db (rmsDb()) << juce::newLine;
        }

        for (auto* t : te::getAudioTracks (*session))
            t->setMute (false);

        // 2. Automation items: shapes stamped over a lane, an item saved and reused.
        report << AutomationItems::test (*kick->getVolumePlugin()->panParam);

        // 3. Clip aliases: an edit to one shows in the other.
        {
            ClipAliases::Sync sync (*session);
            auto* alias = ClipAliases::duplicateAsAlias (*keysClip);
            auto* aliasMidi = dynamic_cast<te::MidiClip*> (alias);
            auto first = [] (te::MidiClip* c) { return c != nullptr && c->getSequence().getNumNotes() > 0 ? c->getSequence().getNotes()[0]->getNoteNumber() : -1; };

            if (aliasMidi != nullptr)
            {
                const int before = first (aliasMidi);
                session->getUndoManager().beginNewTransaction ("Edit note");
                keysClip->getSequence().getNotes()[0]->setNoteNumber (before + 5, &session->getUndoManager());
                sync.syncNow();
                const int after = first (aliasMidi);
                report << "aliases: " << ClipAliases::countInGroup (*keysClip) << " in the group; the original's first note " << before << " -> "
                       << first (keysClip) << ", the alias's " << before << " -> " << after;
                ClipAliases::makeIndependent (*aliasMidi);
                keysClip->getSequence().getNotes()[0]->setNoteNumber (before, &session->getUndoManager());
                sync.syncNow();
                report << "; made independent, original back to " << first (keysClip) << ", alias stays " << first (aliasMidi)
                       << " (group " << ClipAliases::countInGroup (*aliasMidi) << ")" << juce::newLine;
            }
            else
            {
                report << "aliases: couldn't duplicate" << juce::newLine;
            }
        }

        // 4. Arranger alternatives: keep the section's music aside, change it, swap back.
        {
            const te::TimeRange sectionRange { keysClip->getPosition().getStart(), keysClip->getPosition().getEnd() };
            const auto id = Arranger::addSection (*session, sectionRange, "Verse");
            auto countIn = [&]
            {
                int n = 0;

                for (auto* t : te::getAudioTracks (*session))
                    for (auto* c : t->getClips())
                        n += c->getPosition().time.overlaps (sectionRange) ? 1 : 0;

                return n;
            };

            const int clips = countIn();
            Arranger::saveAlternative (*session, id, "Verse A");
            const auto names = Arranger::alternativesOf (*session, id);
            keysClip->removeFromParent();
            const int changed = countIn();
            Arranger::swapInAlternative (*session, id, 0);
            report << "alternatives: " << names.joinIntoString (", ") << "; clips in the section " << clips << ", after removing Keys' " << changed
                   << ", swapped back " << countIn() << "; alternatives now " << Arranger::alternativesOf (*session, id).joinIntoString (", ") << juce::newLine;
        }

        // 5. Versions: saved beside the session, listed.
        {
            juce::File written;
            const bool ok = SessionVersions::save (*session, sessionFile, "rough mix", &written);
            report << "versions: saved " << (ok ? written.getFileName() : juce::String ("nothing")) << "; listed " << SessionVersions::list (sessionFile).size() << juce::newLine;
        }

        // 6. Resampling: a new track records the kick's output.
        {
            auto t = session->insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (*session).getLast()), nullptr);
            t->setName ("Kick Print");
            const auto error = TrackInputs::setInput (*t, &kick->getWaveInputDevice());
            auto* in = TrackInputs::getInput (*t);
            report << "resample: Kick Print's input " << (in != nullptr ? in->getName() : juce::String ("none"))
                   << (error.isNotEmpty() ? " (" + error + ")" : juce::String()) << juce::newLine;
        }

        return true;
    }

    // Batch 2 of the feature audit: song key, transpose, chord tools, note
    // chance, articulations, MIDI transform, microtuning, score editing.
    if (session != nullptr && action == "batch2")
    {
        auto byName = [&] (const juce::String& name) -> te::AudioTrack*
        {
            for (auto* t : te::getAudioTracks (*session))
                if (t->getName() == name)
                    return t;

            return nullptr;
        };

        auto* keys = byName ("Keys");
        auto* keysClip = keys != nullptr ? dynamic_cast<te::MidiClip*> (keys->getClips().getFirst()) : nullptr;

        if (keysClip == nullptr)
            return false;

        // 1. Song key: detected from the Keys part, snapping, the chords on its degrees.
        const auto detected = SongKey::detect (*session);
        SongKey::set (*session, { 0, 0 });
        const auto key = SongKey::get (*session);
        report << "key: detected " << detected.getName() << "; set " << key.getName() << ", C# snaps to " << key.snap (61)
               << ", ii7 " << ChordTools::chordFor (62, 1, key, 0, 0).size() << " notes; D dorian contains B: " << (SongKey::Key { 2, 4 }.contains (71) ? "yes" : "no")
               << ", F: " << (SongKey::Key { 2, 4 }.contains (65) ? "yes" : "no") << juce::newLine;

        // 2. Transpose Song +2: MIDI moves (not the drum track's), chords and key follow.
        auto firstPitch = [] (te::MidiClip* c) { return c != nullptr && c->getSequence().getNumNotes() > 0 ? c->getSequence().getNotes()[0]->getNoteNumber() : -1; };
        te::MidiClip* drumClip = nullptr;

        for (auto* t : te::getAudioTracks (*session))
            if (SongTranspose::isDrumTrack (*t))
                for (auto* c : t->getClips())
                    if (auto* mc = dynamic_cast<te::MidiClip*> (c))
                        drumClip = mc;

        ChordTrack::setChord (*session, { 0.0, 9, "m" });
        const int keysBefore = firstPitch (keysClip), drumsBefore = firstPitch (drumClip);
        SongTranspose::Options o;
        const auto moved = SongTranspose::transpose (*session, 2, o);
        report << "transpose +2: " << moved.notes << " notes, " << moved.chords << " chord(s); keys' first note " << keysBefore << " -> " << firstPitch (keysClip)
               << ", drums " << drumsBefore << " -> " << firstPitch (drumClip) << " (" << (drumClip != nullptr ? "a drum track" : "no drum track in the test session")
               << "); chord now " << ChordTrack::getChords (*session)[0].getName() << ", key now " << SongKey::get (*session).getName() << juce::newLine;
        session->getUndoManager().undo();
        report << "  undone: keys' first note " << firstPitch (keysClip) << ", key " << SongKey::get (*session).getName() << juce::newLine;

        // 3. Chord tools: names and voicings; the trigger plugin on a note, strummed.
        report << ChordTools::test();

        if (auto plugin = session->getPluginCache().createNewPlugin (ChordTools::TriggerPlugin::xmlTypeName, {}))
            if (auto* trigger = dynamic_cast<ChordTools::TriggerPlugin*> (plugin.get()))
            {
                trigger->initialise ({ te::TimePosition(), 48000.0, 512 });
                trigger->keyRoot = 0;
                trigger->keyScale = 0;
                trigger->strum->setParameter (20.0f, juce::dontSendNotification);
                te::MidiMessageArray midi;
                midi.addMidiMessage (juce::MidiMessage::noteOn (1, 67, (juce::uint8) 100), 0.0, {});
                trigger->process (midi, 0.1);
                juce::StringArray out;

                for (auto& m : midi)
                    out.add (juce::String (m.getNoteNumber()) + "@" + juce::String (m.getTimeStamp() * 1000.0, 0) + "ms");

                te::MidiMessageArray off;
                off.addMidiMessage (juce::MidiMessage::noteOff (1, 67), 0.0, {});
                trigger->process (off, 0.1);
                report << "trigger (in C, strum 20 ms): G in -> " << out.joinIntoString (" ") << "; note-off -> " << off.size() << " note-offs" << juce::newLine;
            }

        // 4. Note chance and articulation in the playback sequence; the chance player over 200 passes.
        {
            auto& seq = keysClip->getSequence();
            auto* um = &session->getUndoManager();
            auto* first = seq.getNotes()[0];
            NoteExtras::setChance (*first, 0.5f, um);
            NoteExtras::setArticulations (*keys, NoteExtras::preset ("Strings (keyswitches C0 up)"));
            NoteExtras::setArticulation (*seq.getNotes()[1], 2, um);   // Staccato -> keyswitch 26
            NoteExtras::ensureChancePlayer (*keys);
            auto playback = seq.exportToPlaybackMidiSequence (*keysClip, te::MidiList::TimeBase::beats, false);
            int marks = 0, switches = 0;

            for (int i = 0; i < playback.getNumEvents(); ++i)
            {
                const auto& m = playback.getEventPointer (i)->message;
                marks += m.isController() && m.getControllerNumber() == NoteExtras::chanceController ? 1 : 0;
                switches += m.isNoteOn() && m.getNoteNumber() == 26 ? 1 : 0;
            }

            bool hidden = PluginHosting::getInserts (*keys).size() == PluginHosting::getInserts (*keys).size();
            int players = 0;

            for (auto* p : keys->pluginList)
                players += NoteExtras::isHiddenPlugin (p) ? 1 : 0;

            for (auto* p : PluginHosting::getInserts (*keys))
                hidden = hidden && ! NoteExtras::isHiddenPlugin (p);

            report << "chance/articulation: the playback has " << marks << " chance mark(s), " << switches << " Staccato keyswitch(es); chance players on Keys "
                   << players << " (hidden from the inserts: " << (hidden ? "yes" : "no") << ")";

            if (auto plugin = session->getPluginCache().createNewPlugin (NoteExtras::ChancePlugin::xmlTypeName, {}))
                if (auto* chance = dynamic_cast<NoteExtras::ChancePlugin*> (plugin.get()))
                {
                    chance->initialise ({ te::TimePosition(), 48000.0, 512 });
                    int played = 0, offs = 0, leaked = 0;

                    for (int pass = 0; pass < 200; ++pass)
                    {
                        te::MidiMessageArray midi;
                        midi.addMidiMessage (juce::MidiMessage::controllerEvent (1, NoteExtras::chanceController, 64), 0.0, {});
                        midi.addMidiMessage (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0.0, {});
                        midi.addMidiMessage (juce::MidiMessage::noteOff (1, 60), 0.05, {});
                        chance->process (midi);

                        for (auto& m : midi)
                        {
                            played += m.isNoteOn() ? 1 : 0;
                            offs += m.isNoteOff() ? 1 : 0;
                            leaked += m.isController() ? 1 : 0;
                        }
                    }

                    report << "; a 50% note over 200 passes: played " << played << ", note-offs " << offs << ", marks left in " << leaked;
                }

            report << juce::newLine;
        }

        // 5. MIDI transform on a made-up drum part (in a new clip on Keys' track).
        if (auto newClip = keys->insertMIDIClip ({ te::TimePosition::fromSeconds (60.0), te::TimePosition::fromSeconds (64.0) }, nullptr))
            report << MidiTransform::test (*newClip);

        // 6. Microtuning.
        report << Microtuning::test();

        if (auto plugin = session->getPluginCache().createNewPlugin (Microtuning::Plugin::xmlTypeName, {}))
            if (auto* tuner = dynamic_cast<Microtuning::Plugin*> (plugin.get()))
            {
                tuner->setScale (Microtuning::preset (1));   // just intonation, root C (60)
                tuner->initialise ({ te::TimePosition(), 48000.0, 512 });
                te::MidiMessageArray midi;

                for (int note : { 60, 64, 67 })
                    midi.addMidiMessage (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0.0, {});

                tuner->process (midi);
                juce::StringArray out;

                for (auto& m : midi)
                    if (m.isPitchWheel())
                        out.add ("ch" + juce::String (m.getChannel()) + " bend " + juce::String (m.getPitchWheelValue() - 8192));
                    else if (m.isNoteOn())
                        out.add ("ch" + juce::String (m.getChannel()) + " note " + juce::String (m.getNoteNumber()));

                report << "microtuner (just, +/-48 bend): C E G -> " << out.joinIntoString (", ") << juce::newLine;
            }

        // 7. Score editing (on the made-up clip).
        if (auto scoreClip = keys->insertMIDIClip ({ te::TimePosition::fromSeconds (70.0), te::TimePosition::fromSeconds (74.0) }, nullptr))
            report << ScoreView::testEditing (*scoreClip);

        return true;
    }

    // Batch 1 of the feature audit: clip processing, MP3 / AAC, timecode,
    // zero crossings, pinned tracks and spacers, renaming clips and files.
    if (session != nullptr && action == "batch1")
    {
        const double rate = 48000.0;
        auto folder = sessionFile.getParentDirectory().getChildFile ("Audio Files");
        folder.createDirectory();

        auto writeTone = [&] (const juce::String& name, double seconds, double hz, bool decay)
        {
            juce::AudioBuffer<float> b (1, (int) (seconds * rate));

            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (0, i, (float) (0.25 * std::sin (juce::MathConstants<double>::twoPi * hz * i / rate) * (decay ? std::exp (-3.0 * i / rate) : 1.0)));

            auto f = folder.getChildFile (name + ".wav");
            f.deleteFile();
            std::unique_ptr<juce::OutputStream> stream (f.createOutputStream().release());

            if (auto w = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)))
                w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());

            return f;
        };

        auto newTrack = [&] (const juce::String& name, const juce::File& f, double start)
        {
            auto t = session->insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (*session).getLast()), nullptr);
            t->setName (name);
            t->insertWaveClip (name, f, { { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (start + te::AudioFile (session->engine, f).getLength()) } }, false);
            return t.get();
        };

        // Renders one track alone, mono-ish (left channel).
        auto renderTrack = [&] (te::AudioTrack& track, te::TimeRange range)
        {
            juce::BigInteger bits;
            bits.setBit (te::getAllTracks (*session).indexOf (&track));
            auto f = out.getSiblingFile ("batch1_render.wav");
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
            juce::AudioBuffer<float> b (2, r != nullptr ? (int) r->lengthInSamples : 0);

            if (r != nullptr)
                r->read (&b, 0, b.getNumSamples(), 0, true, true);

            return b;
        };

        juce::ignoreUnused (renderTrack);

        auto frequency = [] (const juce::AudioBuffer<float>& b, int from, int to, double sr)
        {
            int crossings = 0;

            for (int i = from + 1; i < to; ++i)
                if ((b.getSample (0, i - 1) <= 0.0f) != (b.getSample (0, i) <= 0.0f))
                    ++crossings;

            return crossings / 2.0 / ((to - from) / sr);
        };

        for (auto* t : te::getAudioTracks (*session))
            t->setMute (true);

        // 1. Normalize and clip gain (reverse, transpose and stretch: --batch clip-process).
        {
            auto* t = newTrack ("Decay", writeTone ("decay", 2.0, 220.0, true), 0.0);
            auto* clip = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst());
            const auto peak = ClipProcess::peakDb (*clip);
            ClipProcess::normalize (*clip, -0.1f);
            report << "normalize: peak " << juce::String (peak, 2) << " dB, gain now " << juce::String (clip->getGainDB(), 2) << " dB -> peak "
                   << juce::String (peak + clip->getGainDB(), 2) << " dB";
            ClipProcess::setGainDb (*clip, -6.0f);
            report << "; clip gain set to " << juce::String (clip->getGainDB(), 1) << " dB" << juce::newLine;
        }

        // 2. Zero crossings: a split asked for at a peak of a 440 Hz sine lands on a crossing.
        {
            auto* t = newTrack ("Tone", writeTone ("tone440", 2.0, 440.0, false), 4.0);
            auto* clip = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst());
            const auto asked = te::TimePosition::fromSeconds (4.0 + 0.5 + 0.25 / 440.0);
            const auto snapped = ClipProcess::nearestZeroCrossing (*clip, asked);
            auto value = [&] (te::TimePosition at)
            {
                return 0.25 * std::sin (juce::MathConstants<double>::twoPi * 440.0 * (at - clip->getPosition().getStart()).inSeconds());
            };
            report << "zero crossing: asked at a sample of " << juce::String (value (asked), 3) << ", snapped " << juce::String ((snapped - asked).inSeconds() * 1000.0, 3)
                   << " ms to " << juce::String (value (snapped), 4) << juce::newLine;
        }

        // 3. MP3 and AAC: the mix of the first 4 s.
        for (auto* t : te::getAudioTracks (*session))
            t->setMute (t->getName() != "Decay");

        for (auto* format : { "MP3", "AAC" })
        {
            Export::Settings s;
            s.format = format;
            s.folder = out.getSiblingFile ("batch1 export");
            s.name = "mix";
            juce::StringArray notes;
            auto files = Export::renderRange (*session, s, { te::TimePosition(), te::TimePosition::fromSeconds (4.0) }, &notes);
            juce::MemoryBlock head;

            if (! files.isEmpty())
                files[0].loadFileAsData (head);

            const auto bytes = (const unsigned char*) head.getData();
            const bool mp3Header = head.getSize() > 3 && ((bytes[0] == 'I' && bytes[1] == 'D' && bytes[2] == '3') || (bytes[0] == 0xff && (bytes[1] & 0xe0) == 0xe0));
            const bool mp4Header = head.getSize() > 12 && juce::String::fromUTF8 ((const char*) bytes + 4, 4) == "ftyp";
            report << format << ": " << (files.isEmpty() ? "NOT written " + notes.joinIntoString ("; ") : files[0].getFileName() + ", " + juce::File::descriptionOfSizeInBytes ((juce::int64) head.getSize())
                       + (std::strcmp (format, "MP3") == 0 ? (mp3Header ? ", MP3 frames" : ", NOT an MP3") : (mp4Header ? ", an MP4 (ftyp)" : ", NOT an MP4"))) << juce::newLine;
        }

        // 4. Timecode.
        session->state.setProperty (Timecode::rateProperty, 2, nullptr);   // 25
        report << "timecode 25 fps from 01:00:00:00: 0 s " << Timecode::format (*session, te::TimePosition()) << ", 1.5 s "
               << Timecode::format (*session, te::TimePosition::fromSeconds (1.5));
        session->state.setProperty (Timecode::rateProperty, 3, nullptr);   // 29.97 DF
        session->state.setProperty (Timecode::startProperty, "00:00:00:00", nullptr);
        report << "; 29.97 DF: frame 1799 " << Timecode::format (*session, te::TimePosition::fromSeconds (1799.0 * 1001.0 / 30000.0))
               << ", frame 1800 " << Timecode::format (*session, te::TimePosition::fromSeconds (1800.0 * 1001.0 / 30000.0))
               << ", frame 17982 (10 min) " << Timecode::format (*session, te::TimePosition::fromSeconds (17982.0 * 1001.0 / 30000.0)) << juce::newLine;

        // 5. Pinned tracks and spacers in the track list.
        {
            auto tracks = te::getAudioTracks (*session);
            auto* first = tracks.getFirst();
            auto* last = tracks.getLast();
            last->state.setProperty (TimelineMetrics::pinnedProperty, true, nullptr);
            first->state.setProperty (TimelineMetrics::spacerProperty, true, nullptr);
            TrackListPanel panel (*session, timelineView, editState);
            panel.setSize (1400, 500);
            panel.scrollToY (100000);
            const auto pinned = panel.rowBoundsOf (*last);
            const auto second = panel.rowBoundsOf (*tracks[1]);
            panel.scrollToY (0);
            const auto firstRow = panel.rowBoundsOf (*first), secondTop = panel.rowBoundsOf (*tracks[1]);
            report << "pin: scrolled to the bottom, the pinned " << last->getName() << " row is at y " << pinned.getY() << " (the 2nd track at y " << second.getY()
                   << "); spacer: track 2 starts " << (secondTop.getY() - firstRow.getBottom()) << " px after track 1 ends" << juce::newLine;
            last->state.removeProperty (TimelineMetrics::pinnedProperty, nullptr);
            first->state.removeProperty (TimelineMetrics::spacerProperty, nullptr);
        }

        // 6. Renaming clips and files.
        {
            auto* t = te::getAudioTracks (*session).getFirst();
            juce::Array<te::Clip*> clips;

            for (auto* c : t->getClips())
                clips.add (c);

            const auto before = dynamic_cast<te::AudioClipBase*> (clips.getFirst())->getSourceFileReference().getFile();
            auto r = ClipRename::rename (clips, "Kick Take #", 1, {}, {}, true, sessionFile);
            const auto after = dynamic_cast<te::AudioClipBase*> (clips.getFirst())->getSourceFileReference().getFile();
            report << "rename: " << r.clips << " clip(s), " << r.files << " file(s): \"" << clips.getFirst()->getName() << "\" plays \"" << after.getFileName()
                   << "\" (exists " << (after.existsAsFile() ? "yes" : "no") << ", old " << before.getFileName() << " gone " << (before.existsAsFile() ? "no" : "yes") << ")";
            session->getUndoManager().undo();
            report << "; name undone: \"" << clips.getFirst()->getName() << "\", still plays \"" << dynamic_cast<te::AudioClipBase*> (clips.getFirst())->getSourceFileReference().getFile().getFileName()
                   << "\"" << juce::newLine;
        }

        return true;
    }

    // Align tools: phase, guide and quantize-together on made-up recordings.
    if (session != nullptr && action == "align")
    {
        report << AlignTools::test (*session, out.getSiblingFile ("align audio"));
        return true;
    }

    // Noise reduction: a tone in hiss, the hiss taken down and the tone kept.
    if (session != nullptr && action == "noise-reduction")
    {
        report << NoiseReduction::test();

        // On a real clip: the Pad's, learnt automatically; a new file, then undone.
        for (auto* t : te::getAudioTracks (*session))
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst()); ac != nullptr && t->getName() == "Pad")
            {
                const auto before = ac->getSourceFileReference().getFile();
                const auto error = NoiseReduction::apply (*ac, std::nullopt, {});
                const auto after = ac->getSourceFileReference().getFile();
                report << "Pad clip: " << (error.isEmpty() ? "ok" : error) << ", now plays \"" << after.getFileName() << "\" (exists: "
                       << (after.existsAsFile() ? "yes" : "no") << "), named \"" << ac->getName() << "\"";
                session->getUndoManager().undo();
                report << "; undone: plays \"" << ac->getSourceFileReference().getFile().getFileName() << "\" ("
                       << (ac->getSourceFileReference().getFile() == before ? "the original" : "NOT the original") << ")" << juce::newLine;
            }

        return true;
    }

    // MIDI sync out: clock and timecode switched on and back off on each output.
    if (session != nullptr && action == "midi-sync")
    {
        report << MidiSync::test (engine);
        return true;
    }

    // Cue mixes: pre-fader sends that keep playing with the main faders down.
    if (session != nullptr && action == "cue-mix")
    {
        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (6.0, session->getLength().inSeconds())) };

        report << CueMixes::test (*session, [&]
        {
            juce::BigInteger bits;
            bits.setRange (0, te::getAllTracks (*session).size(), true);
            auto f = out.getSiblingFile ("cue.wav");
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
        });
        return true;
    }

    // Arranger: sections added, one duplicated, moved and deleted -- the music and chords follow.
    if (session != nullptr && action == "arranger")
    {
        report << Arranger::test (*session);
        return true;
    }

    // Clean Up Session: an unused take found; used files and another session's kept.
    if (session != nullptr && action == "clean-up")
    {
        report << SessionCleanup::test (*session, sessionFile);
        return true;
    }

    // Monitor controls: each on a test block; a bounce with them on is untouched.
    if (session != nullptr && action == "monitor")
    {
        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (6.0, session->getLength().inSeconds())) };

        report << MonitorSection::test (*session, [&]
        {
            juce::BigInteger bits;
            bits.setRange (0, te::getAllTracks (*session).size(), true);
            auto f = out.getSiblingFile ("monitor.wav");
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (1, 0, b.getNumSamples()), -150.0f);   // (the right side)
        });
        return true;
    }

    // AAF: the session out and back; an AAF from pyaaf2 (TONEMATIC_AAF_IMPORT) in.
    if (session != nullptr && action == "aaf")
    {
        report << Aaf::test (*session, out.getParentDirectory().getChildFile ("aaf"));
        return true;
    }

    // DDP: written and compared with cue2ddp's files (TONEMATIC_DDP_REFERENCE: tools/ddp-reference).
    if (action == "ddp")
    {
        report << Ddp::test (juce::File (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_DDP_REFERENCE", {})), out.getParentDirectory().getChildFile ("ddp"));
        return true;
    }

    // Ambisonics: encoding, decoding.
    if (action == "ambisonics")
    {
        report << Ambisonics::test();
        return true;
    }

    // Vocal synth: a melody sung from lyrics.
    if (session != nullptr && action == "vocal-synth")
    {
        report << VocalSynth::test (*session);
        return true;
    }

    // The Assistant's tools, offline.
    if (session != nullptr && action == "assistant")
    {
        auto host = assistantHost();
        host.getEdit = [&] { return session.get(); };
        auto base = host.scriptContext;
        host.scriptContext = [&, base] { auto c = base(); c.edit = session.get(); return c; };
        report << Assistant::test (host);
        return true;
    }

    // MIDI generators.
    if (session != nullptr && action == "generators")
    {
        report << MidiGenerators::test (*session);
        return true;
    }

    // Print Master Output: a take of what's heard, while the mix renders.
    if (session != nullptr && action == "master-print")
    {
        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (juce::jmin (6.0, session->getLength().inSeconds())) };

        report << MasterPrint::test (*session, sessionFile.getParentDirectory().getChildFile ("Audio Files"), [&] (const juce::File& f)
        {
            juce::BigInteger bits;
            bits.setRange (0, te::getAllTracks (*session).size(), true);
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return -999.0f;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
        });
        return true;
    }

    // Pie menu: slices aimed at, a tool chosen, a slice customised, the ring drawn.
    if (session != nullptr && action == "pie-menu")
    {
        const auto tool = editState.tool;
        const auto smart = editState.smartTool;
        report << PieMenu::test (actions, getSettings(), [this] (const juce::String& id) { return isActionActive (id); }, out.withFileExtension ("png"));
        editState.tool = tool;
        editState.smartTool = smart;
        return true;
    }

    // Routing matrix: outputs and sends clicked, loops refused, the window drawn.
    if (session != nullptr && action == "routing-matrix")
    {
        report << RoutingMatrix::test (*session, out.withFileExtension ("png"));
        return true;
    }

    // MPE: a performance recorded, played back as MPE, drawn into.
    if (session != nullptr && action == "mpe")
    {
        report << NoteExpression::test (*session);

        for (auto* t : te::getAudioTracks (*session))
            if (t->getName() == "MPE")
                if (auto* mc = dynamic_cast<te::MidiClip*> (t->getClips().getFirst()))
                    report << MidiEditor::testMpeLook (*mc, out.withFileExtension ("png"));

        return true;
    }

    // Video export: on a picture, then on that video placed 2 s in; both decoded back.
    if (session != nullptr && action == "video-export")
    {
        report << VideoExport::test (*session, out.getSiblingFile ("video-export"));
        return true;
    }

    // CLAP hosting: TONEMATIC_CLAP_TEST_FILE (default: every .clap in the standard folders).
    if (action == "clap")
    {
        juce::Array<juce::File> files;

        if (auto f = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_CLAP_TEST_FILE", {}); f.isNotEmpty())
            files.add (juce::File (f));
        else
        {
            const auto paths = ClapPluginFormat().getDefaultLocationsToSearch();

            for (int i = 0; i < paths.getNumPaths(); ++i)
                for (const auto& entry : juce::RangedDirectoryIterator (paths[i], true, "*.clap"))
                    files.add (entry.getFile());
        }

        for (auto& f : files)
            report << ClapPluginFormat::test (f);

        report << (files.isEmpty() ? "no CLAP plugins installed" : "") << juce::newLine;
        return ! files.isEmpty();
    }

    // HUI: a surface's faders, V-pots and buttons, and what goes back to it.
    if (session != nullptr && action == "hui")
    {
        // (Here the test's session stands in for the open one.)
        auto* ui = dynamic_cast<AtijUIBehaviour*> (&engine.getUIBehaviour());
        auto focused = ui != nullptr ? ui->focusedEdit : nullptr;

        if (ui != nullptr)
            ui->focusedEdit = [s = session.get()] { return s; };

        report << HuiControlSurface::test (engine, *session);

        if (ui != nullptr)
            ui->focusedEdit = focused;

        return true;
    }

    // Pre-fader metering: where the first track's meter sits, off and on.
    if (session != nullptr && action == "prefader")
    {
        auto* t = TrackStacks::getMixerTracks (*session).getFirst();
        auto order = [t]
        {
            juce::StringArray names;

            for (auto* p : t->pluginList)
                names.add (p->getPluginType());

            return names.joinIntoString (" > ");
        };

        report << "Post-fader: " << order() << juce::newLine;
        PreFaderMetering::set (*session, true);
        report << "Pre-fader:  " << order() << juce::newLine;
        PreFaderMetering::set (*session, false);
        report << "Back:       " << order() << juce::newLine;
        return true;
    }

    // Clip gain line: the Kick at 0 dB for its first second, -12 dB after;
    // hit peaks either side, against a render without the line.
    if (session != nullptr && action == "gainline")
    {
        auto all = te::getAllTracks (*session);

        for (int i = 0; i < all.size(); ++i)
            if (auto* at = dynamic_cast<te::AudioTrack*> (all[i]))
                for (auto* c : at->getClips())
                    if (auto* ac = dynamic_cast<te::WaveAudioClip*> (c))
                    {
                        juce::BigInteger bits;
                        bits.setBit (i);
                        const auto range = ac->getEditTimeRange();
                        const auto start = range.getStart().inSeconds();
                        auto plain = out.getSiblingFile ("gain_plain.wav"), lined = out.getSiblingFile ("gain_line.wav");
                        Export::renderMix (*session, plain, range, bits);

                        ClipGainLine::addPoint (*ac, start + 1.0, 0.0f);
                        ClipGainLine::addPoint (*ac, start + 1.01, -12.0f);
                        Export::renderMix (*session, lined, range, bits);

                        auto peaks = [] (const juce::File& f)
                        {
                            juce::AudioFormatManager fm;
                            fm.registerBasicFormats();
                            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
                            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
                            r->read (&b, 0, b.getNumSamples(), 0, true, true);
                            const int sr = (int) r->sampleRate;
                            return std::pair { juce::Decibels::gainToDecibels (b.getMagnitude (0, sr)),
                                               juce::Decibels::gainToDecibels (b.getMagnitude (sr + sr / 10, sr)) };
                        };

                        ClipGainLine::addPoint (*ac, start + 3.0, -12.0f);
                        ClipGainLine::addPoint (*ac, start + 5.0, 6.0f);
                        te::EditFileOperations (*session).writeToFile (sessionFile.getSiblingFile ("GainLine.tracktionedit"), false);

                        auto [a1, a2] = peaks (plain);
                        auto [b1, b2] = peaks (lined);
                        report << "First second: " << juce::String (a1, 2) << " -> " << juce::String (b1, 2) << " dB" << juce::newLine
                               << "After it:     " << juce::String (a2, 2) << " -> " << juce::String (b2, 2) << " dB (" << juce::String (b2 - a2, 2) << ")" << juce::newLine;
                        return true;
                    }

        return false;
    }

    // Relink: a copy of the session in a folder of its own (no audio there),
    // its missing files found again in the original's Audio Files.
    if (session != nullptr && action == "relink")
    {
        auto folder = out.getSiblingFile ("Relink Test");
        folder.deleteRecursively();
        folder.createDirectory();
        auto moved = folder.getChildFile (sessionFile.getFileName());
        sessionFile.copyFileTo (moved);

        if (auto copy = te::loadEditFromFile (engine, moved))
        {
            report << "Missing before: " << SessionFiles::findMissing (*copy).size() << juce::newLine;
            report << "Relinked: " << SessionFiles::relink (*copy, moved, sessionFile.getParentDirectory().getChildFile ("Audio Files")) << juce::newLine;
            report << "Missing after: " << SessionFiles::findMissing (*copy).size() << juce::newLine;
            copy->getUndoManager().undo();
            report << "After undo: " << SessionFiles::findMissing (*copy).size() << " missing" << juce::newLine;
        }

        return true;
    }

    // Save Copy In: the session (with a warped clip and a stored playlist) and
    // its audio into a new folder; the copy opened from there, every file it
    // uses inside that folder.
    if (session != nullptr && action == "save-copy-in")
    {
        auto folder = out.getSiblingFile ("Copy Test");
        folder.deleteRecursively();
        auto dest = folder.getChildFile ("Copied.tracktionedit");
        report << (SessionFiles::saveCopyIn (*session, sessionFile, dest).isEmpty() ? "Saved" : "FAILED") << juce::newLine;

        if (auto copy = te::loadEditFromFile (engine, dest))
        {
            int inside = 0, outside = 0, missing = 0;

            std::function<void (const juce::ValueTree&)> walk = [&] (const juce::ValueTree& v)
            {
                for (auto prop : { te::IDs::source, juce::Identifier ("original") })
                    if (v.hasProperty (prop))
                    {
                        auto f = te::SourceFileReference (*copy, const_cast<juce::ValueTree&> (v), prop).getFile();
                        (! f.existsAsFile() ? missing : f.isAChildOf (folder) ? inside : outside)++;
                    }

                for (auto c : v)
                    walk (c);
            };

            walk (copy->state);
            report << "Files the copy uses: " << inside << " inside its folder, " << outside << " outside, " << missing << " missing" << juce::newLine;
            report << "Copy's folder holds " << folder.getChildFile ("Audio Files").findChildFiles (juce::File::findFiles, true).size() << " files" << juce::newLine;
        }

        return true;
    }

    // Playlists on the first track: duplicate, delete a clip in the copy,
    // switch back and forth, undo, save and reload.
    if (session != nullptr && action == "playlists")
    {
        auto* track = te::getAudioTracks (*session)[0];
        auto& um = session->getUndoManager();
        auto state = [&] (const juce::String& step)
        {
            report << step << ": playing \"" << Playlists::getCurrentName (*track) << "\" with " << track->getClips().size()
                   << " clips; playlists " << Playlists::getNames (*track).joinIntoString (", ") << juce::newLine;
        };

        state ("Start");
        um.beginNewTransaction ("dup");
        Playlists::createNew (*track, true);
        state ("Duplicated");
        um.beginNewTransaction ("del");
        track->getClips().getFirst()->removeFromParent();
        state ("Deleted a clip in the copy");
        um.beginNewTransaction ("switch");
        Playlists::switchTo (*track, Playlists::getNames (*track)[0]);
        state ("Switched to the first");
        um.beginNewTransaction ("switch back");
        Playlists::switchTo (*track, Playlists::getNames (*track)[1]);
        state ("Switched back");
        um.undo();
        state ("Undo");

        auto saved = out.getSiblingFile ("Playlists.tracktionedit");
        te::EditFileOperations (*session).writeToFile (saved, false);

        if (auto reloaded = te::loadEditFromFile (engine, saved))
        {
            auto* t = te::getAudioTracks (*reloaded)[0];
            report << "Reloaded: playing \"" << Playlists::getCurrentName (*t) << "\" with " << t->getClips().size() << " clips; playlists "
                   << Playlists::getNames (*t).joinIntoString (", ") << juce::newLine;
        }

        return true;
    }

    // Smart Tempo: a click speeding up from 100 to 130 BPM over 32 beats
    // (accents on the downbeats), first hit 2 s in; after the tempo map, how
    // far each click is from a whole beat.
    if (session != nullptr && action == "smart-tempo")
    {
        const double rate = 44100.0;
        std::vector<double> clicks;
        double t = 0.0;

        for (int i = 0; i < 32; ++i)
        {
            clicks.push_back (t);
            t += 60.0 / (100.0 + 30.0 * i / 31.0);
        }

        juce::AudioBuffer<float> audio (1, (int) ((t + 1.0) * rate));
        audio.clear();

        for (size_t i = 0; i < clicks.size(); ++i)
        {
            const int at = (int) (clicks[i] * rate);
            const float level = i % 4 == 0 ? 0.9f : 0.5f;

            for (int k = 0; k < 400 && at + k < audio.getNumSamples(); ++k)
                audio.setSample (0, at + k, level * std::exp (-k / 80.0f) * (k % 2 == 0 ? 1.0f : -1.0f));
        }

        auto wavFile = out.getSiblingFile ("accelerating_clicks.wav");
        wavFile.deleteFile();
        {
            std::unique_ptr<juce::OutputStream> stream { wavFile.createOutputStream() };

            if (auto w = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)) : nullptr)
                w->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        }

        auto track = session->insertNewAudioTrack (te::TrackInsertPoint (nullptr, nullptr), nullptr);
        auto clip = track->insertWaveClip ("Free", wavFile, { { te::TimePosition::fromSeconds (2.0), te::TimeDuration::fromSeconds (audio.getNumSamples() / rate) }, {} }, false);
        report << SmartTempo::apply (*clip) << juce::newLine;

        double worst = 0.0;

        for (auto c : clicks)
        {
            const auto beat = session->tempoSequence.toBeats (te::TimePosition::fromSeconds (2.0 + c)).inBeats();
            worst = juce::jmax (worst, std::abs (beat - std::round (beat)));
        }

        const auto firstBeat = session->tempoSequence.toBeats (te::TimePosition::fromSeconds (2.0)).inBeats();
        report << "Clip start (first hit) at beat " << juce::String (firstBeat, 3) << " (bar line every 4); worst click off a beat: "
               << juce::String (worst * 1000.0, 1) << " thousandths of a beat" << juce::newLine;
        return true;
    }

    // Groove from audio: a swung click (odd 16ths 30 ms late) made into a
    // groove, then straight 16ths quantised to it.
    if (session != nullptr && action == "groove")
    {
        const double rate = 44100.0, bpm = session->tempoSequence.getTempoAt (te::TimePosition()).getBpm();
        const double sixteenth = 60.0 / bpm / 4.0;
        juce::AudioBuffer<float> audio (1, (int) (rate * sixteenth * 64 + rate));
        audio.clear();

        for (int i = 0; i < 64; ++i)
        {
            const int at = (int) ((i * sixteenth + (i % 2 == 1 ? 0.030 : 0.0)) * rate);

            for (int k = 0; k < 400 && at + k < audio.getNumSamples(); ++k)
                audio.setSample (0, at + k, 0.8f * std::exp (-k / 80.0f) * (k % 2 == 0 ? 1.0f : -1.0f));
        }

        auto wavFile = out.getSiblingFile ("swung_clicks.wav");
        wavFile.deleteFile();
        {
            std::unique_ptr<juce::OutputStream> stream { wavFile.createOutputStream() };

            if (auto w = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)) : nullptr)
                w->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        }

        auto track = session->insertNewAudioTrack (te::TrackInsertPoint (nullptr, nullptr), nullptr);
        auto clip = track->insertWaveClip ("Swung", wavFile, { { te::TimePosition(), te::TimeDuration::fromSeconds (audio.getNumSamples() / rate) }, {} }, false);
        auto groove = Groove::makeFromClip (*clip);

        if (! groove)
            return false;

        report << "Groove (ms): " << Groove::describe (*groove, bpm) << juce::newLine << "Straight 16ths -> ";

        for (int i = 0; i < 4; ++i)
            report << juce::String ((Groove::apply (*groove, i * 0.25) - i * 0.25) * 60000.0 / bpm, 1) << " ms  ";

        report << juce::newLine;
        return true;
    }

    // Out-of-process plugin scanning: the files in TONEMATIC_SCAN_FILES (|-separated).
    if (action == "scan")
    {
        report << PluginHosting::testScan (engine, juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_SCAN_FILES", {}), "|", {}));
        return true;
    }

    // Imports use installed instruments: a track that played "Dexed #2"
    // (bundled with ToneMatic) and one that played something not installed.
    if (action == "import-instruments")
    {
        Import::Project project;
        project.name = "Instruments";

        for (auto [name, plugin] : { std::pair { "Keys", "Dexed #2" }, { "Drums", "Superior Drummer 3" } })
        {
            Import::Track t;
            t.name = name;
            t.pluginNames.add (plugin);
            Import::Clip c;
            c.isMidi = true;
            c.lengthSeconds = 2.0;
            c.notes.push_back ({ 60, 0.0, 1.0, 100 });
            t.clips.push_back (c);
            project.tracks.push_back (t);
        }

        auto ed = te::createEmptyEdit (engine, out.getSiblingFile ("Instruments.tracktionedit"));
        Import::buildIntoEdit (project, *ed);

        for (auto* t : te::getAudioTracks (*ed))
        {
            report << t->getName() << ":";

            for (auto* p : t->pluginList)
                if (dynamic_cast<te::VolumeAndPanPlugin*> (p) == nullptr && dynamic_cast<te::LevelMeterPlugin*> (p) == nullptr)
                    report << " " << p->getName();

            report << juce::newLine;
        }

        for (auto& n : project.notes)
            report << "note: " << n << juce::newLine;

        return true;
    }

    // Live Loops: the tracks' first clips into scene 1, launched, and a snapshot.
    if (session != nullptr && action == "live-loops")
    {
        report << LiveLoops::test (*session, out.withFileExtension ("png"));
        te::EditFileOperations (*session).writeToFile (out.getSiblingFile ("LiveLoops.tracktionedit"), false);

        if (auto reloaded = te::loadEditFromFile (engine, out.getSiblingFile ("LiveLoops.tracktionedit")))
        {
            int cells = 0;

            for (auto* t : te::getAudioTracks (*reloaded))
                for (auto* slot : t->getClipSlotList().getClipSlots())
                    cells += slot->getClip() != nullptr ? 1 : 0;

            report << "After save and reload: " << cells << " cells with loops" << juce::newLine;
        }

        return true;
    }

    // Console channel: the Hats rendered plain, then through each console setting.
    if (session != nullptr && action == "console")
    {
        te::AudioTrack* hats = nullptr;

        for (auto* t : te::getAudioTracks (*session))
            if (t->getName() == "Hats")
                hats = t;

        if (hats == nullptr)
            return false;

        juce::BigInteger bits;
        bits.setBit (te::getAllTracks (*session).indexOf (hats));
        const auto range = hats->getClips().getFirst()->getEditTimeRange();
        auto* console = ConsolePlugin::get (*hats, true);

        if (console == nullptr)
            return false;

        auto measure = [&] (const juce::String& what)
        {

            auto f = out.getSiblingFile ("console.wav");
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            report << what.paddedRight (' ', 34) << "RMS " << juce::String (juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples())), 2)
                   << " dB   peak " << juce::String (juce::Decibels::gainToDecibels (b.getMagnitude (0, 0, b.getNumSamples())), 2) << " dB" << juce::newLine;
        };

        auto set = [&] (ConsolePlugin::Index i, float v) { console->getParameter (i)->setParameter (v, juce::sendNotification); };
        auto reset = [&] { for (int i = 0; i < ConsolePlugin::numControls; ++i) set ((ConsolePlugin::Index) i, ConsolePlugin::controls[i].defaultValue); };

        measure ("Plain (console at its defaults)");
        set (ConsolePlugin::trim, 6.0f);                measure ("Trim +6 dB");                      reset();
        set (ConsolePlugin::lpf, 2000.0f);              measure ("Low-pass at 2 kHz");               reset();
        set (ConsolePlugin::hfGain, 12.0f);             measure ("HF +12 dB (8 kHz shelf)");         reset();
        set (ConsolePlugin::lfGain, -15.0f);            measure ("LF -15 dB (100 Hz shelf)");        reset();
        set (ConsolePlugin::compIn, 1.0f); set (ConsolePlugin::compThreshold, -30.0f); set (ConsolePlugin::compMode, 2.0f);
        measure ("Limiter, threshold -30 dB");
        report << "  gain reduction shown: " << juce::String (console->getGainReductionDb(), 1) << " dB" << juce::newLine;
        reset();
        return true;
    }

    // Pan law: the centred mono Kick rendered under each law.
    if (session != nullptr && action == "pan-law")
    {
        auto* kick = te::getAudioTracks (*session)[0];
        juce::BigInteger bits;
        bits.setBit (te::getAllTracks (*session).indexOf (kick));
        const auto range = kick->getClips().getFirst()->getEditTimeRange();
        const auto choices = te::getPanLawChoices (false);

        for (int law = 0; law < choices.size(); ++law)
        {
            te::setDefaultPanLaw ((te::PanLaw) law);

            for (auto* p : te::getAllPlugins (*session, false))
                if (auto* vp = dynamic_cast<te::VolumeAndPanPlugin*> (p))
                    vp->panLaw = law;

            auto f = out.getSiblingFile ("panlaw" + juce::String (law) + ".wav");
            Export::renderMix (*session, f, range, bits);
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

            if (r == nullptr)
                return false;

            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            report << choices[law] << ": left channel peak " << juce::String (juce::Decibels::gainToDecibels (b.getMagnitude (0, 0, b.getNumSamples())), 2) << " dB" << juce::newLine;
        }

        return true;
    }

    // Solo Safe: Snare soloed, Kick solo-safe -> Kick and Snare play, the rest don't;
    // then a render of the mix (only what plays).
    if (session != nullptr && action == "solo-safe")
    {
        auto tracks = te::getAudioTracks (*session);

        if (tracks.size() < 3)
            return false;

        tracks[0]->setSoloIsolate (true);
        tracks[1]->setSolo (true);

        for (auto* t : tracks)
            report << t->getName() << ": " << (t->shouldBePlayed() ? "plays" : "silent")
                   << (t->isSoloIsolate (false) ? " (solo safe)" : "") << (t->isSolo (false) ? " (solo)" : "") << juce::newLine;

        return true;
    }

    // New Tracks: 3 audio tracks named "Vox" and armed, then 2 synths, as one
    // undo step each (undoing the synths leaves the audio tracks).
    if (session != nullptr && action == "new-tracks")
    {
        std::swap (edit, session);   // (addTracks works on the open session)
        const auto before = te::getAudioTracks (*edit).size();
        addTracks (0, 3, "Vox", true);
        addTracks (2, 2, {}, false);

        for (auto* t : te::getAudioTracks (*edit))
            report << t->getName() << ": "
                   << (TrackInputs::getInputName (*t).isNotEmpty() ? TrackInputs::getInputName (*t) : juce::String ("no input"))
                   << (AtijEngine::isTrackArmed (*t) ? " (armed)" : "") << juce::newLine;

        edit->getUndoManager().undo();
        report << "after one undo: " << (int) (te::getAudioTracks (*edit).size() - before) << " new tracks" << juce::newLine;
        std::swap (edit, session);
        return true;
    }

    // Your own drum samples: a folder matched by name, a drum back to the kit's, a kit saved and loaded back.
    if (session != nullptr && action == "drum-samples")
    {
        report << DrumKitLibrary::test (*session);
        return true;
    }

    // Sound Library: download whatever's missing (blocking), then load each
    // sound and play a note through it.
    if (action == "install-sounds")
    {
        for (auto& s : SoundLibrary::sounds())
        {
            if (! SoundLibrary::isInstalled (s))
                if (auto e = SoundLibrary::install (s); e.isNotEmpty())
                    report << s.name << ": FAILED " << e << juce::newLine;

            if (! SoundLibrary::isInstalled (s) || session == nullptr)
                continue;

            auto plugin = session->getPluginCache().createNewPlugin (InstrumentPlayer::xmlTypeName, {});

            if (auto* player = dynamic_cast<InstrumentPlayer*> (plugin.get()))
            {
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                const auto error = player->loadSound (SoundLibrary::getFile (s), s.family);
                report << s.name << ": " << (int) (SoundLibrary::getFile (s).getSize() >> 20) << " MB, "
                       << player->getPresets().size() << " presets, first \"" << player->getPresetName() << "\", "
                       << (int) (juce::Time::getMillisecondCounterHiRes() - t0) << " ms" << (error.isNotEmpty() ? " ERROR " + error : juce::String())
                       << juce::newLine;
            }
        }

        return true;
    }

    // A SoundFont's notes: the peak of each one played (TONEMATIC_SF2 = the file).
    if (action == "probe-sf2")
    {
        juce::File sf2 (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_SF2", {}));

        for (int note = 21; note <= 108; ++note)
        {
            juce::AudioBuffer<float> b;

            if (auto e = InstrumentPlayer::renderNote (sf2, note, 0.85f, 0.5, 48000.0, b); e.isNotEmpty())
                return report << e, true;

            if (const auto peak = b.getMagnitude (0, b.getNumSamples()); peak > 1.0e-4f)
                report << note << " " << juce::MidiMessage::getMidiNoteName (note, true, true, 3) << ": "
                       << juce::String (juce::Decibels::gainToDecibels (peak), 1) << " dB" << juce::newLine;
        }

        return true;
    }

    // Export dither: a tone half a 16-bit step tall, rounded to 16 bits with and
    // without TPDF dither (how much of it survives), and the session exported
    // both ways.
    if (session != nullptr && action == "dither")
    {
        const int n = 48000;
        juce::AudioBuffer<float> tone (1, n);

        for (int i = 0; i < n; ++i)
            tone.setSample (0, i, 0.5f / 32768.0f * std::sin (juce::MathConstants<float>::twoPi * 1000.0f * (float) i / 48000.0f));

        auto survives = [&] (bool dithered)
        {
            juce::AudioBuffer<float> b (tone);

            if (dithered)
                Export::addTpdfDither (b, 16);

            double correlation = 0.0, energy = 0.0;

            for (int i = 0; i < n; ++i)
            {
                const float q = std::round (b.getSample (0, i) * 32768.0f) / 32768.0f;   // to 16 bits
                correlation += q * tone.getSample (0, i);
                energy += tone.getSample (0, i) * tone.getSample (0, i);
            }

            return correlation / energy;   // 1 = all of the tone, 0 = gone
        };

        report << "tone at half a 16-bit step: rounded plain keeps " << juce::String (juce::roundToInt (survives (false) * 100.0))
               << "%, dithered keeps " << juce::String (juce::roundToInt (survives (true) * 100.0)) << "%" << juce::newLine;

        for (bool dither : { false, true })
        {
            Export::Settings s;
            s.format = "WAV";
            s.bitDepth = 16;
            s.dither = dither;
            s.folder = sessionFile.getParentDirectory().getChildFile ("Dither Test");
            s.name = dither ? "dithered" : "plain";
            auto files = Export::render (*session, s, {}, nullptr);
            report << s.name << ": " << (files.isEmpty() ? juce::String ("NOT WRITTEN") : files[0].getFileName() + ", "
                                         + juce::String (files[0].getSize() / 1024) + " KB") << juce::newLine;
        }

        return true;
    }

    // The phone remote: served on this computer only, its page and state read
    // over HTTP, then commands as the page sends them.
    if (session != nullptr && action == "remote")
    {
        std::swap (edit, session);
        RemoteControl::Server server ([this] { return edit.get(); }, [] (const juce::String&) {});

        if (auto error = server.start (18090, true); error.isNotEmpty())
        {
            report << "FAIL: " << error;
            std::swap (edit, session);
            return true;
        }

        const auto base = server.getAddress();
        const auto pageText = juce::URL (base + "/").readEntireTextStream();
        report << "page: " << pageText.length() << " characters, " << (pageText.contains ("ToneMatic Remote") ? "the remote" : "NOT the remote") << juce::newLine;

        const auto state = juce::JSON::parse (juce::URL (base + "/state").readEntireTextStream());
        report << "state: session " << state["session"].toString() << ", " << state["tracks"].size() << " tracks, first "
               << state["tracks"][0]["name"].toString() << " at " << (double) state["tracks"][0]["vol"] << " dB, playing "
               << ((bool) state["playing"] ? "yes" : "no") << juce::newLine;

        juce::String type;
        server.handle ("/cmd?t=0&mute=1", type);
        server.handle ("/cmd?t=1&vol=-12", type);
        server.handle ("/cmd?do=loop", type);
        server.handle ("/cmd?do=click", type);
        auto* t0 = te::getAudioTracks (*edit)[0];
        auto* t1 = te::getAudioTracks (*edit)[1];
        report << "after the commands: " << t0->getName() << (t0->isMuted (false) ? " muted" : " NOT muted") << ", " << t1->getName() << " at "
               << juce::String (t1->getVolumePlugin()->getVolumeDb(), 1) << " dB, loop " << (edit->getTransport().looping.get() ? "on" : "off")
               << ", click " << (edit->clickTrackEnabled.get() ? "on" : "off") << juce::newLine;

        const auto after = juce::JSON::parse (juce::URL (base + "/state").readEntireTextStream());
        report << "the page now sees: " << after["tracks"][0]["name"].toString() << " mute " << ((bool) after["tracks"][0]["mute"] ? "on" : "off")
               << ", " << after["tracks"][1]["name"].toString() << " " << (double) after["tracks"][1]["vol"] << " dB" << juce::newLine;
        report << "address for a phone (when on for real): http://<this computer>:8090" << juce::newLine;
        server.stop();
        std::swap (edit, session);
        return true;
    }

    // The stem model: in use, checked, searched for, downloaded.
    if (action == "stem-model")
    {
        report << StemSplitter::testModels();
        return true;
    }

    // Dolby Atmos: the panner, roles on the test session, an ADM master read back, a 7.1.4 render.
    if (session != nullptr && action == "atmos")
    {
        report << Atmos::test (*session, sessionFile.getParentDirectory().getChildFile ("Atmos Test"));
        return true;
    }

    // The 3D panner: noise from a few positions, what each ear gets; and its window.
    if (session != nullptr && action == "spatial-panner")
    {
        auto plugin = session->getPluginCache().createNewPlugin (SpatialPanner::xmlTypeName, {});

        if (auto* panner = dynamic_cast<SpatialPanner*> (plugin.get()))
        {
            report << panner->test();
            panner->azimuth->setParameter (-60.0f, juce::dontSendNotification);
            panner->distance->setParameter (2.5f, juce::dontSendNotification);
            panner->elevation->setParameter (30.0f, juce::dontSendNotification);

            if (auto editor = panner->createEditor())
            {
                editor->resized();
                auto png = out.withFileExtension ("png");
                png.deleteFile();
                juce::FileOutputStream stream (png);
                juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), stream);
            }
        }

        return true;
    }

    // Measure Recording Latency, against a simulated wire.
    if (action == "latency")
    {
        for (int delay : { 317, 1000, 2400 })
            report << LatencyCheck::Pinger::test (delay) << juce::newLine;

        // A hardware insert's ping: its own send and return channels only.
        report << LatencyCheck::Pinger::test (1500, true) << juce::newLine;

        // The ping's trim reaches the insert's delay compensation.
        if (session != nullptr)
            if (auto* track = te::getAudioTracks (*session).getFirst())
                if (auto p = session->getPluginCache().createNewPlugin (te::InsertPlugin::xmlTypeName, {}))
                    if (auto* insert = dynamic_cast<te::InsertPlugin*> (p.get()))
                    {
                        track->pluginList.insertPlugin (p, 0, nullptr);
                        auto& dm = engine.getDeviceManager();

                        if (dm.getNumWaveOutDevices() > 0 && dm.getNumWaveInDevices() > 0)
                        {
                            insert->outputDevice = dm.getWaveOutDevice (0)->getName();
                            insert->inputDevice = dm.getWaveInDevice (0)->getName();
                        }

                        // (Played, the graph initialises it; without an audio device it
                        // isn't in the graph, so here it's initialised as the graph would.)
                        auto latencyMs = [&]
                        {
                            session->getTransport().ensureContextAllocated (true);
                            insert->baseClassInitialise ({ te::TimePosition(), 48000.0, 512 });
                            const auto ms = insert->getLatencySeconds() * 1000.0;
                            insert->baseClassDeinitialise();
                            return ms;
                        };

                        const auto before = latencyMs();
                        HardwareInsertPing::setTrim (*insert, 7.46, "test");
                        const auto after = latencyMs();
                        report << "insert " << insert->outputDevice.get() << " -> " << insert->inputDevice.get() << " (channels "
                               << (int) HardwareInsertPing::channelsOf (engine, insert->outputDevice, false).size() << " out, "
                               << (int) HardwareInsertPing::channelsOf (engine, insert->inputDevice, true).size() << " in): trim "
                               << insert->manualAdjustMs.get() << " ms, compensation " << juce::String (before, 2) << " -> "
                               << juce::String (after, 2) << " ms" << juce::newLine;
                        {
                            // Its window (with the trim the ping set), next to the report.
                            HardwareInsertEditor editor (*insert);
                            const auto png = out.getSiblingFile (out.getFileNameWithoutExtension() + "_insert.png");
                            png.deleteFile();
                            juce::FileOutputStream stream (png);
                            juce::PNGImageFormat().writeImageToStream (editor.createComponentSnapshot (editor.getLocalBounds()), stream);
                        }

                        session->getUndoManager().undo();
                        report << "after undo: trim " << insert->manualAdjustMs.get() << " ms, compensation "
                               << juce::String (latencyMs(), 2) << " ms" << juce::newLine;
                    }

        return true;
    }

    // Track presets: one of each, with what's on it.
    if (session != nullptr && action == "track-types")
    {
        std::swap (edit, session);

        for (int type = 8; type <= 17; ++type)
        {
            auto* t = addPatchTrack (type);

            if (t == nullptr)
            {
                report << "type " << type << ": no track" << juce::newLine;
                continue;
            }

            report << t->getName() << ":";

            for (auto* p : PluginHosting::getInserts (*t))
            {
                report << " " << p->getName() << (p->isEnabled() ? "" : " (off)");

                if (auto* player = dynamic_cast<InstrumentPlayer*> (p))
                    report << " [" << player->getPresetName() << " from " << player->getSoundFontFile().getFileNameWithoutExtension()
                           << ", " << player->getFamily() << ", room " << player->room->getCurrentValueAsString() << "]";
            }

            report << juce::newLine;
        }

        std::swap (edit, session);
        return true;
    }

    // MIDI Out: the MIDI outputs, and the Keys track routed to the first one.
    if (session != nullptr && action == "midi-out")
    {
        auto& dm = engine.getDeviceManager();

        for (int i = 0; i < dm.getNumMidiOutDevices(); ++i)
            report << "MIDI out: " << dm.getMidiOutDevice (i)->getName() << (dm.getMidiOutDevice (i)->isEnabled() ? "" : " (off)") << juce::newLine;

        for (auto* t : te::getAudioTracks (*session))
            if (t->getName() == "Keys" && dm.getNumMidiOutDevices() > 0)
            {
                dm.getMidiOutDevice (0)->setEnabled (true);
                t->getOutput().setOutputToDeviceID (dm.getMidiOutDevice (0)->getDeviceID());
                report << "Keys -> " << Routing::getOutputName (*t) << juce::newLine;
            }

        return true;
    }

    // Drum Replacement on the first audio clip (the Kick): its hits as MIDI.
    if (session != nullptr && action == "drum-replace")
    {
        for (auto* at : te::getAudioTracks (*session))
            for (auto* c : at->getClips())
                if (auto* ac = dynamic_cast<te::WaveAudioClip*> (c))
                {
                    juce::String error;
                    auto* track = SliceToSampler::drumReplace (*ac, error);

                    if (track == nullptr)
                    {
                        report << error;
                        return false;
                    }

                    for (auto* mc : track->getClips())
                        if (auto* midi = dynamic_cast<te::MidiClip*> (mc))
                        {
                            report << "\"" << track->getName() << "\": " << midi->getSequence().getNotes().size() << " notes; first ones:";

                            for (int i = 0; i < 4 && i < midi->getSequence().getNotes().size(); ++i)
                            {
                                auto* n = midi->getSequence().getNotes()[i];
                                report << "  " << n->getNoteNumber() << " at "
                                       << juce::String (midi->getTimeOfContentBeat (n->getStartBeat()).inSeconds(), 3) << " s v" << n->getVelocity();
                            }

                            report << juce::newLine;
                        }

                    return true;
                }

        return false;
    }

    // Slice to Sampler Track on the first audio clip: the slices' track alone
    // should play the clip's hits where they were (the original is muted).
    if (session != nullptr && action == "slice")
    {
        auto all = te::getAllTracks (*session);

        for (int i = 0; i < all.size(); ++i)
            if (auto* at = dynamic_cast<te::AudioTrack*> (all[i]))
                for (auto* c : at->getClips())
                    if (auto* ac = dynamic_cast<te::WaveAudioClip*> (c))
                    {
                        const auto range = ac->getEditTimeRange();
                        juce::BigInteger original;
                        original.setBit (i);
                        Export::renderMix (*session, out.getSiblingFile ("slice_original.wav"), range, original);

                        juce::String error;
                        auto* sliced = SliceToSampler::run (*ac, error);

                        if (sliced == nullptr)
                        {
                            report << error;
                            return false;
                        }

                        auto* sampler = dynamic_cast<te::SamplerPlugin*> (sliced->pluginList[0]);
                        report << "\"" << sliced->getName() << "\": " << (sampler != nullptr ? sampler->getNumSounds() : 0) << " slices; original muted: "
                               << (ac->isMuted() ? "yes" : "no") << juce::newLine;

                        juce::BigInteger slices;
                        slices.setBit (te::getAllTracks (*session).indexOf (sliced));
                        Export::renderMix (*session, out.getSiblingFile ("slice_sampler.wav"), range, slices);
                        return true;
                    }

        return false;
    }

    // The MIDI editor's look: chord, key and (with a Drum Kit on the track) drum rows.
    if (session != nullptr && action == "midi-look")
    {
        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (auto* midi = dynamic_cast<te::MidiClip*> (c))
                {
                    report << MidiEditor::testLook (*midi, out.withFileExtension ("keys.png"));

                    if (auto kit = DrumKit::createSampler (*session))
                        t->pluginList.insertPlugin (kit, 0, nullptr);

                    report << "-- with a Drum Kit:" << juce::newLine << MidiEditor::testLook (*midi, out.withFileExtension ("drums.png"));
                    return true;
                }

        return false;
    }

    // The MIDI editor's Event List, on the first MIDI clip.
    if (session != nullptr && action == "event-list")
    {
        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (auto* midi = dynamic_cast<te::MidiClip*> (c))
                {
                    report << MidiEditor::testEventList (*midi, out.withFileExtension ("png"));
                    return true;
                }

        return false;
    }

    // MIDI step input, on the first MIDI clip.
    if (session != nullptr && action == "step-input")
    {
        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (auto* midi = dynamic_cast<te::MidiClip*> (c))
                {
                    report << MidiEditor::testStepInput (*midi);
                    return true;
                }

        return false;
    }

    // The MIDI editor's controller lane, on the first MIDI clip.
    if (session != nullptr && action == "cc-lane")
    {
        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (auto* midi = dynamic_cast<te::MidiClip*> (c))
                {
                    report << MidiEditor::testControllerLane (*midi, out);
                    return out.existsAsFile();
                }

        return false;
    }

    if (session != nullptr && action == "vca")
    {
        for (auto* t : te::getAudioTracks (*session))
            if (! t->getClips().isEmpty())
            {
                auto* vca = TrackStacks::createVcaFrom (*t);

                if (vca == nullptr || TrackStacks::getVcaPlugin (*vca) == nullptr)
                    return false;

                TrackGroups::setVolumeDb (*vca, -12.0f);
                report << "VCA \"" << vca->getName() << "\" at " << juce::String (TrackStacks::getVcaPlugin (*vca)->getVolumeDb(), 1)
                       << " dB; track fader " << juce::String (t->getVolumePlugin()->getVolumeDb(), 1) << " dB; track in it: "
                       << (TrackStacks::getStack (*t) == vca ? "yes" : "no") << juce::newLine;

                // (The folder picks up its new VCA plugin asynchronously, so check
                // by saving and playing with --play-test rather than rendering here.)
                if (out.hasFileExtension ("tracktionedit"))
                    return te::EditFileOperations (*session).writeToFile (out, false);

                juce::BigInteger all;
                all.setRange (0, te::getAllTracks (*session).size(), true);
                return Export::renderMix (*session, out, { te::TimePosition(), te::TimePosition() + session->getLength() }, all);
            }

        return false;
    }

    // MIDI Learn on the first track's fader: learn CC 7, then move it.
    if (session != nullptr && action == "midi-learn")
    {
        auto tracks = te::getAudioTracks (*session);
        auto* vp = tracks.isEmpty() ? nullptr : tracks.getFirst()->getVolumePlugin();

        if (vp == nullptr)
            return false;

        MidiLearn::setEdit (engine, session.get());
        juce::String learnt;
        MidiLearn::arm (*vp->volParam, [&learnt] (juce::String text) { learnt = text; });
        MidiLearn::handleMessage (juce::MidiMessage::controllerEvent (1, 7, 100));
        MidiLearn::applyPendingNow();
        report << "learnt: " << learnt << juce::newLine;

        for (int value : { 0, 64, 100, 127 })
        {
            MidiLearn::handleMessage (juce::MidiMessage::controllerEvent (1, 7, value));
            MidiLearn::applyPendingNow();
            report << "CC7=" << value << " -> fader " << juce::String (vp->getVolumeDb(), 1) << " dB" << juce::newLine;
        }

        MidiLearn::handleMessage (juce::MidiMessage::controllerEvent (1, 8, 127));   // an unmapped control
        MidiLearn::applyPendingNow();
        report << "CC8 (unmapped) -> fader " << juce::String (vp->getVolumeDb(), 1) << " dB; mappings " << MidiLearn::getMappings (*session).size() << juce::newLine;
        MidiLearn::setEdit (engine, nullptr);
        return learnt.isNotEmpty();
    }

    // ClipTempo on the first audio clip: follow-tempo (detect its tempo, follow
    // the session's) or stretch-half (into half its length), then the mix.
    if (session != nullptr && (action == "follow-tempo" || action == "stretch-half"))
    {
        for (auto* t : te::getAudioTracks (*session))
            for (auto* c : t->getClips())
                if (auto* wave = dynamic_cast<te::WaveAudioClip*> (c))
                {
                    juce::String error;

                    if (action == "follow-tempo")
                    {
                        report << "detected " << juce::String (ClipTempo::detectBpm (engine, wave->getAudioFile().getFile()), 2) << " BPM" << juce::newLine;
                        error = ClipTempo::setFollowsTempo (*wave, true);
                    }
                    else
                    {
                        const auto pos = wave->getPosition();
                        error = ClipTempo::stretchTo (*wave, { pos.getStart(), pos.getStart() + pos.getLength() * 0.5 });
                    }

                    report << (error.isEmpty() ? "ok" : error) << "; clip now " << juce::String (wave->getPosition().getStart().inSeconds(), 2) << "-"
                           << juce::String (wave->getPosition().getEnd().inSeconds(), 2) << " s, speed " << juce::String (wave->getSpeedRatio(), 3)
                           << ", follows tempo " << (wave->getAutoTempo() ? "yes" : "no") << ", session " << juce::String (session->tempoSequence.getTempo (0)->getBpm(), 1) << " BPM" << juce::newLine;

                    // With a .tracktionedit out: save the changed session instead of rendering.
                    if (out.hasFileExtension ("tracktionedit"))
                        return error.isEmpty() && te::EditFileOperations (*session).writeToFile (out, false);

                    juce::BigInteger all;
                    all.setRange (0, te::getAllTracks (*session).size(), true);
                    return error.isEmpty() && Export::renderMix (*session, out, { te::TimePosition(), te::TimePosition() + session->getLength() }, all);
                }

        report << "no audio clip";
        return false;
    }

    if (session != nullptr && action == "bounce-in-place")
    {
        for (auto* t : te::getAudioTracks (*session))
            if (! t->getClips().isEmpty())
            {
                auto error = TrackRender::bounceInPlace (*t);
                report << (error.isEmpty() ? "bounced \"" + t->getName() + "\"" : error) << juce::newLine;

                if (error.isNotEmpty())
                    return false;

                juce::BigInteger all;
                all.setRange (0, te::getAllTracks (*session).size(), true);

                for (auto* x : te::getAudioTracks (*session))
                    report << x->getName() << (x->isMuted (false) ? " (muted)" : "") << ": " << x->getClips().size() << " clip(s)" << juce::newLine;

                return Export::renderMix (*session, out, { te::TimePosition(), te::TimePosition() + session->getLength() }, all);
            }

        report << "no track with clips";
        return false;
    }

    if (session != nullptr && (action == "export-mix" || action == "export-stems" || action == "export-regions"))
    {
        Export::Settings s;
        s.stems = action == "export-stems";
        s.regions = action == "export-regions";

        if (s.regions && Export::getRegions (*session).empty())   // markers for the test: bars 1, 3 and 5
            for (int bar : { 0, 2, 4 })
                session->getMarkerManager().createMarker (-1, session->tempoSequence.toTime (te::tempo::BarsAndBeats { bar, {} }), {}, nullptr);

        report << Export::describe (s) << juce::newLine;
        s.folder = out;
        s.name = sessionFile.getFileNameWithoutExtension();

        for (auto& f : Export::render (*session, s, {}))
            report << f.getFullPathName() << "\n";

        return report.isNotEmpty();
    }

    // detect-chords: the chords of every MIDI clip; chords-midi: a MIDI
    // clip of the chords (one per beat, with bass) on the first track.
    if (session != nullptr && (action == "detect-chords" || action == "chords-midi"))
    {
        if (action == "detect-chords")
        {
            for (auto* track : te::getAudioTracks (*session))
                for (auto* clip : juce::Array<te::Clip*> (track->getClips()))
                    if (auto* midi = dynamic_cast<te::MidiClip*> (clip))
                        ChordTrack::detectFromClip (*midi);
        }
        else if (auto* track = te::getAudioTracks (*session)[0])
        {
            auto [start, end] = getChordSpan (*session);

            if (auto* clip = ChordTrack::createClipFromChords (*track, start, end, ChordTrack::Pattern::beats, true))
                for (auto* n : clip->getSequence().getNotes())
                    report << "note " << n->getNoteNumber() << " at " << n->getStartBeat().inBeats()
                           << " len " << n->getLengthBeats().inBeats() << "\n";
        }

        for (auto& c : ChordTrack::getChords (*session))
            report << "chord " << c.beat << " " << c.getName() << "\n";

        return te::EditFileOperations (*session).writeToFile (out, false);
    }

    if (session != nullptr && action == "fades")
    {
        for (auto* track : te::getAudioTracks (*session))
        {
            report << track->getName() << ": " << Fades::createFades (*track, range) << " fades\n";

            for (auto* clip : track->getClips())
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip))
                    report << "  " << juce::String (clip->getPosition().getStart().inSeconds(), 4) << " - "
                           << juce::String (clip->getPosition().getEnd().inSeconds(), 4)
                           << "  in " << juce::String (ac->getFadeIn().inSeconds(), 4)
                           << "  out " << juce::String (ac->getFadeOut().inSeconds(), 4) << "\n";
        }

        return te::EditFileOperations (*session).writeToFile (out, false);
    }

    if (session == nullptr || (action != "strip-silence" && action != "split-transients"))
    {
        report = session == nullptr ? "Couldn't open " + sessionFile.getFullPathName()
                                    : "Unknown action \"" + action + "\" (strip-silence or split-transients)";
        return false;
    }

    for (auto* track : te::getAudioTracks (*session))
    {
        for (auto* clip : juce::Array<te::Clip*> (track->getClips()))
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip))
            {
                auto name = ac->getName();
                auto pieces = action == "strip-silence" ? ClipTools::stripSilence (*ac, {})
                                                        : ClipTools::splitAtTransients (*ac);
                report << track->getName() << " / " << name << ": " << pieces << " clips\n";
            }
        }

        for (auto* clip : track->getClips())
            report << "  " << juce::String (clip->getPosition().getStart().inSeconds(), 4) << " - "
                   << juce::String (clip->getPosition().getEnd().inSeconds(), 4) << "\n";
    }

    // Saved beside the original so the clips' relative paths still resolve.
    if (! te::EditFileOperations (*session).writeToFile (out, false))
    {
        report << "Couldn't write " << out.getFullPathName();
        return false;
    }

    return true;
}

bool MainComponent::convertForeignProject (const juce::File& source, const juce::File& sessionFile, juce::String& report,
                                           const juce::File& bounceTo)
{
    Import::Project project;

    if (auto error = Import::parseProjectFile (source, project); error.isNotEmpty())
    {
        report = error;
        return false;
    }

    // Built off-screen into its own Edit and written to disk -- so no UI
    // ever points at a half-built session (building into the live Edit
    // crashed when its starter track was removed).
    juce::String summary;
    {
        auto imported = te::createEmptyEdit (engine, sessionFile);
        imported->editFileRetriever = [sessionFile] { return sessionFile; };

        // The file must exist before clips go in, or Tracktion stores their
        // relative paths one folder too high (see createNewEdit).
        sessionFile.getParentDirectory().createDirectory();
        te::EditFileOperations (*imported).writeToFile (sessionFile, false);

        summary = Import::buildIntoEdit (project, *imported);

        if (! te::EditFileOperations (*imported).writeToFile (sessionFile, false))
        {
            report = "Couldn't write the converted session to " + sessionFile.getFullPathName();
            return false;
        }

        if (bounceTo != juce::File())
        {
            juce::BigInteger tracksToRender;
            auto tracks = te::getAllTracks (*imported);

            for (int i = 0; i < tracks.size(); ++i)
                if (dynamic_cast<te::AudioTrack*> (tracks[i]) == nullptr || tracks[i]->shouldBePlayed())
                    tracksToRender.setBit (i);

            bounceTo.getParentDirectory().createDirectory();
            Export::renderMix (*imported, bounceTo, { te::TimePosition(), te::TimePosition() + imported->getLength() }, tracksToRender);
            summary << "\nRough mix bounced to " << bounceTo.getFullPathName();
        }
    }

    report.clear();
    auto shownName = Import::findLogicPackage (source) != juce::File() ? Import::findLogicPackage (source).getFileName() : source.getFileName();
    report << "Opened \"" << shownName << "\" (" << project.sourceFormat << "):\n" << summary << "\n";

    if (! project.notes.isEmpty())
        report << "\nNot (fully) brought across:\n- " << project.notes.joinIntoString ("\n- ") << "\n";

    return true;
}

void MainComponent::openForeignProjectFile (const juce::File& file)
{
    // A new untitled session named after the project (it lives in the temp
    // folder until the first Save, which asks where to put it).
    // (Named after the project, not the file picked inside it: a Logic
    // package's ProjectData, an .fcpxmld bundle's Info.fcpxml.)
    auto projectName = file.getFileNameWithoutExtension();

    if (auto package = Import::findLogicPackage (file); package != juce::File())
        projectName = package.getFileNameWithoutExtension();
    else if (projectName == "Info")
        projectName = file.getParentDirectory().getFileNameWithoutExtension();

    auto sessionFile = engine.getTemporaryFileManager().getTempDirectory()
                         .getChildFile (projectName)
                         .withFileExtension (".tracktionedit")
                         .getNonexistentSibling (false);

    juce::String report;

    if (! convertForeignProject (file, sessionFile, report))
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Open Project", report);
        return;
    }

    loadEdit (sessionFile);

    if (edit != nullptr)
        edit->markAsChanged(); // it only exists in the temp folder until it's saved

    report << "\nSave the session to choose where it goes -- its audio is copied in then.";
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Project Imported", report);
}

void MainComponent::openSessionFile (const juce::File& file)
{
    if (file.existsAsFile())
        runAfterConfirmingUnsavedChanges ([this, file] { loadEdit (file); });
}

void MainComponent::loadEdit (const juce::File& file)
{
    StartupProfile::mark ("loadEdit: start");
    auto loaded = te::loadEditFromFile (engine, file);
    StartupProfile::mark ("loadEdit: Edit constructed");
    setEdit (std::move (loaded));
    StartupProfile::mark ("loadEdit: Edit loaded");
    setEditFile (file);
    SessionFiles::normaliseSourcePaths (*edit); // e.g. a Windows-made session opened on a Mac

    // The session's pan law, for tracks added to it too (Linear if it has none).
    te::setDefaultPanLaw ((te::PanLaw) (int) edit->state.getProperty ("tonematicPanLaw", (int) te::PanLawLinear));
    edit->resetChangedStatus();
    rebuildEditUI();
    StartupProfile::mark ("loadEdit: UI rebuilt");

    // TONEMATIC_OPEN_PLUGIN=<type>: opens that plugin's window (for checking
    // how a plugin's window opens in the app itself).
    // TONEMATIC_INSERT_PLUGINS=<type>,<type>...: inserts them on the first
    // track the way the browser does (each window opened, then the earlier
    // ones closed), then reopens the first one's window.
    if (auto types = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_INSERT_PLUGINS", {}), ",", {});
        ! types.isEmpty())
    {
        juce::Timer::callAfterDelay (1000, [sp = juce::Component::SafePointer<MainComponent> (this), types]
        {
            auto* e = sp != nullptr ? sp->edit.get() : nullptr;
            auto* track = e != nullptr ? te::getAudioTracks (*e).getFirst() : nullptr;

            if (track == nullptr)
                return;

            te::Plugin::Ptr first, previous;

            for (auto& t : types)
                if (auto plugin = e->getPluginCache().createNewPlugin (t, {}))
                {
                    PluginHosting::insertPreFader (*track, plugin);

                    if (previous != nullptr && previous->windowState != nullptr)
                        previous->windowState->closeWindowExplicitly();

                    previous = plugin;

                    if (first == nullptr)
                        first = plugin;
                }

            if (previous != nullptr && previous->windowState != nullptr)
                previous->windowState->closeWindowExplicitly();

            juce::Timer::callAfterDelay (1500, [first] { if (first != nullptr) first->showWindowExplicitly(); });
        });
    }

    if (auto type = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_OPEN_PLUGIN", {}); type.isNotEmpty())
    {
        auto all = te::getAllPlugins (*edit, false);

        if (std::none_of (all.begin(), all.end(), [&] (auto* p) { return p->getPluginType() == type; }))
            if (auto* track = te::getAudioTracks (*edit).getFirst())
                if (auto made = edit->getPluginCache().createNewPlugin (type, {}))
                    track->pluginList.insertPlugin (made, 0, nullptr);

        for (auto* p : te::getAllPlugins (*edit, false))
            if (p->getPluginType() == type)
            {
                juce::Timer::callAfterDelay (1500, [ptr = te::Plugin::Ptr (p)] { ptr->showWindowExplicitly(); });
                break;
            }
    }

    // A session from another studio, say: files it can't find (offer Relink)
    // and plugins that aren't installed here.
    if (isTimerRunning())   // (the app, not a headless conversion)
    {
        const auto missing = SessionFiles::findMissing (*edit);
        juce::StringArray plugins;

        for (auto* p : te::getAllPlugins (*edit, false))
            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p); ext != nullptr && ext->isMissing())
            {
                auto* track = p->getOwnerTrack();
                plugins.addIfNotAlreadyThere (ext->desc.name + (track != nullptr ? " (" + track->getName() + ")" : juce::String()));
            }

        juce::String message;

        if (! missing.isEmpty())
            message << juce::String (missing.size()) << (missing.size() == 1 ? " audio file" : " audio files") << " this session uses can't be found ("
                    << missing.joinIntoString (", ").substring (0, 300) << "); their clips play silent until they're found." << juce::newLine << juce::newLine;

        if (! plugins.isEmpty())
            message << "Plugins not installed here: " << plugins.joinIntoString (", ").substring (0, 400)
                    << ". Their settings are kept with the session -- they load again on a computer that has them." << juce::newLine << juce::newLine;

        if (message.isNotEmpty())
        {
            juce::Component::SafePointer<MainComponent> sp (this);

            if (missing.isEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Missing Plugins", message.trimEnd());
            else
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Missing Audio" + juce::String (plugins.isEmpty() ? "" : " and Plugins"),
                    message + "Look for the audio in a folder (and its subfolders)?", "Relink...", "Not Now", nullptr,
                    juce::ModalCallbackFunction::create ([sp] (int r) { if (sp != nullptr && r == 1) sp->relinkAudio(); }));
        }
    }
}

void MainComponent::relinkAudio()
{
    if (edit == nullptr)
        return;

    const auto missing = SessionFiles::findMissing (*edit);

    if (missing.isEmpty())
    {
        showStatus ("No missing audio -- every file is where the session expects it");
        return;
    }

    activeChooser = std::make_shared<juce::FileChooser> ("Folder to look in for " + juce::String (missing.size()) + " missing file(s)",
                                                         currentEditFile.getParentDirectory());

    activeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                [this, missing] (const juce::FileChooser& fc)
    {
        if (fc.getResult() == juce::File() || edit == nullptr)
            return;

        SessionFiles::relink (*edit, currentEditFile, fc.getResult());
        const auto still = SessionFiles::findMissing (*edit);
        rebuildEditUI();
        juce::AlertWindow::showMessageBoxAsync (still.isEmpty() ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "Relink",
            juce::String (missing.size() - still.size()) + " of " + juce::String (missing.size()) + " found."
              + (still.isEmpty() ? juce::String() : juce::newLine + "Still missing: " + still.joinIntoString (", ").substring (0, 400)));
    });
}

juce::File MainComponent::getUntitledFile()
{
    return engine.getTemporaryFileManager().getTempDirectory().getChildFile ("Untitled").withFileExtension (".tracktionedit");
}

bool MainComponent::isUntitled() const
{
    return currentEditFile.isAChildOf (engine.getTemporaryFileManager().getTempDirectory());
}

juce::StringArray MainComponent::getRecentSessions() const
{
    juce::StringArray names;

    for (int i = 0; i < recentSessions.getNumFiles(); ++i)
        names.add (recentSessions.getFile (i).getFullPathName());

    return names;
}

void MainComponent::openRecentSession (int index)
{
    auto f = recentSessions.getFile (index);

    if (f.existsAsFile())
    {
        openSessionFile (f);
    }
    else
    {
        recentSessions.removeFile (f);
        getSettings().setValue ("recentSessions", recentSessions.toString());
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Open Recent",
                                                f.getFullPathName() + " no longer exists.");
    }
}

void MainComponent::clearRecentSessions()
{
    recentSessions.clear();
    getSettings().setValue ("recentSessions", recentSessions.toString());
    getSettings().saveIfNeeded();
}

void MainComponent::rememberRecentSession (const juce::File& file)
{
    // Automated test runs set TONEMATIC_NO_RECENT so their throwaway
    // sessions don't push real ones out of File > Open Recent.
    if (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_NO_RECENT", {}).isNotEmpty())
        return;

    recentSessions.addFile (file);
    getSettings().setValue ("recentSessions", recentSessions.toString());
    getSettings().saveIfNeeded();
}

void MainComponent::setEditFile (const juce::File& file)
{
    currentEditFile = file;

    if (! isUntitled())
        rememberRecentSession (file);

    // Tracktion asks this whenever it needs the session's location --
    // saving, resolving relative audio paths, picking where recordings go.
    edit->editFileRetriever = [file] { return file; };
    updateSessionNameLabel();

    if (mediaBrowser != nullptr)
        mediaBrowser->setSessionAudioFolder (SessionFiles::getAudioFolder (file));
}

void MainComponent::timerCallback()
{
    StartupProfile::reportIfDue();
    TONEMATIC_PROFILE_SCOPE ("MainComponent::timerCallback");
    updateSessionNameLabel();

    if (osc == nullptr)
    {
        osc = std::make_unique<OscControl::Controller> (engine, [this] { return edit.get(); }, [this] (const juce::String& id) { actions.run (id); });
        osc->startFromSettings();
    }

    if (syncIn == nullptr)
        syncIn = std::make_unique<SyncIn::Follower> (engine, [this] { return edit.get(); });

    if (link == nullptr)
        link = std::make_unique<LinkSync::Controller> (engine, [this] { return edit.get(); });

    if (edit != nullptr && (aliasSync == nullptr || &aliasSync->edit != edit.get()))
        aliasSync = std::make_unique<ClipAliases::Sync> (*edit);

    if (sessionTabs.size() > 1)
        updateTabBar();   // (the tabs' unsaved-changes stars)

    if (edit == nullptr)
        return;

    if (edit->hasChangedSinceSaved())
        changedSinceBackup = true;

    if (auto recording = edit->getTransport().isRecording(); recording != wasRecording)
    {
        wasRecording = recording;

        if (recording)
        {
            clipsBeforeRecording.clear();

            for (auto* t : te::getAudioTracks (*edit))
                for (auto* c : t->getClips())
                    clipsBeforeRecording.insert (c->itemID.toString());
        }
        else
        {
            // The recorded clips arrive just after the transport stops.
            juce::Timer::callAfterDelay (500, [sp = juce::Component::SafePointer<MainComponent> (this)]
            {
                if (sp != nullptr)
                    sp->openTakeFoldersForNewTakes();
            });
        }
    }

    auto now = juce::Time::getMillisecondCounter();

    // ATIJ_BACKUP_SECONDS overrides the interval -- for testing backups
    // without waiting five minutes.
    static const auto interval = [] {
        auto s = juce::SystemStats::getEnvironmentVariable ("ATIJ_BACKUP_SECONDS", {}).getIntValue();
        return s > 0 ? (juce::uint32) s * 1000u : (juce::uint32) backupIntervalMs;
    }();

    writeRunningNote();

    if (changedSinceBackup && now - lastBackupTime >= interval
         && ! edit->getTransport().isRecording())
    {
        if (SessionFiles::writeBackup (*edit, currentEditFile, 10, getBackupFolder()) != juce::File())
            changedSinceBackup = false;

        lastBackupTime = now;
    }
}

void MainComponent::openTakeFoldersForNewTakes()
{
    if (edit == nullptr)
        return;

    juce::Array<te::WaveAudioClip*> loopTakes;

    for (auto* t : te::getAudioTracks (*edit))
        for (auto* c : t->getClips())
            if (auto* wc = dynamic_cast<te::WaveAudioClip*> (c))
                if (clipsBeforeRecording.count (c->itemID.toString()) == 0 && TakeFolders::getFolderOf (*c).isEmpty()
                     && c->state.getChildWithName (te::IDs::TAKES).getNumChildren() > 1)
                    loopTakes.add (wc);

    // Logic: the new recording's bars become the loop range (lit when Loop
    // is on, greyed when not -- ready to loop straight away), and the take
    // is selected. (Loop recording keeps the loop it recorded over.)
    if (! edit->getTransport().looping.get())
    {
        std::optional<te::TimeRange> span;
        te::Clip* newest = nullptr;

        for (auto* t : te::getAudioTracks (*edit))
            for (auto* c : t->getClips())
                if (clipsBeforeRecording.count (c->itemID.toString()) == 0)
                {
                    span = span ? span->getUnionWith (c->getPosition().time) : c->getPosition().time;
                    newest = c;
                }

        if (span && newest != nullptr)
        {
            auto& ts = edit->tempoSequence;
            const auto from = ts.toBarsAndBeats (span->getStart()), to = ts.toBarsAndBeats (span->getEnd());
            const auto start = ts.toTime (te::tempo::BarsAndBeats { from.bars, {} });
            const auto end = ts.toTime (te::tempo::BarsAndBeats { to.bars + (to.beats.inBeats() > 0.01 ? 1 : 0), {} });

            if (end > start)
                edit->getTransport().setLoopRange ({ start, end });

            editState.selectedClipID = newest->itemID;
            editState.selectedTrackID = newest->getTrack() != nullptr ? newest->getTrack()->itemID : editState.selectedTrackID;
        }
    }

    clipsBeforeRecording.clear();

    if (loopTakes.isEmpty())
        return;

    edit->getUndoManager().beginNewTransaction ("Take Folder");

    for (auto* wc : loopTakes)
        TakeFolders::createFromClip (*wc);
}

void MainComponent::updateSessionNameLabel()
{
    auto name = currentEditFile.getFileNameWithoutExtension();

    if (edit != nullptr && edit->hasChangedSinceSaved())
        name << " *";

    sessionNameLabel.setText (name, juce::dontSendNotification);

    // "ToneMatic - <session>" in the window title, as PT shows its session.
    if (auto* window = getTopLevelComponent(); window != nullptr && window != this)
        window->setName (juce::String (AppInfo::name) + " - " + name);
}

void MainComponent::saveEdit (std::function<void (bool)> onDone)
{
    if (edit == nullptr)
        return;

    if (isUntitled())
    {
        saveEditAs (std::move (onDone));
        return;
    }

    SessionFiles::normaliseSourcePaths (*edit);
    auto ok = te::EditFileOperations (*edit).writeToFile (currentEditFile, false);

    if (ok)
        edit->resetChangedStatus();
    else
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save failed",
                                                "Couldn't write " + currentEditFile.getFullPathName());

    updateSessionNameLabel();

    if (onDone) onDone (ok);
}

void MainComponent::saveEditAs (std::function<void (bool)> onDone)
{
    if (edit == nullptr)
        return;

    auto startDir = isUntitled() ? juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                 : currentEditFile.getParentDirectory();

    activeChooser = std::make_shared<juce::FileChooser> ("Save Session As", startDir, "*.tracktionedit");

    activeChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                [this, onDone] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();

        if (f == juce::File())
        {
            if (onDone) onDone (false);
            return;
        }

        f = f.withFileExtension (".tracktionedit");

        if (auto error = SessionFiles::moveSessionTo (*edit, f, [this, f] { setEditFile (f); }); error.isNotEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save As failed", error);
            if (onDone) onDone (false);
            return;
        }

        saveEdit (onDone);
    });
}

void MainComponent::addVersionsMenu (juce::PopupMenu& menu)
{
    juce::PopupMenu versions;
    const auto files = edit != nullptr ? SessionVersions::list (currentEditFile) : juce::Array<juce::File>();

    for (auto& f : files)
        versions.addItem (f.getFileNameWithoutExtension() + "   (" + f.getLastModificationTime().formatted ("%d %b %H:%M") + ")",
                          [this, f] { openSessionInNewTab (f); });

    if (files.isEmpty())
        versions.addItem ("(No versions yet -- Save Version keeps one)", false, false, nullptr);

    menu.addSubMenu ("Versions (open in a tab)", versions, edit != nullptr);
}

void MainComponent::saveCopyIn()
{
    if (edit == nullptr)
        return;

    activeChooser = std::make_shared<juce::FileChooser> ("Save Copy In (a new folder is best)",
                                                         juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                             .getChildFile (currentEditFile.getFileNameWithoutExtension() + " (copy)")
                                                             .getChildFile (currentEditFile.getFileName()),
                                                         "*.tracktionedit");

    activeChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                [this] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();

        if (f == juce::File() || edit == nullptr)
            return;

        f = f.withFileExtension (".tracktionedit");

        if (auto error = SessionFiles::saveCopyIn (*edit, currentEditFile, f); error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save Copy In failed", error);
        else
            showStatus ("Copy saved with its audio: " + f.getParentDirectory().getFullPathName());
    });
}

juce::String MainComponent::renderSubproject (const juce::File& session, const juce::File& out)
{
    juce::String report;
    return bounceSession (session, out, report) ? juce::String() : report;
}

void MainComponent::insertSubproject()
{
    if (! edit) return;

    activeChooser = std::make_shared<juce::FileChooser> ("Insert a session as a subproject", currentEditFile.getParentDirectory(), "*.tracktionedit");
    activeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                [sp = juce::Component::SafePointer<MainComponent> (this)] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();

        if (sp == nullptr || ! f.existsAsFile() || sp->edit == nullptr)
            return;

        if (f == sp->currentEditFile)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Subproject", "A session can not be a subproject of itself.");
            return;
        }

        juce::String report;
        sp->edit->getUndoManager().beginNewTransaction ("Insert Subproject");

        if (Subprojects::insert (*sp->edit, f, sp->edit->getTransport().getPosition(), SessionFiles::getAudioFolder (sp->currentEditFile),
                                 [sp] (const juce::File& s, const juce::File& o) { return sp != nullptr ? sp->renderSubproject (s, o) : juce::String ("closed"); },
                                 report) == nullptr)
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Subproject", report);
        else
            sp->showStatus (report);

        if (sp->trackListPanel) sp->trackListPanel->tracksChangedExternally();
    });
}

void MainComponent::refreshSubprojects()
{
    if (! edit) return;

    auto updated = Subprojects::refresh (*edit, SessionFiles::getAudioFolder (currentEditFile),
                                         [this] (const juce::File& s, const juce::File& o) { return renderSubproject (s, o); });

    if (! updated.isEmpty())
    {
        showStatus ("Subprojects bounced again: " + updated.joinIntoString (", "));
        if (trackListPanel) trackListPanel->repaint();
    }
}

void MainComponent::showSessionInTab (const juce::File& file)
{
    for (int i = 0; i < (int) sessionTabs.size(); ++i)
        if ((i == activeTab ? currentEditFile : sessionTabs[(size_t) i]->file) == file)
            return switchToTab (i);

    if (file == currentEditFile)
        return;

    openSessionInNewTab (file);
}

void MainComponent::ensureTabs()
{
    if (sessionTabs.empty())
    {
        sessionTabs.push_back (std::make_unique<SessionTab>());
        sessionTabs.back()->file = currentEditFile;
        activeTab = 0;
    }
}

juce::String MainComponent::getTabName (int index) const
{
    if (! juce::isPositiveAndBelow (index, (int) sessionTabs.size()))
        return currentEditFile.getFileNameWithoutExtension();

    const auto& tab = *sessionTabs[(size_t) index];
    const bool shown = index == activeTab;
    const auto file = shown ? currentEditFile : tab.file;
    const bool changed = shown ? (edit != nullptr && edit->hasChangedSinceSaved()) : (tab.edit != nullptr && tab.edit->hasChangedSinceSaved());

    // Two sessions with one name ("Mix" in two song folders): the folder says which.
    auto name = file.getFileNameWithoutExtension();

    for (int i = 0; i < (int) sessionTabs.size(); ++i)
        if (i != index && (i == activeTab ? currentEditFile : sessionTabs[(size_t) i]->file).getFileNameWithoutExtension() == name)
        {
            name = file.getParentDirectory().getFileName() + " / " + name;
            break;
        }

    return name + (changed ? " *" : "");
}

void MainComponent::openSessionInNewTab (const juce::File& file)
{
    if (edit == nullptr)
        return;

    ensureTabs();
    sessionTabs[(size_t) activeTab]->file = currentEditFile;
    sessionTabs.push_back (std::make_unique<SessionTab>());
    parkOldEditInto = &sessionTabs[(size_t) activeTab]->edit;
    activeTab = (int) sessionTabs.size() - 1;

    if (file.existsAsFile())
    {
        loadEdit (file);
    }
    else
    {
        // A new untitled session -- its own file, not another tab's.
        auto untitled = getUntitledFile();

        for (auto& t : sessionTabs)
            if (t->file == untitled)
                untitled = untitled.getNonexistentSibling (true);

        createNewEdit (untitled);
    }

    sessionTabs[(size_t) activeTab]->file = currentEditFile;
    updateTabBar();
    resized();
}

void MainComponent::switchToTab (int index)
{
    if (index == activeTab || ! juce::isPositiveAndBelow (index, (int) sessionTabs.size()) || sessionTabs[(size_t) index]->edit == nullptr)
        return;

    sessionTabs[(size_t) activeTab]->file = currentEditFile;
    auto target = std::move (sessionTabs[(size_t) index]->edit);
    const auto file = sessionTabs[(size_t) index]->file;
    parkOldEditInto = &sessionTabs[(size_t) activeTab]->edit;
    activeTab = index;

    setEdit (std::move (target));
    setEditFile (file);
    te::setDefaultPanLaw ((te::PanLaw) (int) edit->state.getProperty ("tonematicPanLaw", (int) te::PanLawLinear));
    rebuildEditUI();
    updateTabBar();
    resized();
    showStatus (file.getFileNameWithoutExtension());
    refreshSubprojects();   // (a subproject saved in its own tab: bounced again here)
}

void MainComponent::closeTab (int index)
{
    if (sessionTabs.size() < 2 || ! juce::isPositiveAndBelow (index, (int) sessionTabs.size()))
        return;

    auto remove = [this] (int i)
    {
        sessionTabs.erase (sessionTabs.begin() + i);

        if (activeTab > i)
            --activeTab;

        if (sessionTabs.size() == 1)
            sessionTabs.clear();   // one session again: no tab bar

        updateTabBar();
        resized();
    };

    if (index == activeTab)
    {
        // The shown one: asked about, then the neighbour comes forward and it goes.
        runAfterConfirmingUnsavedChanges ([this, index, remove]
        {
            const int next = index > 0 ? index - 1 : 1;
            auto target = std::move (sessionTabs[(size_t) next]->edit);
            const auto file = sessionTabs[(size_t) next]->file;
            activeTab = next;
            setEdit (std::move (target));   // (the closed one is freed)
            setEditFile (file);
            rebuildEditUI();
            remove (index);
        });
        return;
    }

    auto& tab = *sessionTabs[(size_t) index];

    if (tab.edit == nullptr || ! tab.edit->hasChangedSinceSaved())
    {
        remove (index);
        return;
    }

    auto options = juce::MessageBoxOptions::makeOptionsYesNoCancel (juce::MessageBoxIconType::QuestionIcon, "Unsaved changes",
        "Save changes to \"" + tab.file.getFileNameWithoutExtension() + "\" first?", "Save", "Don't Save", "Cancel", this);
    juce::AlertWindow::showAsync (options, [this, index, remove] (int result)
    {
        if (result == 0 || ! juce::isPositiveAndBelow (index, (int) sessionTabs.size()))
            return;

        auto& t = *sessionTabs[(size_t) index];

        if (result == 1 && t.edit != nullptr)
            te::EditFileOperations (*t.edit).writeToFile (t.file, false);

        remove (index);
    });
}

void MainComponent::confirmOtherTabsThen (std::function<void()> action)
{
    juce::StringArray unsaved;

    for (int i = 0; i < (int) sessionTabs.size(); ++i)
        if (i != activeTab && sessionTabs[(size_t) i]->edit != nullptr && sessionTabs[(size_t) i]->edit->hasChangedSinceSaved())
            unsaved.add (sessionTabs[(size_t) i]->file.getFileNameWithoutExtension());

    if (unsaved.isEmpty())
    {
        action();
        return;
    }

    auto options = juce::MessageBoxOptions::makeOptionsYesNoCancel (juce::MessageBoxIconType::QuestionIcon, "Unsaved changes",
        "Other open sessions have unsaved changes: " + unsaved.joinIntoString (", ") + ".\nSave them first?",
        "Save Them", "Don't Save", "Cancel", this);
    juce::AlertWindow::showAsync (options, [this, action] (int result)
    {
        if (result == 0)
            return;

        if (result == 1)
            for (int i = 0; i < (int) sessionTabs.size(); ++i)
                if (auto& t = *sessionTabs[(size_t) i]; i != activeTab && t.edit != nullptr && t.edit->hasChangedSinceSaved())
                    te::EditFileOperations (*t.edit).writeToFile (t.file, false);

        action();
    });
}

void MainComponent::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu())
        return;

    for (int i = 0; i < tabButtons.size(); ++i)
        if (e.eventComponent == tabButtons[i])
        {
            juce::PopupMenu m;
            m.addItem ("Close " + getTabName (i), [this, i] { closeTab (i); });
            m.addItem ("Show It", i != activeTab, false, [this, i] { switchToTab (i); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (tabButtons[i]));
            return;
        }
}

void MainComponent::updateTabBar()
{
    const int n = (int) sessionTabs.size();

    if (! newTabButton.onClick)
    {
        newTabButton.setTooltip ("Another session in a new tab");
        newTabButton.onClick = [this]
        {
            juce::PopupMenu m;
            m.addItem ("New Session in New Tab", [this] { actions.run ("newTab"); });
            m.addItem ("Open Session in New Tab...", [this] { actions.run ("openInNewTab"); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (newTabButton));
        };
        addChildComponent (newTabButton);
    }

    while (tabButtons.size() > n)
        tabButtons.removeLast();

    while (tabButtons.size() < n)
    {
        auto* b = tabButtons.add (new juce::TextButton());
        const int index = tabButtons.size() - 1;
        b->setTooltip ("Click to show this session; right-click to close it");
        b->onClick = [this, index]
        {
            if (juce::ModifierKeys::getCurrentModifiers().isPopupMenu())
                return;

            switchToTab (index);
        };
        b->addMouseListener (this, false);
        addAndMakeVisible (b);
    }

    for (int i = 0; i < n; ++i)
    {
        tabButtons[i]->setButtonText (getTabName (i));
        tabButtons[i]->setColour (juce::TextButton::buttonColourId, i == activeTab ? PT::toolSelected : PT::buttonFace);
        tabButtons[i]->setVisible (n > 1);
    }

    newTabButton.setVisible (n > 1);
}

juce::String MainComponent::describeTabs() const
{
    juce::String r;

    for (int i = 0; i < getNumTabs(); ++i)
        r << (i == activeTab ? "[" : " ") << getTabName (i) << (i == activeTab ? "]" : " ") << "  ";

    r << "| shown: " << currentEditFile.getFileNameWithoutExtension() << ", tracks:";

    if (edit != nullptr)
        for (auto* t : te::getAudioTracks (*edit))
            r << " " << t->getName();

    return r;
}

void MainComponent::runAfterConfirmingUnsavedChanges (std::function<void()> action)
{
    if (edit == nullptr || ! edit->hasChangedSinceSaved())
    {
        action();
        return;
    }

    auto options = juce::MessageBoxOptions::makeOptionsYesNoCancel (
        juce::MessageBoxIconType::QuestionIcon,
        "Unsaved changes",
        "Save changes to \"" + currentEditFile.getFileNameWithoutExtension() + "\" first?",
        "Save", "Don't Save", "Cancel", this);

    juce::AlertWindow::showAsync (options, [this, action] (int result)
    {
        if (result == 1)       // Save
            saveEdit ([action] (bool saved) { if (saved) action(); });
        else if (result == 2)  // Don't Save
            action();
        // 0 = Cancel: do nothing
    });
}

void MainComponent::undo()
{
    if (edit) edit->getUndoManager().undo();
}

void MainComponent::redo()
{
    if (edit) edit->getUndoManager().redo();
}

void MainComponent::addTrack()
{
    if (! edit) return;

    if (auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size()))
    {
        TrackInputs::assignDefaultInput (*track); // the next free input, as in Pro Tools
        PluginHosting::applyDefaultChain (*track);  // (the chain saved as the default for new tracks, if any)
    }

    if (trackListPanel) trackListPanel->tracksChangedExternally();
}

void MainComponent::addInstrumentTrack()
{
    // Starts as a grand piano; the window picks any of the bundled sounds.
    if (auto* track = addInstrumentTrackWith (InstrumentPlayer::xmlTypeName, "Inst"))
        for (auto* p : track->pluginList)
            if (dynamic_cast<InstrumentPlayer*> (p) != nullptr)
                p->showWindowExplicitly();
}

void MainComponent::addSynthTrack()
{
    addInstrumentTrackWith (te::FourOscPlugin::xmlTypeName, "Synth");
}

bool MainComponent::makeTestSession (const juce::File& folder, juce::String& report)
{
    return TestSession::make (engine, folder, report);
}

void MainComponent::refreshScriptActions()
{
    actions.removeWithPrefix ("script:");

    for (auto& f : Scripting::getScripts())
        actions.add ("script:" + f.getFileNameWithoutExtension(), "Scripts", f.getFileNameWithoutExtension(), {},
                     [this, f] { runScript (f); });
}

Assistant::Host MainComponent::assistantHost()
{
    Assistant::Host host;
    host.getEdit = [this] { return edit.get(); };
    host.actions = &actions;
    host.runAction = [this] (const juce::String& id) { actions.run (id); };
    host.scriptContext = [this]
    {
        Scripting::Context context;
        context.edit = edit.get();
        context.actions = &actions;
        context.selectedTracks = [this]
        {
            juce::Array<te::Track*> tracks;

            if (edit != nullptr)
                for (auto& id : editState.selectionTracks)
                    if (auto* t = te::findTrackForID (*edit, id))
                        tracks.add (t);

            return tracks;
        };
        context.status = [this] (const juce::String& s) { showStatus (s); };
        return context;
    };
    return host;
}

void MainComponent::runScript (const juce::File& file)
{
    Scripting::Context context;
    context.edit = edit.get();
    context.actions = &actions;
    context.selectedTracks = [this]
    {
        juce::Array<te::Track*> tracks;

        if (edit != nullptr)
            for (auto& id : editState.selectionTracks)
                if (auto* t = te::findTrackForID (*edit, id))
                    tracks.add (t);

        return tracks;
    };
    context.status = [this] (const juce::String& s) { showStatus (s); };

    if (auto error = Scripting::runFile (file, context); error.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Script: " + file.getFileNameWithoutExtension(), error);

    if (trackListPanel) trackListPanel->tracksChangedExternally();
}

void MainComponent::showNewCustomActionDialog()
{
    auto* dialog = new CustomActionDialog (actions);
    dialog->onSaved = [this] (const juce::File& f)
    {
        refreshScriptActions();
        showStatus ("Custom action \"" + f.getFileNameWithoutExtension() + "\" saved -- Options > Scripts, or give it a shortcut in Actions");
    };

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (dialog);
    o.dialogTitle = "New Custom Action";
    o.dialogBackgroundColour = PT::panelBg;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void MainComponent::testRenameFirstTrack (const juce::String& typed)
{
    std::function<juce::Label* (juce::Component&)> find = [&] (juce::Component& c) -> juce::Label*
    {
        if (auto* l = dynamic_cast<juce::Label*> (&c); l != nullptr && l->isEditableOnDoubleClick() && l->isShowing() == isShowing())
            return l;

        for (auto* child : c.getChildren())
            if (auto* l = find (*child))
                return l;

        return nullptr;
    };

    if (trackListPanel != nullptr)
        if (auto* label = find (*trackListPanel))
        {
            label->showEditor();

            if (auto* editor = label->getCurrentTextEditor())
            {
                if (typed.isEmpty())
                    editor->selectAll();   // (rename: with nothing typed -- the name selected, as a double-click leaves it)
                else
                    editor->setText (typed, false);
            }
        }
}

void MainComponent::testMouseDrag (int x1, int y1, int x2, int y2, bool release, bool doubleClick)
{
    // The deepest visible component there (getComponentAt wants the window on screen).
    juce::Component* target = this;

    for (juce::Point<int> p (x1, y1);;)
    {
        juce::Component* next = nullptr;

        for (int i = target->getNumChildComponents(); --i >= 0;)
            if (auto* child = target->getChildComponent (i); child->isVisible() && child->getBounds().contains (p))
            {
                next = child;
                break;
            }

        if (next == nullptr)
            break;

        p -= next->getPosition();
        target = next;
    }

    const auto log = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic_mouse.txt");

    if (target == nullptr || edit == nullptr)
    {
        log.appendText ("nothing at " + juce::String (x1) + "," + juce::String (y1) + juce::newLine);
        return;
    }

    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto from = target->getLocalPoint (this, juce::Point<float> ((float) x1, (float) y1));
    auto event = [&] (int x, int y, juce::ModifierKeys mods)
    {
        const auto p = target->getLocalPoint (this, juce::Point<float> ((float) x, (float) y));
        return juce::MouseEvent (source, p, mods, 1.0f, 0, 0, 0, 0, target, target, juce::Time::getCurrentTime(),
                                 from, juce::Time::getCurrentTime(), 1, false);
    };

    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    target->mouseMove (event (x1, y1, {}));
    target->mouseDown (event (x1, y1, left));

    for (int i = 1; i <= 10; ++i)
        target->mouseDrag (event (x1 + (x2 - x1) * i / 10, y1 + (y2 - y1) * i / 10, left));

    if (release)
        target->mouseUp (event (x2, y2, {}));

    if (doubleClick)
        target->mouseDoubleClick (event (x2, y2, left));

    juce::String r;
    r << "target " << target->getName() << " (" << typeid (*target).name() << ")" << juce::newLine
      << "selection " << juce::String (editState.timeSelection.getStart().inSeconds(), 3) << " - "
      << juce::String (editState.timeSelection.getEnd().inSeconds(), 3) << juce::newLine;

    if (auto* t = te::getAudioTracks (*edit).getFirst())
        for (auto* c : t->getClips())
            r << c->getName() << " at " << juce::String (c->getPosition().getStart().inSeconds(), 3)
              << (c->itemID == editState.selectedClipID ? " (selected)" : "") << juce::newLine;

    juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic_mouse.txt").appendText (r);
}

void MainComponent::testRulerDrag (int x1, int x2)
{
    if (rulerBar == nullptr)
        return;

    auto source = juce::Desktop::getInstance().getMainMouseSource();
    auto event = [&] (int x, juce::ModifierKeys mods)
    {
        const juce::Point<float> p ((float) x, 8.0f), from ((float) x1, 8.0f);
        return juce::MouseEvent (source, p, mods, 1.0f, 0, 0, 0, 0, rulerBar.get(), rulerBar.get(), juce::Time::getCurrentTime(),
                                 from, juce::Time::getCurrentTime(), 1, false);
    };

    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    rulerBar->mouseDown (event (x1, left));

    const int steps = juce::jmax (1, std::abs (x2 - x1) / 10);

    for (int i = 1; i < steps; ++i)
        rulerBar->mouseDrag (event (x1 + (x2 - x1) * i / steps, left));

    rulerBar->mouseDrag (event (x2, left));
    rulerBar->mouseUp (event (x2, {}));

    auto& t = edit->getTransport();
    showStatus ("loop " + juce::String (t.getLoopRange().getStart().inSeconds(), 3) + " - " + juce::String (t.getLoopRange().getEnd().inSeconds(), 3)
                + (t.looping.get() ? " (on)" : " (off)"));
    juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic_ruler.txt")
        .replaceWithText (juce::String (t.getLoopRange().getStart().inSeconds(), 3) + " " + juce::String (t.getLoopRange().getEnd().inSeconds(), 3)
                          + " " + juce::String ((int) t.looping.get()) + " playhead " + juce::String (t.getPosition().inSeconds(), 3));
}

void MainComponent::testRulerDoubleClick (int x)
{
    if (rulerBar == nullptr)
        return;

    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const juce::Point<float> p ((float) x, 8.0f);
    rulerBar->mouseDoubleClick (juce::MouseEvent (source, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0, 0, 0, 0,
                                                  rulerBar.get(), rulerBar.get(), juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 2, false));
    auto& t = edit->getTransport();
    juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic_ruler.txt")
        .replaceWithText (juce::String (t.getLoopRange().getStart().inSeconds(), 3) + " " + juce::String (t.getLoopRange().getEnd().inSeconds(), 3)
                          + " " + juce::String ((int) t.looping.get()));
}

juce::String MainComponent::testStartRecording()
{
    if (! edit) return "no session";

    auto* track = te::getAudioTracks (*edit).getFirst();

    if (track == nullptr)
        return "no audio track";

    auto& dm = engine.getDeviceManager();
    juce::String devices;

    if (auto* device = dm.deviceManager.getCurrentAudioDevice())
        devices << device->getTypeName() << " / " << device->getName() << ", ";

    devices << dm.getNumWaveInDevices() << " inputs: ";

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        devices << dm.getWaveInDevice (i)->getName() << (dm.getWaveInDevice (i)->isEnabled() ? "" : " (off)") << "; ";

    const auto wanted = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_TEST_INPUT", {});
    std::shared_ptr<te::MidiInputDevice> midi;

    if (wanted == "midi")
    {
        devices << dm.getNumMidiInDevices() << " MIDI inputs";

        if (dm.getNumMidiInDevices() > 0)
            midi = dm.getMidiInDevice (0);

        if (midi != nullptr)
            TrackInputs::setInput (*track, midi.get());
    }
    else if (wanted.isNotEmpty())
    {
        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (dm.getWaveInDevice (i)->getName().containsIgnoreCase (wanted))
                TrackInputs::setInput (*track, dm.getWaveInDevice (i));
    }
    else
    {
        TrackInputs::assignDefaultInput (*track);
    }

    clipsBeforeRecording.clear();

    for (auto* t : te::getAudioTracks (*edit))
        for (auto* c : t->getClips())
            clipsBeforeRecording.insert (c->itemID.toString());

    AtijEngine::setTrackArmed (*track, true);
    edit->setCountInMode (te::Edit::CountIn::none);   // (the shot comes sooner)
    edit->getTransport().setPosition (te::TimePosition::fromSeconds (2.0));
    edit->getTransport().record (false);
    devices << (edit->getTransport().isRecording() ? " -- recording" : " -- record() didn't start");

    // A little tune played into the MIDI input, as if from its keyboard.
    if (midi != nullptr)
        for (int i = 0; i < 8; ++i)
        {
            const int note = 60 + std::array<int, 8> { 0, 4, 7, 12, 7, 4, 2, 0 }[(size_t) i];
            juce::Timer::callAfterDelay (150 + i * 160, [midi, note] { midi->keyboardState.noteOn (1, note, 0.8f); });
            juce::Timer::callAfterDelay (150 + i * 160 + 120, [midi, note] { midi->keyboardState.noteOff (1, note, 0.0f); });
        }
    return TrackInputs::getInputName (*track) + " (" + devices + ")";
}

void MainComponent::testPrepareInputs()
{
    auto& dm = engine.getDeviceManager();

    if (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_TEST_INPUT", {}) == "midi" && dm.getNumMidiInDevices() == 0)
        dm.createVirtualMidiDevice ("ToneMatic Test MIDI");
}

void MainComponent::testStopRecording (bool keepTake)
{
    auto& dm = engine.getDeviceManager();

    for (int i = dm.getNumMidiInDevices(); --i >= 0;)
        if (auto device = dm.getMidiInDevice (i); device != nullptr && device->getName() == "ToneMatic Test MIDI")
            if (auto* v = dynamic_cast<te::VirtualMidiInputDevice*> (device.get()))
            {
                if (edit && edit->getTransport().isRecording())
                    edit->getTransport().stop (! keepTake, false);

                dm.deleteVirtualMidiDevice (*v);
            }

    if (edit && edit->getTransport().isRecording())
        edit->getTransport().stop (! keepTake, false);   // (the first: discard the take)

    // What the app's timer does after a take: the loop range, the selection.
    if (keepTake)
        juce::Timer::callAfterDelay (500, [sp = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (sp != nullptr)
                sp->openTakeFoldersForNewTakes();
        });
}

void MainComponent::testDropFile (const juce::File& file)
{
    if (trackListPanel != nullptr)
        trackListPanel->filesDropped ({ file.getFullPathName() }, TimelineMetrics::trackHeaderWidth() + 40, 5000);
}

void MainComponent::showNewTracksDialog()
{
    if (! edit) return;

    // The track types, grouped as in Logic's New Track sheet; a type's item ID is its addTracks type + 1.
    struct Kind { int type; const char* name; };
    const std::vector<std::pair<const char*, std::vector<Kind>>> groups =
    {
        { "Record", { { 0, "Audio" }, { 8, AmpPlayer::isAvailable() ? "Electric Guitar (tuner, AtiNAMatiC amp, EQ)" : "Electric Guitar (tuner, EQ)" },
                      { 9, AmpPlayer::isAvailable() ? "Bass Guitar (tuner, comp, AtiNAMatiC, EQ)" : "Bass Guitar (tuner, comp, EQ)" },
                      { 10, "Acoustic Guitar / Mic (tuner, comp, EQ, reverb)" }, { 5, "Vocal (Tune, de-ess, comp, EQ)" } } },
        { "Session Players & Drums", { { 7, "Drummer (plays itself: style, simple-complex, soft-loud)" },
                                       { 18, "Bass Player (plays the Chord track's chords)" },
                                       { 19, "Keyboard Player (plays the Chord track's chords)" },
                                       { 20, "Synth Player (pads, arps, synth bass from the chords)" }, { 4, "Drum Kit (patterns)" } } },
        { "Keys & Instruments", { { 11, "Piano (Studio Grand)" }, { 12, "Electric Piano" }, { 13, "Organ" }, { 14, "Bass (played on keys)" },
                                  { 15, "Strings" }, { 16, "Brass" }, { 17, "Synth (Surge XT)" },
                                  { 1, "Software Instrument (choose a sound)" }, { 2, "Synth (4OSC)" }, { 3, "Sampler" } } },
        { "Other", { { 6, "Aux (bus return)" } } },
    };
    juce::StringArray types;

    for (auto& [heading, kinds] : groups)
        for (auto& k : kinds)
            types.add (k.name);

    auto& settings = getSettings();

    auto* w = new juce::AlertWindow ("New Tracks", "Add one track or many at once.", juce::MessageBoxIconType::NoIcon);
    w->addComboBox ("type", types, "Type");

    if (auto* box = w->getComboBoxComponent ("type"))
    {
        box->clear (juce::dontSendNotification);

        for (auto& [heading, kinds] : groups)
        {
            box->addSectionHeading (heading);

            for (auto& k : kinds)
                box->addItem (k.name, k.type + 1);
        }

        box->setSelectedId (settings.getIntValue ("newTracksType", 0) + 1, juce::dontSendNotification);

        if (box->getSelectedId() == 0)
            box->setSelectedId (1, juce::dontSendNotification);
    }
    w->addTextEditor ("count", settings.getValue ("newTracksCount", "1"), "How many (1-64)");
    w->getTextEditor ("count")->setInputRestrictions (2, "0123456789");
    w->addTextEditor ("name", {}, "Name (optional: \"Vox\" -> Vox 1, Vox 2...)");
    w->addComboBox ("arm", { "No", "Yes" }, "Record-arm them (audio and instruments)");
    w->getComboBoxComponent ("arm")->setSelectedItemIndex (settings.getIntValue ("newTracksArm", 0));
    w->addButton ("Create", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<MainComponent> sp (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp] (int result)
    {
        if (sp == nullptr || result != 1)
            return;

        const int type = w->getComboBoxComponent ("type")->getSelectedId() - 1;
        const int count = juce::jlimit (1, 64, w->getTextEditorContents ("count").getIntValue());
        const bool arm = w->getComboBoxComponent ("arm")->getSelectedItemIndex() == 1;
        auto& s = sp->getSettings();
        s.setValue ("newTracksType", type);
        s.setValue ("newTracksCount", count);
        s.setValue ("newTracksArm", arm ? 1 : 0);
        sp->addTracks (type, count, w->getTextEditorContents ("name").trim(), arm);
    }), true);

    focusAlertTextField (*w, "count");
}

void MainComponent::addTracks (int type, int count, const juce::String& name, bool arm)
{
    if (! edit) return;

    edit->getUndoManager().beginNewTransaction ("New Tracks");
    const auto before = te::getAudioTracks (*edit);
    const auto previousSelection = editState.selectionTracks;
    editState.selectionTracks.clearQuick();   // (an aux made here shouldn't get sends from whatever was selected)

    for (int i = 0; i < count; ++i)
    {
        switch (type)
        {
            case 0:  addTrack(); break;
            case 1:  addInstrumentTrackWith (InstrumentPlayer::xmlTypeName, "Inst"); break;
            case 2:  addInstrumentTrackWith (te::FourOscPlugin::xmlTypeName, "Synth"); break;
            case 3:  addInstrumentTrackWith (SamplerPlayer::xmlTypeName, "Sampler"); break;
            case 4:  addDrumTrack(); break;
            case 5:  addVocalTrack(); break;
            case 6:  addAuxTrack(); editState.selectionTracks.clearQuick(); break;
            case 7:  Drummer::addDrummerTrack (*edit, edit->getTransport().getPosition()); break;
            case 18: SessionPlayers::addTrack (*edit, SessionPlayers::Player::bass, edit->getTransport().getPosition()); break;
            case 19: SessionPlayers::addTrack (*edit, SessionPlayers::Player::keys, edit->getTransport().getPosition()); break;
            case 20: SessionPlayers::addTrack (*edit, SessionPlayers::Player::synth, edit->getTransport().getPosition()); break;
            default: addPatchTrack (type); break;
        }
    }

    // The new ones, in order: named and armed as asked.
    juce::Array<te::AudioTrack*> added;

    for (auto* t : te::getAudioTracks (*edit))
        if (! before.contains (t))
            added.add (t);

    for (int i = 0; i < added.size(); ++i)
    {
        if (type != 0)   // (audio tracks got it in addTrack)
            PluginHosting::applyDefaultChain (*added[i]);

        if (name.isNotEmpty())
            added[i]->setName (added.size() == 1 ? name : name + " " + juce::String (i + 1));

        if (arm && type != 6 && TrackInputs::getInput (*added[i]) != nullptr)
            AtijEngine::setTrackArmed (*added[i], true);
    }

    if (added.isEmpty())
        editState.selectionTracks = previousSelection;

    // One instrument or sampler: its window, to pick a sound (as the single
    // New Instrument / Sampler Track items do). Several: none -- a wall of windows.
    if (added.size() == 1 && (type == 1 || type == 3 || type >= 11) && isTimerRunning())   // (the app, not a headless test)
        for (auto* p : added.getFirst()->pluginList)
            if (p->isSynth())
            {
                p->showWindowExplicitly();
                break;
            }

    // A guitar or bass: the amp, to pick a tone.
    if (added.size() == 1 && (type == 8 || type == 9) && isTimerRunning())
        for (auto* p : added.getFirst()->pluginList)
            if (AmpPlayer::isAmp (*p))
            {
                p->showWindowExplicitly();
                break;
            }

    if (trackListPanel) trackListPanel->tracksChangedExternally();
    showStatus (juce::String (added.size()) + (added.size() == 1 ? " track added" : " tracks added"));
}

void MainComponent::addAuxTrack()
{
    if (! edit) return;

    // The tracks to send from: the selected ones, before the new track shifts the list.
    juce::Array<te::Track*> sources;

    for (auto* t : TrackStacks::getMixerTracks (*edit))
        if (editState.selectionTracks.contains (t->itemID) || (editState.selectionTracks.isEmpty() && t->itemID == editState.selectedTrackID))
            sources.add (t);

    edit->getUndoManager().beginNewTransaction ("New Aux Track");
    auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size());

    if (track == nullptr)
        return;

    juce::StringArray names;

    for (auto* t : te::getAllTracks (*edit))
        names.add (t->getName());

    int n = 1;
    while (names.contains ("Aux " + juce::String (n)))
        ++n;

    track->setName ("Aux " + juce::String (n));

    if (Routing::getOrCreateReceiveBus (*track) < 0)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "New Aux Track",
                                                "Every bus is in use, so the aux track has no input yet.");
        return;
    }

    int sends = 0;

    for (auto* source : sources)
        if (source != track && ! Routing::feeds (*track, *source) && Routing::addSend (*source, *track, false) != nullptr)
            ++sends;

    editState.selectedTrackID = track->itemID;
    editState.selectionTracks.clearQuick();
    editState.selectionTracks.add (track->itemID);
    showStatus (track->getName() + ": an aux track" + (sends > 0 ? ", with sends from " + juce::String (sends) + " track" + (sends == 1 ? "" : "s")
                                                               : juce::String (" -- send to it from any track's insert menu")));
}

// The selected tracks (or every track): "#" in the new name is a running
// number from Start at; then Find is replaced with Replace. One undo step.
juce::PopupMenu MainComponent::getPanLawMenu()
{
    juce::PopupMenu menu;

    if (edit == nullptr)
        return menu;

    const int current = edit->state.getProperty ("tonematicPanLaw", (int) te::getDefaultPanLaw());
    const auto choices = te::getPanLawChoices (false);
    const char* notes[] = { " (centre at full level -- ToneMatic's default)", " (Pro Tools)", " (Logic)", "", "" };

    for (int i = 0; i < choices.size(); ++i)
        menu.addItem (choices[i] + notes[i], true, current == i, [this, i] { applyPanLaw (i, true); });

    return menu;
}

void MainComponent::applyPanLaw (int law, bool undoable)
{
    if (edit == nullptr || law < 0 || law > 4)
        return;

    if (undoable)
        edit->getUndoManager().beginNewTransaction ("Pan Law");

    auto* um = undoable ? &edit->getUndoManager() : nullptr;
    edit->state.setProperty ("tonematicPanLaw", law, um);
    te::setDefaultPanLaw ((te::PanLaw) law);   // new tracks too

    for (auto* p : te::getAllPlugins (*edit, false))
        if (auto* vp = dynamic_cast<te::VolumeAndPanPlugin*> (p))
            vp->panLaw.setValue (law, um);

    if (auto vp = edit->getMasterVolumePlugin())
        vp->panLaw.setValue (law, um);
}

juce::PopupMenu MainComponent::getRecordingMenu()
{
    if (edit == nullptr)
        return {};

    return RecordingOptions::createMenu (*edit, [this] (const juce::String& s) { showStatus (s); });
}

juce::PopupMenu MainComponent::getMidiRecordingMenu()
{
    juce::PopupMenu menu;
    auto inputs = engine.getDeviceManager().getMidiInDevices();

    if (inputs.empty())
    {
        menu.addItem (-1, "No MIDI inputs", false);
        return menu;
    }

    auto& first = *inputs.front();
    auto forAll = [this] (std::function<void (te::MidiInputDevice&)> change)
    {
        return [this, change]
        {
            for (auto& d : engine.getDeviceManager().getMidiInDevices())
            {
                change (*d);
                d->saveProps();
            }
        };
    };

    menu.addSectionHeader ("Recording over a MIDI clip");
    menu.addItem ("Merge into the clip there (overdub)", true, first.mergeRecordings && ! first.replaceExistingClips,
                  forAll ([] (te::MidiInputDevice& d) { d.mergeRecordings = true; d.replaceExistingClips = false; }));
    menu.addItem ("Replace what's there", true, first.replaceExistingClips,
                  forAll ([] (te::MidiInputDevice& d) { d.mergeRecordings = false; d.replaceExistingClips = true; }));
    menu.addItem ("New take each pass", true, ! first.mergeRecordings && ! first.replaceExistingClips,
                  forAll ([] (te::MidiInputDevice& d) { d.mergeRecordings = false; d.replaceExistingClips = false; }));

    juce::PopupMenu quantise;
    const std::pair<const char*, const char*> grid[] = { { "Off", "(none)" }, { "1/4", "1 beat" }, { "1/8", "1/2 beat" }, { "1/8 T", "1/3 beat" },
                                                         { "1/16", "1/4 beat" }, { "1/16 T", "1/6 beat" }, { "1/32", "1/8 beat" } };
    const auto current = first.quantisation.getType (false);

    for (auto& [label, type] : grid)
    {
        juce::String t (type);
        quantise.addItem (label, true, current == t || (t == "(none)" && current.isEmpty()),
                          forAll ([t] (te::MidiInputDevice& d) { d.quantisation.setType (t); }));
    }

    menu.addSubMenu ("Input Quantize (notes land on the grid as they're recorded)", quantise);
    return menu;
}

void MainComponent::batchRenameTracks()
{
    if (! edit) return;

    auto* w = new juce::AlertWindow ("Rename Tracks",
                                     editState.selectionTracks.isEmpty() ? "Every track" : juce::String (editState.selectionTracks.size()) + " selected tracks",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", "", "New name (# = number; empty keeps names)");
    w->addTextEditor ("start", "1", "Start at");
    w->addTextEditor ("find", "", "Find");
    w->addTextEditor ("replace", "", "Replace with");
    w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<MainComponent> sp (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp] (int result)
    {
        if (sp == nullptr || result != 1 || sp->edit == nullptr)
            return;

        const auto pattern = w->getTextEditorContents ("name").trim();
        const auto find = w->getTextEditorContents ("find");
        const auto replace = w->getTextEditorContents ("replace");
        int number = w->getTextEditorContents ("start").getIntValue();
        sp->edit->getUndoManager().beginNewTransaction ("Rename Tracks");
        int renamed = 0;

        for (auto* t : TrackStacks::getMixerTracks (*sp->edit))
        {
            if (! sp->editState.selectionTracks.isEmpty() && ! sp->editState.selectionTracks.contains (t->itemID))
                continue;

            auto name = pattern.isEmpty() ? t->getName() : pattern.replace ("#", juce::String (number++));

            if (find.isNotEmpty())
                name = name.replace (find, replace);

            if (name.isNotEmpty() && name != t->getName())
            {
                t->setName (name);
                ++renamed;
            }
        }

        sp->showStatus (juce::String (renamed) + (renamed == 1 ? " track renamed" : " tracks renamed"));
    }), true);

    focusAlertTextField (*w, "name");
}

// Edit > Rename Clips (batch): the clips on the picked tracks (or every clip), and optionally their files.
void MainComponent::batchRenameClips()
{
    if (! edit) return;

    auto* w = new juce::AlertWindow ("Rename Clips",
                                     editState.selectionTracks.isEmpty() ? "Every clip in the session" : "The clips on " + juce::String (editState.selectionTracks.size()) + " selected tracks",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", "", "New name (# = number; empty keeps names)");
    w->addTextEditor ("start", "1", "Start at");
    w->addTextEditor ("find", "", "Find");
    w->addTextEditor ("replace", "", "Replace with");
    w->addComboBox ("files", { "Clip names only", "Clip names and their audio files (can't be undone)" }, "Files");
    w->getComboBoxComponent ("files")->setSelectedItemIndex (0);
    w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<MainComponent> sp (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp] (int result)
    {
        if (sp == nullptr || result != 1 || sp->edit == nullptr)
            return;

        juce::Array<te::Clip*> clips;

        for (auto* t : te::getAudioTracks (*sp->edit))
            if (sp->editState.selectionTracks.isEmpty() || sp->editState.selectionTracks.contains (t->itemID))
                for (auto* c : t->getClips())
                    clips.add (c);

        const auto r = ClipRename::rename (clips, w->getTextEditorContents ("name").trim(), w->getTextEditorContents ("start").getIntValue(),
                                           w->getTextEditorContents ("find"), w->getTextEditorContents ("replace"),
                                           w->getComboBoxComponent ("files")->getSelectedItemIndex() == 1, sp->currentEditFile);

        sp->showStatus (juce::String (r.clips) + " clip(s) renamed" + (r.files > 0 ? ", " + juce::String (r.files) + " file(s)" : juce::String())
                        + (r.skipped.isEmpty() ? juce::String() : " (" + juce::String (r.skipped.size()) + " file(s) left: shared, warped or outside the session folder)"));
    }), true);

    focusAlertTextField (*w, "name");
}

void MainComponent::addVocalTrack()
{
    if (! edit) return;

    auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size());

    if (track == nullptr)
        return;

    juce::StringArray names;

    for (auto* t : te::getAudioTracks (*edit))
        names.add (t->getName());

    int n = 1;
    while (names.contains ("Vocal " + juce::String (n)))
        ++n;

    track->setName ("Vocal " + juce::String (n));
    TrackInputs::assignDefaultInput (*track);

    auto& cache = edit->getPluginCache();
    auto insert = [track] (te::Plugin::Ptr p, bool enabled)
    {
        if (p == nullptr)
            return;

        p->setEnabled (enabled);
        track->pluginList.insertPlugin (p, track->pluginList.indexOf (track->getVolumePlugin()), nullptr);
    };

    if (auto tune = cache.createNewPlugin (PitchCorrectPlugin::xmlTypeName, {}))
    {
        if (auto* t = dynamic_cast<PitchCorrectPlugin*> (tune.get()))
            t->speed->setParameter (60.0f, juce::dontSendNotification);   // natural, not robotic

        insert (tune, true);
    }

    insert (cache.createNewPlugin (AirwindowsPlugin::createState ("DeEss")), true);
    insert (cache.createNewPlugin (te::CompressorPlugin::xmlTypeName, {}), true);
    insert (cache.createNewPlugin (te::EqualiserPlugin::xmlTypeName, {}), true);
    insert (cache.createNewPlugin (DoublerPlugin::xmlTypeName, {}), false);
    insert (cache.createNewPlugin (HarmonyPlugin::xmlTypeName, {}), false);

    editState.selectedTrackID = track->itemID;
    if (trackListPanel) trackListPanel->tracksChangedExternally();
}

void MainComponent::addSamplerTrack()
{
    if (auto* track = addInstrumentTrackWith (SamplerPlayer::xmlTypeName, "Sampler"))
        for (auto* p : track->pluginList)
            if (dynamic_cast<SamplerPlayer*> (p) != nullptr)
                p->showWindowExplicitly();
}

te::AudioTrack* MainComponent::addInstrumentTrackWith (const juce::String& xmlType, const juce::String& baseName)
{
    if (! edit) return nullptr;

    auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size());

    if (track == nullptr)
        return nullptr;

    // "Inst 1", "Inst 2"... -- the next number not already used.
    juce::StringArray names;

    for (auto* t : te::getAudioTracks (*edit))
        names.add (t->getName());

    int n = 1;
    while (names.contains (baseName + " " + juce::String (n)))
        ++n;

    track->setName (baseName + " " + juce::String (n));

    if (auto synth = edit->getPluginCache().createNewPlugin (xmlType, {}))
        track->pluginList.insertPlugin (synth, track->pluginList.indexOf (track->getVolumePlugin()), nullptr);

    auto& dm = engine.getDeviceManager();

    if (dm.getNumMidiInDevices() > 0)
        if (auto midiIn = dm.getMidiInDevice (0))
            TrackInputs::setInput (*track, midiIn.get());

    editState.selectedTrackID = track->itemID;
    if (trackListPanel) trackListPanel->tracksChangedExternally();
    return track;
}

void MainComponent::addDrumTrack()
{
    if (! edit) return;

    auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size());

    if (track == nullptr)
        return;

    juce::StringArray names;

    for (auto* t : te::getAudioTracks (*edit))
        names.add (t->getName());

    int n = 1;
    while (names.contains ("Drums " + juce::String (n)))
        ++n;

    track->setName ("Drums " + juce::String (n));

    if (auto kit = DrumKit::createSampler (*edit))
        track->pluginList.insertPlugin (kit, track->pluginList.indexOf (track->getVolumePlugin()), nullptr);

    auto& dm = engine.getDeviceManager();

    if (dm.getNumMidiInDevices() > 0)
        if (auto midiIn = dm.getMidiInDevice (0))
            TrackInputs::setInput (*track, midiIn.get());

    editState.selectedTrackID = track->itemID;

    // A one-bar pattern from the bar the playhead is in, open in the step
    // sequencer.
    auto& ts = edit->tempoSequence;
    auto pos = edit->getTransport().getPosition();
    auto& sig = ts.getTimeSigAt (pos);
    auto barBeats = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
    auto playheadBar = ts.toBarsAndBeats (pos);
    auto start = ts.toTime (te::tempo::BarsAndBeats { playheadBar.bars, {} });

    if (auto clip = track->insertMIDIClip ("Pattern", { start, ts.toTime (ts.toBeats (start) + te::BeatDuration::fromBeats (barBeats)) }, nullptr))
    {
        editState.selectedClipID = clip->itemID;
        StepSequencer::open (*clip);
    }

    if (trackListPanel) trackListPanel->tracksChangedExternally();
}

te::AudioTrack* MainComponent::addPatchTrack (int type)
{
    if (! edit) return nullptr;

    auto& cache = edit->getPluginCache();
    auto insert = [] (te::AudioTrack& track, te::Plugin::Ptr p, bool enabled = true)
    {
        if (p == nullptr)
            return;

        p->setEnabled (enabled);
        track.pluginList.insertPlugin (p, track.pluginList.indexOf (track.getVolumePlugin()), nullptr);
    };

    // A recorded instrument: an audio track on the default input.
    auto audioTrack = [this] (const juce::String& base) -> te::AudioTrack*
    {
        auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size());

        if (track == nullptr)
            return nullptr;

        juce::StringArray names;

        for (auto* t : te::getAudioTracks (*edit))
            names.add (t->getName());

        int n = 1;
        while (names.contains (base + " " + juce::String (n)))
            ++n;

        track->setName (base + " " + juce::String (n));
        TrackInputs::assignDefaultInput (*track);
        editState.selectedTrackID = track->itemID;
        return track;
    };

    // A sound from ToneMatic Instruments, with a little room: the Sound
    // Library's sampled one when it's downloaded, else the General MIDI
    // program (from MuseScore General when that's there).
    auto instrument = [this] (const juce::String& base, int program, float room, const char* sampled = nullptr) -> te::AudioTrack*
    {
        auto* track = addInstrumentTrackWith (InstrumentPlayer::xmlTypeName, base);

        if (track != nullptr)
            for (auto* p : track->pluginList)
                if (auto* player = dynamic_cast<InstrumentPlayer*> (p))
                {
                    auto* library = sampled != nullptr ? SoundLibrary::find (sampled) : nullptr;
                    auto* gm = SoundLibrary::find ("MuseScore General");

                    if (library != nullptr && SoundLibrary::isInstalled (*library))
                        player->loadSound (SoundLibrary::getFile (*library), library->family);
                    else if (gm != nullptr && SoundLibrary::isInstalled (*gm))
                        player->loadSound (SoundLibrary::getFile (*gm), {}, 0, program);
                    else
                        player->choosePreset (0, program);

                    player->room->setParameter (room, juce::dontSendNotification);
                }

        return track;
    };

    te::AudioTrack* track = nullptr;

    switch (type)
    {
        case 8:   // Electric Guitar: tuner, amp, EQ (Logic's guitar patch)
        case 9:   // Bass Guitar: tuner, compressor, amp, EQ
        {
            if ((track = audioTrack (type == 8 ? "Guitar" : "Bass")) == nullptr)
                break;

            insert (*track, cache.createNewPlugin (TunerPlugin::xmlTypeName, {}));

            if (type == 9)
                insert (*track, cache.createNewPlugin (te::CompressorPlugin::xmlTypeName, {}));

            insert (*track, AmpPlayer::create (*edit));
            insert (*track, cache.createNewPlugin (te::EqualiserPlugin::xmlTypeName, {}));
            break;
        }

        case 10:  // Acoustic Guitar, or any mic'd instrument
        {
            if ((track = audioTrack ("Acoustic")) == nullptr)
                break;

            insert (*track, cache.createNewPlugin (TunerPlugin::xmlTypeName, {}));
            insert (*track, cache.createNewPlugin (te::CompressorPlugin::xmlTypeName, {}));
            insert (*track, cache.createNewPlugin (te::EqualiserPlugin::xmlTypeName, {}));
            insert (*track, cache.createNewPlugin (te::ReverbPlugin::xmlTypeName, {}), false);
            break;
        }

        case 11: track = instrument ("Piano", 0, 0.25f, "YDP Grand Piano"); break;   // Acoustic Grand
        case 12: track = instrument ("E-Piano", 4, 0.2f); break;                     // Electric Piano 1
        case 13: track = instrument ("Organ", 16, 0.2f, "Drawbar Organ"); break;     // Drawbar Organ
        case 14: track = instrument ("Bass", 33, 0.0f, "Finger Bass YR"); break;     // Fingered Bass
        case 15: track = instrument ("Strings", 48, 0.35f); break;   // String Ensemble
        case 16: track = instrument ("Brass", 61, 0.25f); break;     // Brass Section

        case 17:  // Synth: Surge XT when it's installed, else the built-in 4OSC
        {
            juce::PluginDescription surge;

            for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
                if (d.isInstrument && d.name.startsWithIgnoreCase ("Surge XT") && ! d.name.containsIgnoreCase ("effects"))
                {
                    surge = d;
                    break;
                }

            if (surge.name.isNotEmpty())
                if (auto plugin = PluginHosting::createExternal (*edit, surge))
                    if ((track = addInstrumentTrackWith (te::FourOscPlugin::xmlTypeName, "Synth")) != nullptr)
                    {
                        // The 4OSC out, Surge in.
                        for (auto* p : track->pluginList)
                            if (dynamic_cast<te::FourOscPlugin*> (p) != nullptr)
                            {
                                p->deleteFromParent();
                                break;
                            }

                        insert (*track, plugin);
                    }

            if (track == nullptr)
                track = addInstrumentTrackWith (te::FourOscPlugin::xmlTypeName, "Synth");

            break;
        }

        default: break;
    }

    if (trackListPanel) trackListPanel->tracksChangedExternally();
    return track;
}

std::pair<double, double> MainComponent::getChordSpan (te::Edit& e)
{
    auto chords = ChordTrack::getChords (e);

    if (chords.empty())
        return { 0.0, 0.0 };

    auto& ts = e.tempoSequence;
    auto lastTime = ts.toTime (te::BeatPosition::fromBeats (chords.back().beat));
    auto& sig = ts.getTimeSigAt (lastTime);
    auto barBeats = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
    return { chords.front().beat, chords.back().beat + barBeats };
}

void MainComponent::addChordAtPlayhead()
{
    if (rulerBar != nullptr)
        rulerBar->addChordAtPlayhead();
}

void MainComponent::detectChordsFromSelectedClip()
{
    if (edit == nullptr)
        return;

    auto* clip = dynamic_cast<te::MidiClip*> (AtijEdit::findSelectedClip (*edit, editState));

    if (clip == nullptr)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Detect Chords",
                                                "Select a MIDI clip first -- its chords go into the Chords ruler.");
        return;
    }

    if (ChordTrack::detectFromClip (*clip) == 0)
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Detect Chords",
                                                "No chords found in \"" + clip->getName() + "\".");
}

void MainComponent::createMidiFromChords (int pattern)
{
    if (edit == nullptr)
        return;

    auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID));
    auto& ts = edit->tempoSequence;
    auto [start, end] = getChordSpan (*edit);

    if (! editState.timeSelection.isEmpty())
    {
        start = ts.toBeats (editState.timeSelection.getStart()).inBeats();
        end = ts.toBeats (editState.timeSelection.getEnd()).inBeats();
    }

    if (track == nullptr || end <= start)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Chords to MIDI",
                                                track == nullptr ? "Select the track to write the chords on (an instrument track)."
                                                                 : "Add some chords in the Chords ruler first.");
        return;
    }

    if (auto* clip = ChordTrack::createClipFromChords (*track, start, end, (ChordTrack::Pattern) pattern, true))
        editState.selectedClipID = clip->itemID;
    else
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Chords to MIDI",
                                                "There are no chords in that range.");
}

te::Plugin* MainComponent::addAmpTrack()
{
    if (! edit || ! AmpPlayer::isAvailable()) return nullptr;

    auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size());

    if (track == nullptr)
        return nullptr;

    juce::StringArray names;

    for (auto* t : te::getAudioTracks (*edit))
        names.add (t->getName());

    int n = 1;
    while (names.contains ("Amp " + juce::String (n)))
        ++n;

    track->setName ("Amp " + juce::String (n));
    auto amp = AmpPlayer::create (*edit);

    if (amp != nullptr)
        track->pluginList.insertPlugin (amp, track->pluginList.indexOf (track->getVolumePlugin()), nullptr);

    editState.selectedTrackID = track->itemID;
    if (trackListPanel) trackListPanel->tracksChangedExternally();
    return amp.get();
}

void MainComponent::openTone3000()
{
    if (edit == nullptr)
        return;

    // The selected track's player, if it has one.
    te::Plugin* target = nullptr;

    if (auto* t = te::findTrackForID (*edit, editState.selectedTrackID))
        for (auto* p : t->pluginList)
            if (AmpPlayer::isAmp (*p))
                target = p;

    AmpPlayer::openBrowser (*edit, target, [this] { return addAmpTrack(); });
}

void MainComponent::openStepSequencer()
{
    if (edit == nullptr)
        return;

    if (auto* clip = dynamic_cast<te::MidiClip*> (AtijEdit::findSelectedClip (*edit, editState)))
        StepSequencer::open (*clip);
}

void MainComponent::autoRouteInputs()
{
    if (! edit) return;
    edit->getUndoManager().beginNewTransaction ("Auto-Route Inputs");
    auto failures = AtijEngine::routeAllInputsToNewTracks (*edit);
    if (trackListPanel) trackListPanel->tracksChangedExternally();

    if (! failures.isEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Auto-Route Inputs",
                                                "Some inputs couldn't be given a track:\n\n" + failures.joinIntoString ("\n"));
}

void MainComponent::importAudio()
{
    if (! edit) return;

    activeChooser = std::make_shared<juce::FileChooser> ("Import Audio",
                                                           juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           SessionFiles::getImportWildcard (engine));

    activeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                                [this] (const juce::FileChooser& fc)
    {
        juce::StringArray errors;
        auto start = edit->getTransport().getPosition().inSeconds();

        for (auto& f : fc.getResults())
        {
            auto* track = AtijEngine::getOrAddAudioTrack (*edit, (int) te::getAudioTracks (*edit).size());
            track->setName (f.getFileNameWithoutExtension());

            if (auto error = SessionFiles::importAudio (*track, f, start); error.isNotEmpty())
            {
                edit->deleteTrack (track);
                errors.add (error);
            }
        }

        if (trackListPanel) trackListPanel->tracksChangedExternally();

        if (! errors.isEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "Import Audio", errors.joinIntoString ("\n"));
    });
}

void MainComponent::bounceToDisk()
{
    if (! edit) return;

    auto range = editState.timeSelection.isEmpty()
                    ? te::TimeRange (te::TimePosition(), te::TimePosition() + edit->getLength())
                    : editState.timeSelection;

    if (range.getLength().inSeconds() <= 0.0)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce to Disk",
                                                "There's nothing to bounce -- the session has no clips yet.");
        return;
    }

    auto defaultFile = currentEditFile.getParentDirectory()
                                      .getChildFile ("Bounced Files")
                                      .getChildFile (currentEditFile.getFileNameWithoutExtension() + ".wav");

    if (isUntitled())
        defaultFile = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Bounce.wav");

    defaultFile.getParentDirectory().createDirectory();

    activeChooser = std::make_shared<juce::FileChooser> ("Bounce to Disk", defaultFile, "*.wav");

    activeChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                [this, range] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();

        if (f == juce::File())
            return;

        f = f.withFileExtension (".wav");

        // Only what you'd hear on playback: Renderer::renderToFile treats
        // every track it's given as wanted, ignoring mute/solo -- a bounce
        // with every track muted came out identical to one with none
        // muted. So leave out the audio tracks Tracktion's own mute/solo
        // logic says shouldn't play (non-audio tracks -- tempo, markers,
        // master -- always go in).
        juce::BigInteger allTracks;
        auto tracks = te::getAllTracks (*edit);

        for (int i = 0; i < tracks.size(); ++i)
            if (dynamic_cast<te::AudioTrack*> (tracks[i]) == nullptr || tracks[i]->shouldBePlayed())
                allTracks.setBit (i);

        // Synchronous (useThread = false): renders much faster than real
        // time, and keeps the Edit from being edited mid-render.
        const bool wasModified = edit->hasChangedSinceSaved();

        auto ok = Export::renderMix (*edit, f, range, allTracks);

        // Rendering switches plugins off and on again, which the Edit
        // records as a change -- a bounce shouldn't make a saved session
        // ask "save changes?". The Edit marks itself changed from a short
        // timer, so clear it once that has fired.
        if (! wasModified)
            juce::Timer::callAfterDelay (600, [this, sp = juce::Component::SafePointer<MainComponent> (this),
                                               editPtr = edit.get()]
            {
                if (sp != nullptr && edit.get() == editPtr)
                    edit->resetChangedStatus();
            });

        if (ok && f.existsAsFile())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce to Disk",
                                                    "Bounced to " + f.getFullPathName());
        else
            // Tracktion deliberately writes no file when the render is
            // completely silent -- by far the likeliest reason to get here.
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Bounce to Disk",
                                                    "No file was written: the bounced section came out completely "
                                                    "silent. Check that the tracks you want aren't muted (or that "
                                                    "another track isn't soloed) and that there are clips in the range.");
    });
}

void MainComponent::deleteSelectedTrack()
{
    if (trackListPanel) trackListPanel->deleteSelectedTrack();
}

juce::PopupMenu MainComponent::getGroupsMenu (int idBase)
{
    juce::PopupMenu menu;
    menu.addItem (idBase, "New Group...");

    if (! edit)
        return menu;

    auto groups = TrackGroups::getGroups (*edit);

    if (! groups.isEmpty())
        menu.addSeparator();

    for (int i = 0; i < groups.size(); ++i)
    {
        auto& g = groups.getReference (i);
        juce::PopupMenu one;
        one.addItem (idBase + 100 + i * 4, "Active (linked)", true, (bool) g[TrackGroups::activeProp]);
        one.addItem (idBase + 100 + i * 4 + 1, "Edit Group...");
        one.addItem (idBase + 100 + i * 4 + 2, "Delete Group");

        juce::StringArray links;
        if ((bool) g[TrackGroups::volumeProp]) links.add ("volume");
        if ((bool) g[TrackGroups::muteProp])   links.add ("mute");
        if ((bool) g[TrackGroups::soloProp])   links.add ("solo");
        if ((bool) g.getProperty (TrackGroups::editProp, true)) links.add ("edit");

        menu.addSubMenu (TrackGroups::getLetter (*edit, g) + "  " + g[TrackGroups::nameProp].toString()
                           + "   (" + links.joinIntoString (", ") + ")", one);
    }

    return menu;
}

void MainComponent::groupsMenuItemChosen (int offset)
{
    if (! edit)
        return;

    if (offset == 0)
    {
        juce::Array<te::Track*> preselected;

        if (auto* t = te::findTrackForID (*edit, editState.selectedTrackID))
            preselected.add (t);

        GroupDialog::show (*edit, {}, preselected);
        return;
    }

    auto groups = TrackGroups::getGroups (*edit);
    auto index = (offset - 100) / 4, action = (offset - 100) % 4;

    if (offset < 100 || ! juce::isPositiveAndBelow (index, groups.size()))
        return;

    auto g = groups[index];
    edit->getUndoManager().beginNewTransaction ("Group");

    if (action == 0)
        g.setProperty (TrackGroups::activeProp, ! (bool) g[TrackGroups::activeProp], &edit->getUndoManager());
    else if (action == 1)
        GroupDialog::show (*edit, g, {});
    else if (action == 2)
        TrackGroups::deleteGroup (*edit, g);
}

void MainComponent::showExportDialog (int defaultLevel)
{
    if (edit == nullptr)
        return;

    auto folder = isUntitled() ? juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                               : currentEditFile.getParentDirectory().getChildFile ("Bounced Files");
    Export::Dialog::show (*edit, editState.timeSelection, folder,
                          isUntitled() ? juce::String ("Untitled") : currentEditFile.getFileNameWithoutExtension(), defaultLevel);
}

void MainComponent::saveSessionAsTemplate()
{
    if (edit == nullptr)
        return;

    auto* w = new juce::AlertWindow ("Save Session as Template",
                                     "Tracks, inserts, sends, groups, tempo and markers -- without the recordings.\nTemplate name:",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", currentEditFile.getFileNameWithoutExtension());
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<MainComponent> sp (this);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp] (int r)
    {
        auto name = w->getTextEditorContents ("name").trim();

        if (r == 1 && sp != nullptr && sp->edit != nullptr && name.isNotEmpty())
            if (auto result = Templates::saveSession (*sp->edit, name); result.failed())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Template", result.getErrorMessage());
    }), true);

    focusAlertTextField (*w, "name");
}

void MainComponent::newSessionFromTemplate (int index)
{
    auto templateFile = Templates::list (false)[index];

    if (! templateFile.existsAsFile())
        return;

    if (edit != nullptr && edit->hasChangedSinceSaved())
    {
        runAfterConfirmingUnsavedChanges ([this, index]
        {
            edit->resetChangedStatus();
            newSessionFromTemplate (index);
        });
        return;
    }

    activeChooser = std::make_shared<juce::FileChooser> ("New Session from \"" + templateFile.getFileNameWithoutExtension() + "\"",
                                                           juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                           "*.tracktionedit");

    activeChooser->launchAsync (juce::FileBrowserComponent::saveMode, [this, templateFile] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();

        if (f == juce::File())
            return;

        f = f.withFileExtension (".tracktionedit");

        if (auto result = Templates::createSession (templateFile, f); result.failed())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Template", result.getErrorMessage());
        else
            loadEdit (f);
    });
}

void MainComponent::newTrackFromTemplate (int index)
{
    auto templateFile = Templates::list (true)[index];

    if (edit == nullptr || ! templateFile.existsAsFile())
        return;

    edit->getUndoManager().beginNewTransaction ("New Track from Template");
    Templates::insertTrack (*edit, templateFile, te::findTrackForID (*edit, editState.selectedTrackID));
    if (trackListPanel) trackListPanel->tracksChangedExternally();
}

// Logic's Create Track Stack: every picked track (Ctrl/Shift+click their
// names) into one new stack -- summing (a bus with its own inserts and fader,
// Reaper's folders) or a folder (organised, with a VCA fader).
void MainComponent::stackSelectedTracks (bool summing)
{
    if (! edit) return;

    auto tracks = TrackStacks::getTracks (*edit, editState.getSelectedTrackIDs());

    if (tracks.isEmpty())
        return;

    edit->getUndoManager().beginNewTransaction (summing ? "New Summing Stack" : "New Folder Stack");
    AtijEngine::freezeTrackNames (*edit);

    if (auto* stack = TrackStacks::createStackFrom (tracks, summing))
        showStatus ("Made " + stack->getName() + " (" + juce::String (tracks.size()) + (tracks.size() == 1 ? " track)" : " tracks)"));

    if (trackListPanel) trackListPanel->tracksChangedExternally();
}

void MainComponent::unstackSelectedTracks()
{
    if (! edit) return;

    auto tracks = TrackStacks::getTracks (*edit, editState.getSelectedTrackIDs());
    edit->getUndoManager().beginNewTransaction ("Remove from Stack");

    for (int i = tracks.size(); --i >= 0;)   // (each lands just after its stack: last first keeps their order)
        TrackStacks::removeFromStack (*tracks[i]);

    if (trackListPanel) trackListPanel->tracksChangedExternally();
}

// The Mix window on its own (a second screen): the same MixPanel, moved into a
// window of its own. Keys it doesn't use go to the session's shortcuts; closing it
// puts the mixer back in the main window.
class MixFloatingWindow : public juce::DocumentWindow
{
public:
    MixFloatingWindow (juce::Component& content, std::function<bool (const juce::KeyPress&)> keys, std::function<void()> closed)
        : DocumentWindow ("Mix - " + juce::String (AppInfo::name), PT::panelBg, DocumentWindow::allButtons),
          onKey (std::move (keys)), onClosed (std::move (closed))
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&content, false);
        setResizable (true, false);
        setResizeLimits (400, 300, 10000, 6000);
    }

    ~MixFloatingWindow() override   { clearContentComponent(); }

    void closeButtonPressed() override
    {
        // (Deferred: the window goes away as a result.)
        juce::MessageManager::callAsync ([f = onClosed] { if (f) f(); });
    }

    bool keyPressed (const juce::KeyPress& key) override   { return onKey != nullptr && onKey (key); }

private:
    std::function<bool (const juce::KeyPress&)> onKey;
    std::function<void()> onClosed;
};

void MainComponent::setMixWindowFloating (bool shouldFloat)
{
    if (mixPanel == nullptr || shouldFloat == (mixWindow != nullptr))
        return;

    getSettings().setValue ("mixWindowFloating", shouldFloat);

    if (shouldFloat)
    {
        if (showingMixView)
            showView (0);

        removeChildComponent (mixPanel.get());
        auto window = std::make_unique<MixFloatingWindow> (*mixPanel,
                                                           [this] (const juce::KeyPress& k) { return keyPressed (k); },
                                                           [sp = juce::Component::SafePointer<MainComponent> (this)] { if (sp != nullptr) sp->setMixWindowFloating (false); });
        auto saved = getSettings().getValue ("mixWindowBounds");

        if (saved.isNotEmpty())
            window->restoreWindowStateFromString (saved);
        else
            window->centreWithSize (juce::jmin (1400, juce::jmax (600, getWidth())), juce::jmin (900, juce::jmax (400, getHeight())));

        mixPanel->setVisible (true);
        window->setVisible (true);
        mixWindow = std::move (window);
    }
    else
    {
        getSettings().setValue ("mixWindowBounds", mixWindow->getWindowStateAsString());
        mixWindow.reset();
        addChildComponent (*mixPanel);
        mixPanel->setVisible (false);
        resized();
    }
}

void MainComponent::setEdit (std::unique_ptr<te::Edit> newEdit)
{
    // Everything in the UI holds references into the current Edit (its
    // transport, tracks, plugins...), so it has to go *before* that Edit
    // is destroyed -- replacing the Edit first left those components
    // pointing at freed memory, which crashed on the next timer tick.
    LiveLoops::closeAll();
    LowerZone::close();   // (a docked editor holds the old Edit's clip)
    MidiEditor::closeAll();
    Drummer::closeEditor();
    SessionPlayers::closeEditor();
    Atmos::closeWindow();
    ScoreView::closeAll();
    SpectralEditor::closeAll();
    StepSequencer::closeAll();
    AmpPlayer::closeBrowser();
    PluginBrowser::close();
    MasteringAssistant::close();
    ChannelStrip::closeAll();
    PitchEditor::closeAll();
    MidiLearn::setEdit (engine, nullptr);
    VideoWindow::close();
    markersWindow.reset();
    undoHistoryWindow.reset();
    routingMatrixWindow.reset();
    cueMixesWindow.reset();
    chordPadsWindow.reset();
    modulatorsWindow.reset();
    aliasSync.reset();
    smartControlsWindow.reset();
    saveFloatingTransportState();
    floatingTransport.reset();
    transportBar.reset();
    rulerBar.reset();
    trackListPanel.reset();
    tracksSidebar.reset();
    clipsSidebar.reset();
    inspector.reset();
    overview.reset();
    mixWindow.reset();   // (it shows the mixer about to go)
    mixPanel.reset();
    masterPanel.reset();

    // Selections refer to items in the old Edit.
    editState.selectedTrackID = {};
    editState.selectedClipID = {};
    editState.timeSelection = {};

    StartupProfile::mark ("setEdit: old UI gone");

    if (edit != nullptr)
        engine.getExternalControllerManager().detachFromEdit (edit.get());

    // Switching tabs: the old session waits in its tab, loaded but silent.
    if (parkOldEditInto != nullptr && edit != nullptr)
    {
        auto& transport = edit->getTransport();
        transport.stop (false, false);
        edit->playInStopEnabled = false;
        transport.freePlaybackContext();
        *parkOldEditInto = std::move (edit);
    }

    parkOldEditInto = nullptr;
    edit = std::move (newEdit);
    StartupProfile::mark ("setEdit: old Edit freed");

    // Keep the audio graph running while stopped -- for every session, not
    // only new ones: input monitoring and the MIDI editor's note audition
    // are silent otherwise.
    if (edit != nullptr)
    {
        edit->playInStopEnabled = true;
        edit->getTransport().ensureContextAllocated();
        StartupProfile::mark ("setEdit: playback context");

        // Automation is recorded per track by its mode (Read = never), so
        // writing can stay switched on.
        AtijEngine::defaultAutomationModesToRead (*edit);
        edit->getAutomationRecordManager().setWritingAutomation (true);
        MidiLearn::setEdit (engine, edit.get());

        // A Mackie Control surface follows this session.
        engine.getExternalControllerManager().setCurrentEdit (edit.get(), &controlSurfaceSelection);
    }
}

void MainComponent::rebuildEditUI()
{
    transportBar   = std::make_unique<TransportBar> (*edit, editState);
    rulerBar       = std::make_unique<RulerBar> (*edit, timelineView);
    trackListPanel = std::make_unique<TrackListPanel> (*edit, timelineView, editState);
    mixPanel       = std::make_unique<MixPanel> (*edit);
    mixPanel->onAddTracks = [this] { showNewTracksDialog(); };
    MixViews::toggleConsole = [this] { actions.run ("mixViewConsole"); };

    addChildComponent (*transportBar);
    transportBar->setVisible (! getSettings().getBoolValue ("floatingTransportOpen", false));

    if (getSettings().getBoolValue ("floatingTransportOpen", false))
        createFloatingTransport();
    addAndMakeVisible (*rulerBar);
    rulerBar->onToggleInserts = [this] { toggleInsertsColumn(); };

    // A section clicked: its music on every track becomes the selection (Ctrl+C, Ctrl+D... act on it).
    rulerBar->getArrangerLane().onSelectRange = [this] (te::TimeRange r)
    {
        editState.selectedClipID = {};
        editState.selectionTracks.clearQuick();
        editState.timeSelection = r;
        edit->getTransport().setPosition (r.getStart());

        if (trackListPanel != nullptr)
            trackListPanel->repaint();
    };
    rulerBar->getArrangerLane().getSelection = [this] { return editState.timeSelection; };
    rulerBar->getArrangerLane().repaint = [this] { if (rulerBar != nullptr) rulerBar->repaint(); };
    trackListPanel->onAddTracks = [this] { showNewTracksDialog(); };
    rulerBar->onAddTracks = [this] (bool quick)
    {
        if (quick)
        {
            edit->getUndoManager().beginNewTransaction ("New Track");
            addTrack();
        }
        else
        {
            showNewTracksDialog();
        }
    };
    rulerBar->onRulersMenu = [this]
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Rulers");
        menu.addItem (1, "Meter", true, TimelineMetrics::showMeterRuler);
        menu.addItem (2, "Tempo", true, TimelineMetrics::showTempoRuler);
        menu.addItem (3, "Chords", true, TimelineMetrics::showChordsRuler);
        menu.addItem (4, "Arranger (song sections)", true, TimelineMetrics::showArrangerRuler);
        menu.showMenuAsync ({}, [this] (int r)
        {
            const char* ids[] = { "", "rulerMeter", "rulerTempo", "rulerChords", "rulerArranger" };
            if (r >= 1 && r <= 4) actions.run (ids[r]);
        });
    };
    addAndMakeVisible (*trackListPanel);
    addChildComponent (*mixPanel); // starts hidden -- Edit view is the default
    mixPanel->setEditState (&editState);

    if (getSettings().getBoolValue ("mixWindowFloating", false))
        juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MainComponent> (this)] { if (sp != nullptr) sp->setMixWindowFloating (true); });
    mixPanel->onSelectionChanged = [this] { if (trackListPanel) trackListPanel->repaint(); };

    tracksSidebar = std::make_unique<TracksSidebar> (*edit, editState);
    clipsSidebar = std::make_unique<ClipsSidebar> (*edit, editState);
    auto selectionChanged = [this] { if (trackListPanel) trackListPanel->repaint(); };
    tracksSidebar->onSelectionChanged = selectionChanged;
    clipsSidebar->onSelectionChanged = selectionChanged;
    tracksSidebar->onClose = [this] { actions.run ("tracksList"); };
    tracksSidebar->onTrackPicked = [this] (te::Track& t) { if (trackListPanel) trackListPanel->scrollToTrack (t.itemID); };
    clipsSidebar->onClose = [this] { actions.run ("clipsList"); };
    addChildComponent (*tracksSidebar);
    addChildComponent (*clipsSidebar);

    overview = std::make_unique<SessionOverview> (*edit, timelineView);
    overview->getTimelineWidth = [this] { return trackListPanel != nullptr ? trackListPanel->getWidth() - TimelineMetrics::trackHeaderWidth() : 0; };
    overview->onViewChanged = [this] { if (trackListPanel) trackListPanel->repaintAllRows(); if (rulerBar) rulerBar->repaint(); };
    addChildComponent (*overview);

    inspector = std::make_unique<Inspector> (*edit, editState);
    inspector->onChanged = selectionChanged;
    inspector->onClose = [this] { actions.run ("inspector"); };
    addChildComponent (*inspector);

    masterPanel = std::make_unique<MasterPanel> (*edit);
    // From the Master tab: the mix, at the session's loudness target.
    masterPanel->onExport = [this] { showExportDialog (2 + (int) edit->state.getProperty ("tonematicMasterTarget", 0)); };
    masterPanel->onAssistant = [this] { actions.run ("masteringAssistant"); };
    addChildComponent (*masterPanel);


    showingMixView = false;
    showEditView();
}

void MainComponent::showEditView()    { showView (0); }
void MainComponent::showMixView()     { showView (1); }
void MainComponent::showMasterView()  { showView (2); }

void MainComponent::showView (int which)
{
    // The Mix window in its own window: bring that forward, the main window keeps its view.
    if (which == 1 && mixWindow != nullptr)
    {
        mixWindow->toFront (true);
        which = 0;
    }

    showingMixView = which == 1;
    showingMasterView = which == 2;

    if (trackListPanel) trackListPanel->setVisible (which == 0);
    if (rulerBar)       rulerBar->setVisible (which == 0); // no time axis in the mixer or the Master tab
    if (mixPanel && mixWindow == nullptr)
        mixPanel->setVisible (which == 1);
    if (masterPanel)    masterPanel->setVisible (which == 2);

    editViewButton.setColour (juce::TextButton::buttonColourId, which == 0 ? PT::toolSelected : PT::buttonFace);

    for (auto [b, index] : { std::pair<juce::TextButton*, int> { &editViewButton, 0 }, { &mixViewButton, 1 }, { &masterViewButton, 2 } })
    {
        b->setLookAndFeel (&viewKeysLook);
        b->getProperties().set ("ledColour", (juce::int64) 0xff5aa8ff);
        b->getProperties().set ("lit", which == index);
        b->repaint();
    }
    mixViewButton.setColour (juce::TextButton::buttonColourId, which == 1 ? PT::toolSelected : PT::buttonFace);
    masterViewButton.setColour (juce::TextButton::buttonColourId, which == 2 ? PT::toolSelected : PT::buttonFace);

    resized();
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (edit == nullptr)
        return false;

    return actions.perform (key);
}

void MainComponent::registerActions()
{
    using KP = juce::KeyPress;
    using MK = juce::ModifierKeys;
    const int cmd = MK::commandModifier, shift = MK::shiftModifier, alt = MK::altModifier;

    // Every action needs a session, except the few that make or open one.
    auto withEdit = [this] (std::function<void()> f) { return [this, f] { if (edit != nullptr) f(); }; };

    auto zoomAroundPlayhead = [this] (double factor)
    {
        auto x = timelineView.timeToX (edit->getTransport().getPosition().inSeconds());
        timelineView.zoomAroundX (x, factor);
    };

    // --- Transport ---------------------------------------------------------
    // Pro Tools 10's keys alongside: the numeric keypad's transport (0 play,
    // 1/2 rewind/forward, 3 record, 7 click), F12 and Ctrl+Space record,
    // Ctrl+K pre/post-roll, Ctrl+Shift+P punch (PT's QuickPunch).
    auto jump = [this] (double seconds)
    {
        auto& transport = edit->getTransport();
        transport.setPosition (te::TimePosition::fromSeconds (juce::jmax (0.0, transport.getPosition().inSeconds() + seconds)));
    };

    actions.add ("play", "Transport", "Play / Stop", { KP (KP::spaceKey), KP (KP::numberPad0) },
                 withEdit ([this] { PrePostRoll::togglePlayback (*edit, editState); }));
    actions.add ("record", "Transport", "Record", { KP ('r'), KP (KP::F12Key), KP (KP::spaceKey, cmd, 0), KP (KP::numberPad3) },
                 withEdit ([this]
                 {
                     // About to record: Low Latency Monitoring covers tracks armed since, and
                     // say so if the drive is nearly full.
                     if (! edit->getTransport().isRecording())
                     {
                         RecordingOptions::refreshLowLatency (*edit);

                         if (const auto m = RecordingOptions::minutesLeft (*edit); m >= 0.0 && m < 10.0)
                             showStatus ("Only " + juce::String (juce::roundToInt (m)) + " minutes of recording space left on the session's drive");
                     }

                     AtijEngine::toggleRecording (*edit);
                 }));
    // Logic's Capture Recording: every MIDI input keeps the last 30 seconds
    // of what was played (Tracktion's retrospective buffer), recording or
    // not -- this turns it into a clip on the track(s) that input plays
    // (record-armed ones first), where it was played. Audio inputs keep
    // theirs too (engine patch 0008); those are captured onto record-armed
    // tracks only, since every input has 30 s whether anything was played.
    actions.add ("captureMidi", "Transport", "Capture Recording (keep what you just played)", { KP ('r', shift, 0) }, withEdit ([this]
    {
        auto* context = edit->getCurrentPlaybackContext();

        if (context == nullptr)
            return showStatus ("No audio device running");

        int made = 0;

        for (bool armedOnly : { true, false })
        {
            for (auto* input : context->getAllInputs())
                if (dynamic_cast<te::MidiInputDevice*> (&input->getInputDevice()) != nullptr)
                    made += input->applyRetrospectiveRecord (armedOnly).size();

            if (made > 0)
                break;
        }

        int audio = 0;

        for (auto* input : context->getAllInputs())
            if (dynamic_cast<te::WaveInputDevice*> (&input->getInputDevice()) != nullptr)
                audio += input->applyRetrospectiveRecord (true).size();

        showStatus (made + audio > 0 ? "Captured what you played"
                                     : "Nothing to capture: play a MIDI input, or arm an audio track, in the last 30 seconds");
    }));
    // Tap Tempo: press it on the beat a few times; the tempo at the playhead
    // follows the average of the last taps (a pause of 2 s starts afresh).
    actions.add ("tapTempo", "Transport", "Tap Tempo", { KP ('t', alt, 0) }, withEdit ([this]
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();

        if (! tapTimes.isEmpty() && now - tapTimes.getLast() > 2000.0)
            tapTimes.clearQuick();

        tapTimes.add (now);

        while (tapTimes.size() > 8)
            tapTimes.remove (0);

        if (tapTimes.size() < 2)
            return showStatus ("Tap Tempo: keep tapping");

        const double interval = (tapTimes.getLast() - tapTimes.getFirst()) / (tapTimes.size() - 1);
        const double bpm = std::round (juce::jlimit (30.0, 300.0, 60000.0 / interval) * 10.0) / 10.0;

        if (auto* tempo = &edit->tempoSequence.getTempoAt (edit->getTransport().getPosition()))
            const_cast<te::TempoSetting*> (tempo)->setBpm (bpm);

        showStatus ("Tap Tempo: " + juce::String (bpm, 1) + " BPM");
    }));

    // PT's Insert Silence: the time selection's length of empty space at its
    // start, on the tracks it covers -- what's after moves right.
    actions.add ("insertSilence", "Edit", "Insert Silence", {}, withEdit ([this]
    {
        if (editState.timeSelection.isEmpty())
            return showStatus ("Select the time to insert first (Select tool)");

        const auto start = editState.timeSelection.getStart();
        const auto length = editState.timeSelection.getLength();

        for (auto* t : getRangeTracks())
        {
            for (auto* c : juce::Array<te::Clip*> (t->getClips()))
                if (c->getPosition().getStart() < start && c->getPosition().getEnd() > start)
                    t->splitClip (*c, start);

            AtijEdit::rippleClips (*t, start, length);
        }
    }));
    actions.add ("rewind", "Transport", "Rewind (2 seconds)", { KP (KP::numberPad1) }, withEdit ([jump] { jump (-2.0); }));
    actions.add ("forward", "Transport", "Fast Forward (2 seconds)", { KP (KP::numberPad2) }, withEdit ([jump] { jump (2.0); }));
    actions.add ("loop", "Transport", "Loop Playback", { KP ('l', cmd | shift, 0) }, withEdit ([this] { if (transportBar) transportBar->toggleLoop(); }));
    actions.add ("click", "Transport", "Click (Metronome)", { KP (KP::numberPad7) }, withEdit ([this] { if (transportBar) transportBar->toggleClick(); }));
    actions.add ("punch", "Transport", "Punch Recording (time selection)", { KP ('p', cmd | shift, 0) },
                 withEdit ([this] { if (transportBar) transportBar->togglePunch(); }));
    actions.add ("varispeedSlower", "Transport", "Varispeed: Slower", {}, withEdit ([this] { Varispeed::step (*edit, -1); }));
    actions.add ("varispeedFaster", "Transport", "Varispeed: Faster", {}, withEdit ([this] { Varispeed::step (*edit, 1); }));
    actions.add ("varispeedNormal", "Transport", "Varispeed: Normal Speed (100%)", {}, withEdit ([this] { Varispeed::set (*edit, 100.0, Varispeed::keepsPitch (*edit)); }));
    actions.add ("prePostRoll", "Transport", "Pre/Post-Roll", { KP ('k', cmd, 0) }, withEdit ([this] { if (transportBar) transportBar->togglePrePostRoll(); }));
    actions.add ("tempoChange", "Event", "Add Tempo Change at Playhead...", {}, withEdit ([this] { if (rulerBar) rulerBar->addTempoChangeAtPlayhead(); }));
    actions.add ("meterChange", "Event", "Add Meter Change at Playhead...", {}, withEdit ([this] { if (rulerBar) rulerBar->addMeterChangeAtPlayhead(); }));
    actions.add ("addFx", "Track", "Add FX to Selected Track...", { KP ('f', cmd | shift, 0) }, withEdit ([this]
    {
        if (auto* t = te::findTrackForID (*edit, editState.selectedTrackID))
            PluginHosting::browseForInsert (*t);
        else
            engine.getUIBehaviour().showWarningAlert ("Add FX", "Select a track first (click its name).");
    }));
    actions.add ("showSessionFolder", "File", "Show Session Folder", {}, withEdit ([this]
    {
        if (auto f = getSessionFile(); f.existsAsFile())
            f.revealToUser();
        else
            engine.getUIBehaviour().showWarningAlert ("Session Folder", "Save the session first.");
    }));
    actions.add ("quit", "File", "Exit", { KP ('q', cmd, 0) }, [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); });
    actions.add ("about", "Help", "About ToneMatic", {}, [this]
    {
        Branding::showAbout (engine.getPropertyStorage().getAppPrefsFolder().getFullPathName());
    });
    actions.add ("userGuide", "Help", "User Guide", {}, []
    {
        // Next to the app (the build and the package put it there); from the source tree otherwise.
        auto guide = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("User Guide.html");

        if (! guide.existsAsFile())
            guide = juce::File (__FILE__).getParentDirectory().getSiblingFile ("docs").getChildFile ("UserGuide.html");

        if (! guide.startAsProcess())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "User Guide", "Couldn't open " + guide.getFullPathName());
    });
    actions.add ("settingsFolder", "Help", "Open Settings Folder", {}, [this] { engine.getPropertyStorage().getAppPrefsFolder().revealToUser(); });
    actions.add ("goStart", "Transport", "Go to Session Start (Return to Zero)", { KP (KP::homeKey), KP (KP::returnKey) }, withEdit ([this]
    {
        edit->getTransport().setPosition (te::TimePosition());
        timelineView.scrollSeconds = 0.0;
    }));
    actions.add ("goEnd", "Transport", "Go to Session End", { KP (KP::endKey) }, withEdit ([this]
    {
        edit->getTransport().setPosition (te::TimePosition() + edit->getLength());
    }));
    actions.add ("nextTransient", "Transport", "Tab to Next Transient", { KP (KP::tabKey) }, withEdit ([this] { tabToTransient (+1); }));
    actions.add ("prevTransient", "Transport", "Tab to Previous Transient", { KP (KP::tabKey, shift, 0) }, withEdit ([this] { tabToTransient (-1); }));
    actions.add ("addMarker", "Transport", "Add Marker at Playhead", { KP ('m') }, withEdit ([this] { addMarkerAtPlayhead(); }));
    actions.add ("nextMarker", "Transport", "Go to Next Marker", { KP (KP::rightKey, alt, 0) }, withEdit ([this] { stepMarker (+1); }));
    actions.add ("prevMarker", "Transport", "Go to Previous Marker", { KP (KP::leftKey, alt, 0) }, withEdit ([this] { stepMarker (-1); }));

    // Reaper's 1-9: straight to marker 1-9 (in time order).
    for (int n = 1; n <= 9; ++n)
        actions.add ("goMarker" + juce::String (n), "Markers", "Go to Marker " + juce::String (n),
                     { KP ('0' + n) }, withEdit ([this, n] { goToMarker (n); }));

    if (AmpPlayer::isAvailable())
    {
        actions.add ("tone3000", "View", "TONE3000 Browser", {}, withEdit ([this] { openTone3000(); }));
        actions.add ("newAmpTrack", "Track", "New Amp Track (AtiNAMatiC)", {}, withEdit ([this] { addAmpTrack(); }));
    }

    actions.add ("channelStrip", "Track", "Channel Strip (Analog Obsession)...", {}, withEdit ([this]
    {
        auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID));

        if (track == nullptr)
            if (auto tracks = te::getAudioTracks (*edit); ! tracks.isEmpty())
                track = tracks.getFirst();

        if (track != nullptr)
            ChannelStrip::show (*track);
    }));
    actions.add ("smartControls", "View", "Smart Controls", { KP ('b') }, withEdit ([this] { toggleSmartControls(); }));
    actions.add ("undoHistory", "View", "Undo History", { KP ('h', cmd | alt, 0) }, withEdit ([this] { toggleUndoHistory(); }));
    actions.add ("routingMatrix", "View", "Routing Matrix", { KP ('r', cmd | alt, 0) }, withEdit ([this] { toggleRoutingMatrix(); }));
    actions.add ("pieMenu", "View", "Pie Menu (hold)", { KP ('q') }, withEdit ([this] { openPieMenu(); }));
    actions.add ("cueMixes", "View", "Cue Mixes (headphone mixes)", {}, withEdit ([this]
    {
        if (cueMixesWindow == nullptr)
            cueMixesWindow = std::make_unique<CueMixes::Window> (*edit);
        else if (cueMixesWindow->isVisible())
            return cueMixesWindow->setVisible (false);

        cueMixesWindow->setVisible (true);
        cueMixesWindow->toFront (true);
    }));

    // The Master's monitor controls (what you hear, not what's bounced).
    actions.add ("monitorMono", "Monitor", "Monitor: Mono", {}, withEdit ([this] { MonitorSection::toggle (*edit, MonitorSection::mono); }));
    actions.add ("monitorDim", "Monitor", "Monitor: Dim (-20 dB)", {}, withEdit ([this] { MonitorSection::toggle (*edit, MonitorSection::dim); }));
    actions.add ("monitorCut", "Monitor", "Monitor: Cut", {}, withEdit ([this] { MonitorSection::toggle (*edit, MonitorSection::cut); }));
    actions.add ("monitorLeft", "Monitor", "Monitor: Left Only", {}, withEdit ([this] { MonitorSection::toggle (*edit, MonitorSection::leftOnly); }));
    actions.add ("monitorRight", "Monitor", "Monitor: Right Only", {}, withEdit ([this] { MonitorSection::toggle (*edit, MonitorSection::rightOnly); }));
    actions.add ("monitorOff", "Monitor", "Monitor: All Off", {}, withEdit ([this] { MonitorSection::setFlags (*edit, 0); }));
    actions.add ("liveLoops", "View", "Live Loops", { KP ('l', alt, 0) }, withEdit ([this]
    {
        if (LiveLoops::isShowing())
            LiveLoops::closeAll();
        else
            LiveLoops::show (*edit, [] (te::Clip& c) { if (auto* mc = dynamic_cast<te::MidiClip*> (&c)) MidiEditor::open (*mc); });
    }));
    actions.add ("markersWindow", "View", "Markers Window", { KP ('5', cmd, 0) }, withEdit ([this] { toggleMarkersWindow(); }));

    // --- File ----------------------------------------------------------------
    actions.add ("newSession", "File", "New Session", { KP ('n', cmd, 0) }, [this] { createNewEdit(); });
    actions.add ("openSession", "File", "Open Session...", { KP ('o', cmd, 0) }, [this] { openSession(); });
    actions.add ("openForeign", "File", "Open Project from Another DAW...", {}, [this] { openForeignProject(); });
    actions.add ("importSessionData", "File", "Import Session Data (tracks from another session or project)...", { KP ('i', cmd | shift | alt, 0) },
                 withEdit ([this] { importSessionData(); }));
    actions.add ("closeSession", "File", "Close Session", { KP ('w', cmd | shift, 0) }, [this] { createNewEdit(); }); // PT: back to an empty session
    actions.add ("openInNewTab", "File", "Open Session in New Tab...", {}, withEdit ([this]
    {
        activeChooser = std::make_shared<juce::FileChooser> ("Open a session in a new tab", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                               "*.tracktionedit");
        activeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                    [sp = juce::Component::SafePointer<MainComponent> (this)] (const juce::FileChooser& fc)
                                    {
                                        if (auto f = fc.getResult(); sp != nullptr && f.existsAsFile())
                                            sp->openSessionInNewTab (f);
                                    });
    }));
    actions.add ("newTab", "File", "New Session in New Tab", {}, withEdit ([this] { openSessionInNewTab ({}); }));
    actions.add ("closeTab", "File", "Close Tab", {}, [this] { closeTab (activeTab); });
    actions.add ("nextTab", "File", "Next Session Tab", { KP (KP::pageDownKey, cmd | shift, 0) }, [this] { if (getNumTabs() > 1) switchToTab ((activeTab + 1) % getNumTabs()); });
    actions.add ("prevTab", "File", "Previous Session Tab", { KP (KP::pageUpKey, cmd | shift, 0) }, [this] { if (getNumTabs() > 1) switchToTab ((activeTab + getNumTabs() - 1) % getNumTabs()); });
    actions.add ("save", "File", "Save Session", { KP ('s', cmd, 0) }, withEdit ([this] { saveEdit(); }));
    actions.add ("saveAs", "File", "Save Session As...", { KP ('s', cmd | shift, 0) }, withEdit ([this] { saveEditAs(); }));
    actions.add ("saveCopyIn", "File", "Save Copy In...", {}, withEdit ([this] { saveCopyIn(); }));
    actions.add ("saveVersion", "File", "Save Version... (keep this state under a name)", {}, withEdit ([this]
    {
        SessionVersions::askAndSave (*edit, currentEditFile, [this] (const juce::String& s) { showStatus (s); });
    }));
    actions.add ("relinkAudio", "File", "Relink Missing Audio...", {}, withEdit ([this] { relinkAudio(); }));
    actions.add ("cleanUpSession", "File", "Clean Up Session (unused audio)...", {}, withEdit ([this]
    {
        SessionCleanup::showDialog (*edit, currentEditFile, [this] (const juce::String& s) { showStatus (s); });
    }));
    actions.add ("import", "File", "Import Audio...", { KP ('i', cmd | shift, 0) }, withEdit ([this] { importAudio(); }));
    actions.add ("bounce", "File", "Bounce to Disk...", { KP ('b', cmd | alt, 0) }, withEdit ([this] { bounceToDisk(); }));
    actions.add ("export", "File", "Export (mix or stems)...", { KP ('e', cmd | shift, 0) }, withEdit ([this] { showExportDialog(); }));
    actions.add ("exportMidi", "File", "Export MIDI File... (for another DAW or notation)", {}, withEdit ([this]
    {
        juce::Array<te::Track*> selected;

        for (auto id : editState.getSelectedTrackIDs())
            if (auto* t = te::findTrackForID (*edit, id))
                selected.add (t);

        MidiFileExport::showExportDialog (*edit, selected);
    }));
    actions.add ("exportScore", "File", "Export Score (PDF / MusicXML)...", {}, withEdit ([this] { ScoreView::showExportDialog (*edit); }));
    actions.add ("exportVideo", "File", "Export Video (MP4: the mix on the video, or on a picture)...", {}, withEdit ([this] { VideoExport::showDialog (*edit); }));

    // --- Edit ----------------------------------------------------------------
    actions.add ("undo", "Edit", "Undo", { KP ('z', cmd, 0) }, withEdit ([this] { undo(); }));
    actions.add ("redo", "Edit", "Redo", { KP ('z', cmd | shift, 0) }, withEdit ([this] { redo(); }));
    // With a time selection (and no clip selected) these work on the range,
    // on the tracks it covers; otherwise on the selected clip.
    actions.add ("copy", "Edit", "Copy", { KP ('c', cmd, 0) }, withEdit ([this]
    {
        if (hasRangeSelection()) copyRange(); else { copySelectedClip(); clipboardIsRange = false; }
    }));
    actions.add ("cut", "Edit", "Cut", { KP ('x', cmd, 0) }, withEdit ([this]
    {
        if (hasRangeSelection()) { copyRange(); clearRange(); } else { cutSelectedClip(); clipboardIsRange = false; }
    }));
    actions.add ("paste", "Edit", "Paste", { KP ('v', cmd, 0) }, withEdit ([this]
    {
        if (clipboardIsRange) pasteRange (edit->getTransport().getPosition(), rangePasteBaseIndex()); else pasteClip();
    }));
    actions.add ("duplicate", "Edit", "Duplicate", { KP ('d', cmd, 0) }, withEdit ([this]
    {
        if (hasRangeSelection()) duplicateRange(); else duplicateSelectedClip();
    }));
    actions.add ("repeat", "Edit", "Repeat Clip...", { KP ('r', alt, 0) }, withEdit ([this] { repeatSelectedClip(); }));
    actions.add ("separate", "Edit", "Separate (Split) at Playhead", { KP ('e', cmd, 0) }, withEdit ([this] { splitAtPlayhead(); }));
    actions.add ("snapToEdges", "Edit", "Snap to Clip Edges and Markers (magnetic)", { KP ('m', alt | shift, 0) }, [this]
    {
        editState.snapToEdges = ! editState.snapToEdges;
        getSettings().setValue ("snapToEdges", editState.snapToEdges);
        showStatus (editState.snapToEdges ? "Edits snap to clip edges and markers" : "Snapping to clip edges and markers is off");
    });
    actions.add ("zeroCrossings", "Edit", "Snap Edits to Zero Crossings", {}, [this]
    {
        ClipProcess::snapToZeroCrossings = ! ClipProcess::snapToZeroCrossings;
        getSettings().setValue ("snapZeroCrossings", ClipProcess::snapToZeroCrossings);
    });
    actions.add ("deleteClip", "Edit", "Delete Clip", { KP (KP::deleteKey), KP (KP::backspaceKey), KP ('b', cmd, 0) }, // Ctrl+B: PT's Clear
                 withEdit ([this] { if (hasRangeSelection()) clearRange(); else deleteSelectedClip(); }));
    actions.add ("muteClip", "Edit", "Mute/Unmute Clip", { KP ('m', cmd, 0) }, withEdit ([this] { toggleSelectedClipMute(); }));

    // PT's clip gain nudge: the selected audio clip 1 dB up / down.
    for (auto [id, name, key, step] : { std::tuple { "clipGainUp", "Clip Gain Up 1 dB", KP::upKey, 1.0f },
                                        { "clipGainDown", "Clip Gain Down 1 dB", KP::downKey, -1.0f } })
        actions.add (id, "Edit", name, { KP (key, cmd | shift, 0) }, withEdit ([this, step]
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (AtijEdit::findSelectedClip (*edit, editState)))
            {
                edit->getUndoManager().beginNewTransaction ("Clip Gain");
                ac->setGainDB (juce::jlimit (-60.0f, 24.0f, ac->getGainDB() + step));
                showStatus (ac->getName() + ": " + juce::Decibels::toString (ac->getGainDB(), 1));
            }
        }));
    actions.add ("trimToSelection", "Edit", "Trim Clip to Selection", { KP ('t', cmd, 0) }, withEdit ([this] { trimSelectedClipToSelection(); }));
    actions.add ("healSeparation", "Edit", "Heal Separation", { KP ('h', cmd, 0) }, withEdit ([this] { healSelectedClip(); }));
    actions.add ("nudgeLater", "Edit", "Nudge Clip Later", { KP (KP::numberPadAdd), KP ('='), KP ('=', shift, 0) }, withEdit ([this] { nudgeSelectedClip (1); }));
    actions.add ("nudgeEarlier", "Edit", "Nudge Clip Earlier", { KP (KP::numberPadSubtract), KP ('-') }, withEdit ([this] { nudgeSelectedClip (-1); }));
    actions.add ("deselect", "Edit", "Clear Selection", { KP (KP::escapeKey) }, withEdit ([this]
    {
        editState.selectedClipID = {};
        editState.timeSelection = {};
        repaint();
    }));
    // Clip groups (PT's region groups): every clip the time selection
    // touches on the tracks it covers becomes one group.
    actions.add ("groupClips", "Edit", "Group Clips", { KP ('g', cmd | alt, 0) }, withEdit ([this]
    {
        juce::Array<te::Clip*> clips;

        if (! editState.timeSelection.isEmpty())
            for (auto* t : getRangeTracks())
                for (auto* c : t->getClips())
                    if (c->getEditTimeRange().intersects (editState.timeSelection))
                        clips.add (c);

        if (clips.size() < 2)
            return showStatus ("Select a time range over two or more clips (Select tool), then Group");

        const auto id = juce::Uuid().toString();

        for (auto* c : clips)
            c->state.setProperty (TrackGroups::clipGroupProp, id, &edit->getUndoManager());

        showStatus ("Grouped " + juce::String (clips.size()) + " clips");
    }));
    actions.add ("ungroupClips", "Edit", "Ungroup Clips", { KP ('u', cmd | alt, 0) }, withEdit ([this]
    {
        juce::Array<te::Clip*> clips;

        if (auto* clip = AtijEdit::findSelectedClip (*edit, editState))
        {
            clips = TrackGroups::getClipGroupMembers (*clip);
            clips.add (clip);
        }
        else if (! editState.timeSelection.isEmpty())
        {
            for (auto* t : getRangeTracks())
                for (auto* c : t->getClips())
                    if (c->getEditTimeRange().intersects (editState.timeSelection))
                        clips.add (c);
        }

        for (auto* c : clips)
            c->state.removeProperty (TrackGroups::clipGroupProp, &edit->getUndoManager());
    }));
    actions.add ("quantizeMidi", "Edit", "Quantize MIDI Clip to Grid", {}, withEdit ([this] { quantizeSelectedMidiClip(); }));
    actions.add ("createFades", "Edit", "Create Fades / Crossfade from Selection", { KP ('f', cmd, 0) }, withEdit ([this] { createFadesFromSelection(); }));
    actions.add ("stripSilence", "Edit", "Strip Silence...", { KP ('u', cmd, 0) }, withEdit ([this] { stripSilenceSelectedClip(); }));
    actions.add ("splitTransients", "Edit", "Split Clip at Transients", {}, withEdit ([this] { splitSelectedClipAtTransients(); }));
    actions.add ("quantizeClips", "Edit", "Quantize Clip Starts to Grid", {}, withEdit ([this] { quantizeClipStarts(); }));

    // Edit modes and tools: PT's F1-F4 and F5-F9.
    auto setMode = [this] (AtijEdit::Mode m) { return [this, m] { editState.mode = m; editToolbar.updateButtonStates(); }; };
    auto setTool = [this] (AtijEdit::Tool t) { return [this, t] { editState.tool = t; editState.smartTool = false; editToolbar.updateButtonStates(); }; };
    actions.add ("modeShuffle", "Edit Mode", "Shuffle Mode", { KP (KP::F1Key) }, setMode (AtijEdit::Mode::shuffle));
    actions.add ("modeSlip", "Edit Mode", "Slip Mode", { KP (KP::F2Key) }, setMode (AtijEdit::Mode::slip));
    actions.add ("modeSpot", "Edit Mode", "Spot Mode", { KP (KP::F3Key) }, setMode (AtijEdit::Mode::spot));
    actions.add ("modeGrid", "Edit Mode", "Grid Mode", { KP (KP::F4Key) }, setMode (AtijEdit::Mode::grid));
    actions.add ("toolZoom", "Tools", "Zoom Tool", { KP (KP::F5Key) }, setTool (AtijEdit::Tool::zoom));
    actions.add ("toolTrim", "Tools", "Trim Tool", { KP (KP::F6Key) }, setTool (AtijEdit::Tool::trim));
    actions.add ("toolSelect", "Tools", "Select Tool", { KP (KP::F7Key) }, setTool (AtijEdit::Tool::select));
    actions.add ("toolGrab", "Tools", "Grab Tool", { KP (KP::F8Key) }, setTool (AtijEdit::Tool::grab));
    actions.add ("toolScrub", "Tools", "Scrub Tool", { KP (KP::F9Key) }, setTool (AtijEdit::Tool::scrub));
    actions.add ("toolSmart", "Tools", "Smart Tool (Trim + Select + Grab)", { KP (KP::F10Key) }, [this]
    {
        editState.smartTool = ! editState.smartTool;

        if (editState.smartTool && editState.tool != AtijEdit::Tool::trim && editState.tool != AtijEdit::Tool::select)
            editState.tool = AtijEdit::Tool::grab;

        editToolbar.updateButtonStates();
    });

    // --- View ----------------------------------------------------------------
    actions.add ("zoomIn", "View", "Zoom In", { KP (']', cmd, 0) }, withEdit ([zoomAroundPlayhead] { zoomAroundPlayhead (2.0); }));
    actions.add ("zoomOut", "View", "Zoom Out", { KP ('[', cmd, 0) }, withEdit ([zoomAroundPlayhead] { zoomAroundPlayhead (0.5); }));
    auto waveformZoom = [this] (float factor)
    {
        auto& z = TimelineMetrics::waveformZoom;
        z = factor <= 0.0f ? 1.0f : juce::jlimit (1.0f, TimelineMetrics::maxWaveformZoom, z * factor);
        getSettings().setValue ("waveformZoom", (double) z);
        if (trackListPanel) trackListPanel->repaintAllRows();
        showStatus (z <= 1.0f ? juce::String ("Waveforms at their true height") : "Waveforms drawn " + juce::String (juce::roundToInt (z)) + "x taller");
    };
    actions.add ("waveformZoomIn", "View", "Waveform Zoom In (taller, to see quiet audio)", { KP (']', cmd | alt, 0) }, withEdit ([waveformZoom] { waveformZoom (2.0f); }));
    actions.add ("waveformZoomOut", "View", "Waveform Zoom Out", { KP ('[', cmd | alt, 0) }, withEdit ([waveformZoom] { waveformZoom (0.5f); }));
    actions.add ("waveformZoomReset", "View", "Waveform Zoom Reset (true height)", {}, withEdit ([waveformZoom] { waveformZoom (0.0f); }));
    // Zoom so a stretch of time fills the clip lanes (their width now: the
    // window less the side lists, the browser and the track headers).
    auto zoomToRange = [this] (double start, double end)
    {
        const int area = trackListPanel != nullptr ? trackListPanel->getWidth() : getWidth();
        auto laneWidth = juce::jmax (100, area - TimelineMetrics::trackHeaderWidth() - 20);
        auto length = juce::jmax (0.05, end - start);
        timelineView.pixelsPerSecond = juce::jlimit (TimelineMetrics::minPixelsPerSecond, TimelineMetrics::maxPixelsPerSecond,
                                                     laneWidth / (length * 1.05));
        timelineView.scrollSeconds = juce::jmax (0.0, start - length * 0.025);
    };

    actions.add ("zoomFit", "View", "Zoom to Fit Session", { KP ('0', cmd, 0) }, withEdit ([this, zoomToRange]
    {
        zoomToRange (0.0, juce::jmax (1.0, edit->getLength().inSeconds()));
    }));

    // PT/Logic/Reaper: the time selection (or else the selected clip) fills the window.
    actions.add ("zoomSelection", "View", "Zoom to Selection", { KP ('f', cmd | alt, 0) }, withEdit ([this, zoomToRange]
    {
        if (! editState.timeSelection.isEmpty())
            zoomToRange (editState.timeSelection.getStart().inSeconds(), editState.timeSelection.getEnd().inSeconds());
        else if (auto* clip = te::findClipForID (*edit, editState.selectedClipID))
            zoomToRange (clip->getPosition().getStart().inSeconds(), clip->getPosition().getEnd().inSeconds());
        else
            showStatus ("Select some time or a clip first");
    }));

    // PT's zoom presets: Alt+1-5 jump to a stored zoom, Alt+Shift+1-5 store
    // the current one (kept in the app's settings).
    for (int n = 1; n <= 5; ++n)
    {
        static constexpr double defaults[] = { 5.0, 15.0, 40.0, 100.0, 250.0 };
        const auto key = "zoomPreset" + juce::String (n);

        actions.add ("zoomPreset" + juce::String (n), "View", "Zoom Preset " + juce::String (n), { KP ('0' + n, alt, 0) },
                     withEdit ([this, key, n]
                     {
                         const auto playhead = edit->getTransport().getPosition().inSeconds();
                         const int x = timelineView.timeToX (playhead);   // keep the playhead where it is
                         timelineView.pixelsPerSecond = getSettings().getDoubleValue (key, defaults[n - 1]);
                         timelineView.scrollSeconds = juce::jmax (0.0, playhead - (x - TimelineMetrics::trackHeaderWidth()) / timelineView.pixelsPerSecond);
                         showStatus ("Zoom " + juce::String (n));
                     }));
        actions.add ("zoomPresetSave" + juce::String (n), "View", "Store Zoom Preset " + juce::String (n), { KP ('0' + n, alt | shift, 0) },
                     withEdit ([this, key, n]
                     {
                         getSettings().setValue (key, timelineView.pixelsPerSecond);
                         showStatus ("Stored zoom " + juce::String (n));
                     }));
    }
    // PT's clip gain lines on every audio clip.
    actions.add ("clipGainLines", "View", "Clip Gain Lines", { KP ('-', cmd | shift, 0) }, withEdit ([this]
    {
        editState.showClipGainLines = ! editState.showClipGainLines;

        if (trackListPanel != nullptr)
            trackListPanel->repaint();
    }));

    // PT's Ctrl+- : the selected tracks (or the clicked one) between their clips and volume automation.
    actions.add ("toggleTrackView", "View", "Toggle Clips / Volume Automation", { KP ('-', cmd, 0) }, withEdit ([this]
    {
        auto ids = editState.selectionTracks;

        if (ids.isEmpty() && editState.selectedTrackID.isValid())
            ids.add (editState.selectedTrackID);

        if (ids.isEmpty())
            if (auto* first = te::getAudioTracks (*edit)[0])
                ids.add (first->itemID);

        const bool show = ids.isEmpty() ? false : ! editState.isShowingAutomation (ids[0]);

        for (auto id : ids)
            editState.setLaneKey (id, show ? "vol" : juce::String());

        if (trackListPanel != nullptr)
            trackListPanel->repaint();
    }));
    actions.add ("showEdit", "View", "Show Edit Window", { KP ('=', cmd, 0) }, withEdit ([this] { showEditView(); }));
    actions.add ("mixWindowFloating", "View", "Mix Window in Its Own Window (for a second screen)", {}, withEdit ([this]
    {
        setMixWindowFloating (mixWindow == nullptr);
    }));
    actions.add ("showMix", "View", "Show Mix Window", { KP ('=', cmd | shift, 0) }, withEdit ([this] { showMixView(); }));
    actions.add ("showMaster", "View", "Show Master Window", { KP ('m', cmd | alt, 0) }, withEdit ([this] { showMasterView(); }));
    actions.add ("showAllTracks", "View", "Show All Tracks (unhide)", {}, withEdit ([this]
    {
        for (auto* t : te::getAllTracks (*edit))
            TrackStacks::setHiddenTrack (*t, false);
    }));
    actions.add ("tracksList", "View", "Tracks and Groups List", {}, [this]
    {
        getSettings().setValue ("tracksListVisible", ! getSettings().getBoolValue ("tracksListVisible", true));
        resized();
    });
    actions.add ("clipsList", "View", "Clips List", {}, [this]
    {
        getSettings().setValue ("clipsListVisible", ! getSettings().getBoolValue ("clipsListVisible", true));
        resized();
    });
    actions.add ("browser", "View", "Workspace Browser", { KP (';', alt, 0) }, [this] { toggleMediaBrowser(); });
    actions.add ("overview", "View", "Overview (the whole session, above the ruler)", {}, [this]
    {
        getSettings().setValue ("overviewVisible", ! getSettings().getBoolValue ("overviewVisible", true));
        resized();
    });
    actions.add ("inspector", "View", "Inspector (selected track, clip and time selection)", { KP ('i', alt, 0) }, [this]
    {
        getSettings().setValue ("inspectorVisible", ! getSettings().getBoolValue ("inspectorVisible", true));
        resized();

        // Asked for, but the window's too narrow to leave the clips room: say so.
        if (getSettings().getBoolValue ("inspectorVisible", true) && inspector != nullptr && ! inspector->isVisible() && ! showingMixView && ! showingMasterView)
            showStatus ("The Inspector shows when the window is wider (it leaves the clips too little room now) -- or close the Tracks list");
    });
    actions.add ("dockMidiEditor", "View", "Dock Editors under the Tracks (MIDI, Pitch, Spectral)", {}, [this]
    {
        const bool on = ! getSettings().getBoolValue ("midiEditorDocked", true);
        getSettings().setValue ("midiEditorDocked", on);
        LowerZone::setDockingOn (on);

        if (! on)
            LowerZone::floatOut();   // (the docked editor, out into a window)
    });
    // The selected audio clip (or the first on the selected track), for the clip editors.
    auto audioClipToEdit = [this]() -> te::AudioClipBase*
    {
        if (auto* c = dynamic_cast<te::AudioClipBase*> (AtijEdit::findSelectedClip (*edit, editState)))
            return c;

        for (auto* t : te::getAudioTracks (*edit))
            if (! editState.selectedTrackID.isValid() || t->itemID == editState.selectedTrackID)
                for (auto* c : t->getClips())
                    if (auto* a = dynamic_cast<te::AudioClipBase*> (c))
                        return a;

        return nullptr;
    };
    actions.add ("pitchEditor", "Edit", "Pitch Editor (selected audio clip)", {}, withEdit ([this, audioClipToEdit]
    {
        if (auto* wave = dynamic_cast<te::WaveAudioClip*> (audioClipToEdit()))
            PitchEditor::open (*wave);
        else
            showStatus ("Select an audio clip (or a track with one) to edit its pitch.");
    }));
    actions.add ("spectralEdit", "Edit", "Spectral Edit (selected audio clip)", {}, withEdit ([this, audioClipToEdit]
    {
        if (auto* clip = audioClipToEdit())
            SpectralEditor::show (*clip);
        else
            showStatus ("Select an audio clip (or a track with one) for Spectral Edit.");
    }));
    actions.add ("editMidiClip", "Edit", "Edit MIDI Clip (selected, or the first on the selected track)", {}, withEdit ([this]
    {
        te::MidiClip* clip = dynamic_cast<te::MidiClip*> (AtijEdit::findSelectedClip (*edit, editState));

        if (clip == nullptr)
            for (auto* t : te::getAudioTracks (*edit))
                if (clip == nullptr && (! editState.selectedTrackID.isValid() || t->itemID == editState.selectedTrackID))
                    for (auto* c : t->getClips())
                        if (clip == nullptr)
                            clip = dynamic_cast<te::MidiClip*> (c);

        if (clip != nullptr)
            MidiEditor::open (*clip);
        else
            showStatus ("Select a MIDI clip (or a track with one) to edit.");
    }));
    actions.add ("scoreView", "Edit", "Score (selected MIDI clip, as notation)", {}, withEdit ([this]
    {
        te::MidiClip* clip = dynamic_cast<te::MidiClip*> (AtijEdit::findSelectedClip (*edit, editState));

        if (clip == nullptr)
            for (auto* t : te::getAudioTracks (*edit))
                if (clip == nullptr && (! editState.selectedTrackID.isValid() || t->itemID == editState.selectedTrackID))
                    for (auto* c : t->getClips())
                        if (clip == nullptr)
                            clip = dynamic_cast<te::MidiClip*> (c);

        if (clip != nullptr)
            ScoreView::show (*clip);
        else
            showStatus ("Select a MIDI clip (or a track with one) to see its score.");
    }));
    actions.add ("insertsColumn", "View", "Show/Hide Inserts Column", {}, withEdit ([this] { toggleInsertsColumn(); }));
    actions.add ("floatingTransport", "View", "Floating Transport", { KP ('1', cmd, 0) }, withEdit ([this] { toggleFloatingTransport(); }));
    actions.add ("dockedTransport", "View", "Transport in Main Window", {}, withEdit ([this] { toggleDockedTransport(); }));
    actions.add ("customizeToolbar", "View", "Customize Toolbar...", {}, [] { ToolbarLayout::showMenu(); });
    actions.add ("toolbarMinimal", "View", "Minimal Toolbar", {}, [] { ToolbarLayout::applyPreset (true); });
    actions.add ("toolbarFull", "View", "Full Toolbar", {}, [] { ToolbarLayout::applyPreset (false); });
    actions.add ("toolbarOneRow", "View", "Toolbar and Transport on One Row", {}, []
    {
        ToolbarLayout::state().oneRow = ! ToolbarLayout::state().oneRow;
        ToolbarLayout::changed();
    });

    // View > Rulers and View > Mix Window Views (PT's show/hide lists).
    auto viewToggle = [this] (const char* key, bool& flag)
    {
        return [this, key, &flag]
        {
            flag = ! flag;
            getSettings().setValue (key, flag);
            viewsChanged();
        };
    };
    actions.add ("rulerMeter",  "View", "Ruler: Meter",  {}, viewToggle ("rulerMeter",  TimelineMetrics::showMeterRuler));
    actions.add ("rulerTempo",  "View", "Ruler: Tempo",  {}, viewToggle ("rulerTempo",  TimelineMetrics::showTempoRuler));
    actions.add ("rulerChords", "View", "Ruler: Chords", {}, viewToggle ("rulerChords", TimelineMetrics::showChordsRuler));
    actions.add ("rulerArranger", "View", "Ruler: Arranger (song sections)", {}, viewToggle ("rulerArranger", TimelineMetrics::showArrangerRuler));
    actions.add ("addSection", "Edit", "Add Arranger Section (selection, or 8 bars)", {}, withEdit ([this] { if (rulerBar != nullptr) rulerBar->getArrangerLane().addAtPlayheadOrSelection(); }));
    actions.add ("mixViewIO",      "View", "Mix Window: I/O",             {}, viewToggle ("mixViewIO",      MixViews::io));
    actions.add ("mixViewPan",     "View", "Mix Window: Pan",             {}, viewToggle ("mixViewPan",     MixViews::pan));
    actions.add ("mixViewInserts", "View", "Mix Window: Inserts / Sends", {}, viewToggle ("mixViewInserts", MixViews::inserts));
    actions.add ("mixViewComments", "View", "Mix Window: Comments",       {}, viewToggle ("mixViewComments", MixViews::comments));
    actions.add ("mixViewConsole", "View", "Mix Window: Console (EQ / Comp)", {}, viewToggle ("mixViewConsole", MixViews::console));
    actions.add ("mixViewNarrow",  "View", "Narrow Mix",                  { KP ('n', cmd | alt, 0) }, viewToggle ("mixViewNarrow", MixViews::narrow));

    // Window layouts (PT's Window Configurations, Logic's and Reaper's
    // screensets): Ctrl+Alt+Shift+1-5 saves what's on screen, Ctrl+Alt+1-5
    // brings it back.
    for (int n = 1; n <= numWindowLayouts; ++n)
    {
        actions.add ("layoutRecall" + juce::String (n), "View", "Recall Window Layout " + juce::String (n),
                     { KP ('0' + n, cmd | alt, 0) }, withEdit ([this, n] { recallWindowLayout (n); }));
        actions.add ("layoutSave" + juce::String (n), "View", "Save Window Layout " + juce::String (n),
                     { KP ('0' + n, cmd | alt | shift, 0) }, withEdit ([this, n] { saveWindowLayout (n); }));
    }

    // Hide every side panel for the most room (Logic's and Reaper's
    // "just the tracks"); again brings back the ones that were open.
    actions.add ("hidePanels", "View", "Hide/Show All Side Panels", { KP ('\\', cmd, 0) }, [this]
    {
        auto& s = getSettings();
        const char* keys[] = { "tracksListVisible", "clipsListVisible", "mediaBrowserVisible" };
        const bool defaults[] = { true, true, false };
        juce::StringArray wereShown;

        for (int i = 0; i < 3; ++i)
            if (s.getBoolValue (keys[i], defaults[i]))
                wereShown.add (keys[i]);

        if (! wereShown.isEmpty())
        {
            s.setValue ("panelsBeforeHiding", wereShown.joinIntoString (","));

            for (auto* k : keys)
                s.setValue (k, false);
        }
        else
        {
            for (auto& k : juce::StringArray::fromTokens (s.getValue ("panelsBeforeHiding", "tracksListVisible,clipsListVisible"), ",", {}))
                if (k.isNotEmpty())
                    s.setValue (k, true);
        }

        resized();
    });

    for (int i = 0; i < (int) Themes::builtIns().size(); ++i)
        actions.add ("theme" + juce::String (i), "View", "Theme: " + Themes::builtIns()[(size_t) i].name, {},
                     [this, i] { applyTheme (Themes::builtIns()[(size_t) i].name); });
    actions.add ("themeEditor", "View", "Theme Editor...", {}, [this] { ThemeEditor::show (*this); });
    actions.add ("actionsWindow", "View", "Actions & Shortcuts...", { KP ('a', cmd | shift, 0) }, [this] { showActionsWindow(); });
    actions.add ("audioSettings", "View", "Audio Settings...", {}, [this] { showAudioSettings(); });

    // View > Interface Size: everything drawn bigger or smaller, kept for next time.
    for (int percent : { 75, 90, 100, 110, 125, 150, 175, 200 })
        actions.add ("interfaceSize" + juce::String (percent), "View", "Interface Size " + juce::String (percent) + "%",
                     percent == 100 ? juce::Array<juce::KeyPress> { KP ('0', cmd | alt | shift, 0) } : juce::Array<juce::KeyPress>(), [this, percent]
        {
            getSettings().setValue ("interfaceScale", percent / 100.0);
            getSettings().saveIfNeeded();
            juce::Desktop::getInstance().setGlobalScaleFactor ((float) percent / 100.0f);
            showStatus ("Interface size " + juce::String (percent) + "%");
        });

    actions.add ("interfaceBigger", "View", "Interface Bigger", { KP ('=', cmd | alt | shift, 0) }, [this]
    {
        const int steps[] = { 75, 90, 100, 110, 125, 150, 175, 200 };
        const int now = juce::roundToInt (getSettings().getDoubleValue ("interfaceScale", 1.0) * 100.0);

        for (int p : steps)
            if (p > now) { actions.run ("interfaceSize" + juce::String (p)); return; }
    });
    actions.add ("interfaceSmaller", "View", "Interface Smaller", { KP ('-', cmd | alt | shift, 0) }, [this]
    {
        const int steps[] = { 200, 175, 150, 125, 110, 100, 90, 75 };
        const int now = juce::roundToInt (getSettings().getDoubleValue ("interfaceScale", 1.0) * 100.0);

        for (int p : steps)
            if (p < now) { actions.run ("interfaceSize" + juce::String (p)); return; }
    });
    actions.add ("pluginManager", "View", "Plugin Manager...", {}, [this] { showPluginManager(); });

    // --- Track ---------------------------------------------------------------
    auto stepHeight = [this] (int direction)
    {
        return [this, direction]
        {
            if (auto* track = te::findTrackForID (*edit, editState.selectedTrackID))
                TimelineMetrics::stepTrackHeight (track->state, direction);
        };
    };

    actions.add ("newTrack", "Track", "New Track", { KP ('n', cmd | shift, 0) }, withEdit ([this] { addTrack(); }));
    actions.add ("newInstrument", "Track", "New Instrument Track", {}, withEdit ([this] { addInstrumentTrack(); }));
    actions.add ("newSamplerTrack", "Track", "New Sampler Track", {}, withEdit ([this] { addSamplerTrack(); }));
    actions.add ("newSynthTrack", "Track", "New Synth Track", {}, withEdit ([this] { addSynthTrack(); }));
    actions.add ("batchRenameTracks", "Track", "Rename Tracks (batch)...", {}, withEdit ([this] { batchRenameTracks(); }));
    actions.add ("transposeSong", "Track", "Transpose Song...", {}, withEdit ([this] { SongTranspose::showDialog (*edit, editState.timeSelection); }));
    actions.add ("songKey", "Track", "Song Key...", {}, withEdit ([this] { SongKey::showMenu (*edit, nullptr, {}); }));
    actions.add ("modulators", "View", "Modulators (LFO, step, envelope, random)", {}, withEdit ([this]
    {
        if (modulatorsWindow == nullptr)
            modulatorsWindow = std::make_unique<Modulators::Window> (*edit, [this]
            {
                return edit != nullptr ? te::findTrackForID (*edit, editState.selectedTrackID) : nullptr;
            });
        else if (modulatorsWindow->isVisible())
            return modulatorsWindow->setVisible (false);

        modulatorsWindow->setVisible (true);
        modulatorsWindow->toFront (true);
    }));
    actions.add ("chordPads", "View", "Chord Pads", {}, withEdit ([this]
    {
        if (chordPadsWindow == nullptr)
            chordPadsWindow = std::make_unique<ChordTools::PadsWindow> (*edit, [this]
            {
                return edit != nullptr ? dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID)) : nullptr;
            });
        else if (chordPadsWindow->isVisible())
            return chordPadsWindow->setVisible (false);

        chordPadsWindow->setVisible (true);
        chordPadsWindow->toFront (true);
    }));
    actions.add ("batchRenameClips", "Edit", "Rename Clips (batch, and their files)...", {}, withEdit ([this] { batchRenameClips(); }));
    actions.add ("newCustomAction", "Options", "New Custom Action...", {}, [this] { showNewCustomActionDialog(); });
    actions.add ("openScriptsFolder", "Options", "Open Scripts Folder", {}, [] { Scripting::getScriptsFolder().startAsProcess(); });
    actions.add ("rescanScripts", "Options", "Rescan Scripts", {}, [this] { refreshScriptActions(); showStatus (juce::String (Scripting::getScripts().size()) + " scripts"); });
    refreshScriptActions();
    actions.add ("newTracks", "Track", "New Tracks...", { KP ('n', cmd | alt | shift, 0) }, withEdit ([this] { showNewTracksDialog(); }));
    actions.add ("newAuxTrack", "Track", "New Aux Track", {}, withEdit ([this] { addAuxTrack(); }));
    actions.add ("newVocalTrack", "Track", "New Vocal Track", {}, withEdit ([this] { addVocalTrack(); }));
    actions.add ("importVideo", "File", "Import Video...", {}, withEdit ([this] { VideoWindow::chooseAndImport (*edit); }));
    actions.add ("videoWindow", "View", "Video Window", {}, withEdit ([this] { if (VideoWindow::isShowing()) VideoWindow::close(); else VideoWindow::show (*edit); }));
    actions.add ("importVideoAudio", "File", "Import Audio from Video", {}, withEdit ([this]
    {
        VideoWindow::importSoundtrack (*edit, [this] (juce::String error)
        {
            if (trackListPanel) trackListPanel->tracksChangedExternally();

            if (error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import Audio from Video", error);
        });
    }));
    actions.add ("removeVideo", "File", "Remove Video from Session", {}, withEdit ([this] { VideoWindow::remove (*edit); }));
    actions.add ("midiLearnMappings", "View", "MIDI Learn Mappings...", {}, withEdit ([this] { MidiLearn::showMappingsWindow (*edit); }));
    actions.add ("freezeTrack", "Track", "Freeze / Unfreeze Selected Track", {}, withEdit ([this]
    {
        if (auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID)))
            track->setFrozen (! track->isFrozen (te::Track::individualFreeze), te::Track::individualFreeze);
    }));
    actions.add ("bounceInPlace", "Track", "Bounce in Place (selected track)", {}, withEdit ([this]
    {
        if (auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID)))
            if (auto error = TrackRender::bounceInPlace (*track); error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Bounce in Place", error);
    }));
    actions.add ("newDrumTrack", "Track", "New Drum Track", {}, withEdit ([this] { addDrumTrack(); }));
    actions.add ("newDrummerTrack", "Track", "New Drummer Track", {}, withEdit ([this]
    {
        edit->getUndoManager().beginNewTransaction ("New Drummer Track");

        if (auto* t = Drummer::addDrummerTrack (*edit, edit->getTransport().getPosition()))
        {
            if (trackListPanel) trackListPanel->tracksChangedExternally();

            if (auto* clip = dynamic_cast<te::MidiClip*> (t->getClips().getFirst()))
                Drummer::showEditor (*clip);
        }
    }));
    for (auto player : { SessionPlayers::Player::bass, SessionPlayers::Player::keys, SessionPlayers::Player::synth })
    {
        const bool bass = player == SessionPlayers::Player::bass, synth = player == SessionPlayers::Player::synth;
        const juce::String id = bass ? "newBassPlayerTrack" : synth ? "newSynthPlayerTrack" : "newKeyboardPlayerTrack";
        const juce::String name = bass ? "New Bass Player Track" : synth ? "New Synth Player Track" : "New Keyboard Player Track";
        actions.add (id, "Track", name, {}, withEdit ([this, player, name]
        {
            edit->getUndoManager().beginNewTransaction (name);

            if (auto* t = SessionPlayers::addTrack (*edit, player, edit->getTransport().getPosition()))
            {
                if (trackListPanel) trackListPanel->tracksChangedExternally();

                if (auto* clip = dynamic_cast<te::MidiClip*> (t->getClips().getFirst()))
                    SessionPlayers::showEditor (*clip);
            }
        }));
    }

    actions.add ("insertSubproject", "Track", "Insert Session as Subproject...", {}, withEdit ([this] { insertSubproject(); }));
    actions.add ("updateSubprojects", "Track", "Update Subprojects", {}, withEdit ([this] { refreshSubprojects(); }));
    Subprojects::openHandler() = [this] (const juce::File& f) { showSessionInTab (f); };
    actions.add ("addChord", "Track", "Add Chord at Playhead...", {}, withEdit ([this] { addChordAtPlayhead(); }));
    actions.add ("detectChords", "Track", "Detect Chords from Selected MIDI Clip", {}, withEdit ([this] { detectChordsFromSelectedClip(); }));
    actions.add ("chordsToMidiPad", "Track", "Chords to MIDI Clip (pad)", {}, withEdit ([this] { createMidiFromChords (0); }));
    actions.add ("chordsToMidiBeats", "Track", "Chords to MIDI Clip (every beat)", {}, withEdit ([this] { createMidiFromChords (1); }));
    actions.add ("chordsToMidiEighths", "Track", "Chords to MIDI Clip (8th notes)", {}, withEdit ([this] { createMidiFromChords (2); }));
    actions.add ("stepSequencer", "Track", "Step Sequencer (selected MIDI clip)", {}, withEdit ([this] { openStepSequencer(); }));
    actions.add ("deleteTrack", "Track", "Delete Selected Track", {}, withEdit ([this] { deleteSelectedTrack(); }));
    actions.add ("newStack", "Track", "New Summing Stack from Selected Tracks", { KP ('d', cmd | shift, 0) }, withEdit ([this] { stackSelectedTracks (true); }));
    actions.add ("newFolderStack", "Track", "New Folder Stack from Selected Tracks (no summing)", {}, withEdit ([this] { stackSelectedTracks (false); }));
    actions.add ("leaveStack", "Track", "Remove Selected Tracks from Their Stacks", {}, withEdit ([this] { unstackSelectedTracks(); }));
    actions.add ("newGroup", "Track", "New Group...", { KP ('g', cmd, 0) }, withEdit ([this] { groupsMenuItemChosen (0); }));
    actions.add ("newMidiClip", "Track", "New MIDI Clip", {}, withEdit ([this] { newMidiClip(); }));
    actions.add ("autoRoute", "Track", "Auto-Route Inputs", {}, withEdit ([this] { autoRouteInputs(); }));
    // Mix snapshots A-E (MixSnapshots.h).
    for (int i = 0; i < MixSnapshots::numSlots; ++i)
    {
        const juce::String slot (MixSnapshots::slotNames[i]);
        actions.add ("mixSnapRecall" + slot, "Track", "Recall Mix Snapshot " + slot, {}, withEdit ([this, i, slot]
        {
            if (MixSnapshots::has (*edit, i))
                showStatus ("Mix " + slot + " (" + juce::String (MixSnapshots::recall (*edit, i)) + " tracks)");
            else
                showStatus ("Mix snapshot " + slot + " is empty");
        }));
        actions.add ("mixSnapSave" + slot, "Track", "Save Mix Snapshot " + slot, {}, withEdit ([this, i, slot]
        {
            MixSnapshots::save (*edit, i);
            showStatus ("Saved mix " + slot);
        }));
        actions.add ("mixSnapClear" + slot, "Track", "Clear Mix Snapshot " + slot, {}, withEdit ([this, i] { MixSnapshots::clear (*edit, i); }));
    }

    actions.add ("measureLatency", "Options", "Measure Recording Latency...", {}, [this] { LatencyCheck::showDialog (engine); });
    actions.add ("atmos", "Window", "Dolby Atmos...", {}, withEdit ([this]
    {
        Atmos::show (*edit, [this] { return currentEditFile.getParentDirectory().getChildFile ("Bounced Files"); });
    }));
    actions.add ("phoneRemote", "Options", "Phone / Tablet Remote...", {}, [this]
    {
        if (remote == nullptr)
            remote = std::make_unique<RemoteControl::Server> ([this] { return edit.get(); }, [this] (const juce::String& id) { actions.run (id); });

        RemoteControl::showDialog (*remote);
    });
    actions.add ("exportAaf", "File", "Export AAF... (Pro Tools, Media Composer, Nuendo, Premiere)", {}, withEdit ([this] { Aaf::exportWithChooser (*edit, currentEditFile); }));
    actions.add ("importAaf", "File", "Import AAF...", {}, withEdit ([this] { Aaf::importWithChooser (*edit, SessionFiles::getAudioFolder (currentEditFile)); }));
    actions.add ("importAmbisonics", "File", "Import Ambisonics (AmbiX, decoded for headphones)...", {}, withEdit ([this]
    {
        Ambisonics::importWithChooser (*edit, SessionFiles::getAudioFolder (currentEditFile));
    }));
    actions.add ("masteringAssistant", "Window", "Mastering Assistant (master the song, heard live)...", {}, withEdit ([this]
    {
        MasteringAssistant::show (*edit, [this] { if (masterPanel) masterPanel->repaint(); });
    }));
    actions.add ("assistant", "Window", "Assistant (ask Claude to do things in the session)...", {}, [this] { Assistant::showWindow (assistantHost(), getSettings()); });
    actions.add ("printMaster", "Transport", "Print Master Output (record the mix as you play it)", {}, withEdit ([this]
    {
        if (masterPrint == nullptr)
            masterPrint = std::make_unique<MasterPrint::Recorder> ([this] { return edit.get(); },
                                                                   [this] { return SessionFiles::getAudioFolder (currentEditFile); });

        masterPrint->setArmed (! masterPrint->isArmed());
        showStatus (masterPrint->isArmed() ? (edit->getTransport().isPlaying() ? "Printing the master: stop to finish the take"
                                                                               : "Master print armed: it records from the next Play to Stop")
                                           : "Master print disarmed");
    }));
    actions.add ("abletonLink", "Transport", "Ableton Link...", {}, [this]
    {
        if (link == nullptr)
            link = std::make_unique<LinkSync::Controller> (engine, [this] { return edit.get(); });

        LinkSync::showMenu (*link, nullptr);
    });
    actions.add ("midiSyncIn", "Options", "MIDI Sync In (follow Clock / Timecode / MMC)...", {}, [this]
    {
        if (syncIn == nullptr)
            syncIn = std::make_unique<SyncIn::Follower> (engine, [this] { return edit.get(); });

        SyncIn::showDialog (*syncIn);
    });
    actions.add ("exportDawProject", "File", "Export DAWproject... (for Studio One, Cubase, Bitwig)", {}, withEdit ([this] { DawProject::exportWithChooser (*edit, currentEditFile); }));
    actions.add ("checkUpdates", "Help", "Check for Updates...", {}, [this] { UpdateCheck::check (getSettings(), true); });
    actions.add ("updatesAutomatic", "Help", "Check for Updates Automatically", {}, [this]
    {
        UpdateCheck::setAutomatic (getSettings(), ! UpdateCheck::isAutomatic (getSettings()));
    });
    actions.add ("startWindow", "File", "Start Window... (recent sessions, new, open; what happens at launch)", {}, [this] { StartWindow::show (*this); });
    actions.add ("albumAssembly", "File", "Album Assembly... (song order, gaps, CD image)", {}, [] { AlbumAssembly::showWindow(); });
    actions.add ("batchConvert", "File", "Batch Convert Files... (format, rate, bit depth, normalize)", {}, [] { BatchConvert::showWindow(); });
    actions.add ("oscControl", "Options", "OSC Control (TouchOSC, Open Stage Control...)...", {}, [this]
    {
        if (osc == nullptr)
            osc = std::make_unique<OscControl::Controller> (engine, [this] { return edit.get(); }, [this] (const juce::String& id) { actions.run (id); });

        OscControl::showDialog (*osc);
    });
    actions.add ("controlSurface", "Options", "Control Surface (Mackie Control / HUI)...", {}, [this] { ControlSurfaces::showDialog (engine); });
    actions.add ("mpeControllers", "Options", "MPE Controllers...", {}, [this] { NoteExpression::showControllersDialog (engine); });
    actions.add ("midiSync", "Options", "MIDI Sync Out (Clock / Timecode)...", {}, [this] { MidiSync::showDialog (engine, [this] { if (edit != nullptr) edit->restartPlayback(); }); });
    actions.add ("preFaderMetering", "Track", "Pre-Fader Metering", {}, withEdit ([this]
    {
        PreFaderMetering::set (*edit, ! PreFaderMetering::isOn (*edit));
        showStatus (PreFaderMetering::isOn (*edit) ? "Meters: pre-fader" : "Meters: post-fader");
    }));
    actions.add ("mixSnapBack", "Track", "Back to Mix Before Recall", {}, withEdit ([this]
    {
        if (MixSnapshots::recall (*edit, MixSnapshots::beforeRecallSlot) > 0)
            showStatus ("Back to the mix before the recall");
    }));

    // PT: every track to one height at once.
    for (int i = 0; i < (int) std::size (TimelineMetrics::trackHeights); ++i)
        actions.add ("allHeight" + juce::String (i), "Track", juce::String ("All Tracks Height: ") + TimelineMetrics::trackHeights[i].name, {},
                     withEdit ([this, i]
                     {
                         for (auto* t : te::getAllTracks (*edit))
                             t->state.setProperty (TimelineMetrics::trackHeightProperty, TimelineMetrics::trackHeights[i].pixels, nullptr);
                     }));
    actions.add ("trackNumbers", "View", "Track Numbers", {}, [this]
    {
        TimelineMetrics::showTrackNumbers = ! TimelineMetrics::showTrackNumbers;
        getSettings().setValue ("showTrackNumbers", TimelineMetrics::showTrackNumbers);

        if (trackListPanel)
            trackListPanel->headerWidthChanged();
    });
    // Stereo panning for the selected tracks (StereoPan.h; also right-click a strip's pan knob).
    auto stereoMode = [this, withEdit] (StereoPan::Mode m)
    {
        return withEdit ([this, m]
        {
            auto ids = editState.getSelectedTrackIDs();

            if (ids.isEmpty())
                return showStatus ("Select a track first");

            for (auto* t : TrackStacks::getTracks (*edit, ids))
                StereoPan::setMode (*t, m, false);
        });
    };
    actions.add ("dualPan", "Track", "Dual Pan (a pan knob for each side)", {}, stereoMode (StereoPan::Mode::dualPan));
    actions.add ("panAndWidth", "Track", "Pan and Width (one pan knob, width under it)", {}, stereoMode (StereoPan::Mode::width));
    actions.add ("fitTracks", "View", "Fit Tracks to Window", {}, withEdit ([this]
    {
        if (trackListPanel == nullptr)
            return;

        const auto h = trackListPanel->fitTracksToWindow();

        if (h <= TimelineMetrics::trackHeights[0].pixels)
            showStatus ("Too many tracks to fit: they're at Medium height and scroll");
    }));
    actions.add ("taller", "Track", "Taller Track", { KP (KP::upKey, cmd, 0) }, withEdit (stepHeight (1)));
    actions.add ("shorter", "Track", "Shorter Track", { KP (KP::downKey, cmd, 0) }, withEdit (stepHeight (-1)));

    // Each action's edits become one undo step named after it (actions that
    // name their own transaction still do; undo/redo mustn't start one).
    actions.beforeRun = [this] (const ActionList::Action& a)
    {
        if (edit != nullptr && a.id != "undo" && a.id != "redo")
            edit->getUndoManager().beginNewTransaction (a.name);
    };

    actions.restoreFromString (getSettings().getValue ("keymap"));
    actions.onChanged = [this] { getSettings().setValue ("keymap", actions.toString()); };
}

void MainComponent::toggleMarkersWindow()
{
    if (edit == nullptr)
        return;

    if (markersWindow == nullptr)
        markersWindow = std::make_unique<MarkersWindow> (*edit, [this] { addMarkerAtPlayhead(); });
    else if (markersWindow->isVisible())
        return markersWindow->setVisible (false);

    markersWindow->setVisible (true);
    markersWindow->toFront (true);
}

void MainComponent::toggleSmartControls()
{
    if (edit == nullptr)
        return;

    if (smartControlsWindow == nullptr)
        smartControlsWindow = std::make_unique<SmartControls::Window> (*edit, [this]
        {
            return edit != nullptr ? te::findTrackForID (*edit, editState.selectedTrackID) : nullptr;
        });
    else if (smartControlsWindow->isVisible())
        return smartControlsWindow->setVisible (false);

    smartControlsWindow->setVisible (true);
    smartControlsWindow->toFront (false);
}

void MainComponent::toggleUndoHistory()
{
    if (edit == nullptr)
        return;

    if (undoHistoryWindow == nullptr)
        undoHistoryWindow = std::make_unique<UndoHistoryWindow> (*edit);
    else if (undoHistoryWindow->isVisible())
        return undoHistoryWindow->setVisible (false);

    undoHistoryWindow->setVisible (true);
    undoHistoryWindow->toFront (true);
}

void MainComponent::openPieMenu()
{
    if (pieMenu != nullptr)
        return;

    // Held by its key (flick and let go), or opened from the menu (click a slice).
    int heldKey = 0;

    for (auto& k : actions.getKeys ("pieMenu"))
        if (juce::KeyPress::isKeyCurrentlyDown (k.getKeyCode()))
            heldKey = k.getKeyCode();

    const auto at = getLocalBounds().reduced (150).getConstrainedPoint (getMouseXYRelative());
    juce::Component::SafePointer<MainComponent> safe (this);

    pieMenu = std::make_unique<PieMenu::Ring> (actions, getSettings(), showingMixView ? "mix" : "edit", at, heldKey,
                                               [this] (const juce::String& id) { return isActionActive (id); },
                                               [safe] { if (safe != nullptr) safe->pieMenu.reset(); });
    addAndMakeVisible (*pieMenu);
    pieMenu->setBounds (getLocalBounds());
    pieMenu->grabKeyboardFocus();
}

bool MainComponent::isActionActive (const juce::String& id) const
{
    using Tool = AtijEdit::Tool;
    using Mode = AtijEdit::Mode;

    if (id == "toolSmart")  return editState.smartTool;
    if (id == "toolZoom")   return editState.tool == Tool::zoom;
    if (id == "toolTrim")   return editState.tool == Tool::trim;
    if (id == "toolSelect") return editState.tool == Tool::select;
    if (id == "toolGrab")   return editState.tool == Tool::grab;
    if (id == "toolScrub")  return editState.tool == Tool::scrub;
    if (id == "modeShuffle") return editState.mode == Mode::shuffle;
    if (id == "modeSlip")   return editState.mode == Mode::slip;
    if (id == "modeSpot")   return editState.mode == Mode::spot;
    if (id == "modeGrid")   return editState.mode == Mode::grid;
    if (id == "showEdit")   return ! showingMixView && ! showingMasterView;
    if (id == "showMix")    return showingMixView;
    if (id == "routingMatrix") return isShowingRoutingMatrix();
    return false;
}

void MainComponent::toggleRoutingMatrix()
{
    if (edit == nullptr)
        return;

    if (routingMatrixWindow == nullptr)
        routingMatrixWindow = std::make_unique<RoutingMatrix::Window> (*edit);
    else if (routingMatrixWindow->isVisible())
        return routingMatrixWindow->setVisible (false);

    routingMatrixWindow->setVisible (true);
    routingMatrixWindow->toFront (true);
}

void MainComponent::goToMarker (int number)
{
    if (edit == nullptr)
        return;

    if (auto* m = MarkersWindow::getSortedMarkers (*edit)[number - 1])
        edit->getTransport().setPosition (m->getPosition().getStart());
}

void MainComponent::stepMarker (int direction)
{
    if (edit == nullptr)
        return;

    auto now = edit->getTransport().getPosition().inSeconds();
    auto markers = MarkersWindow::getSortedMarkers (*edit);

    if (direction > 0)
    {
        for (auto* m : markers)
            if (m->getPosition().getStart().inSeconds() > now + 0.001)
                return edit->getTransport().setPosition (m->getPosition().getStart());
    }
    else
    {
        for (int i = markers.size(); --i >= 0;)
            if (markers[i]->getPosition().getStart().inSeconds() < now - 0.001)
                return edit->getTransport().setPosition (markers[i]->getPosition().getStart());
    }
}

void MainComponent::showActionsWindow()
{
    if (actionsWindow == nullptr)
        actionsWindow = std::make_unique<ActionsWindow> (actions);

    actionsWindow->showAndFocus();
}


void MainComponent::addMarkerAtPlayhead()
{
    if (edit == nullptr)
        return;

    edit->ensureMarkerTrack();
    auto& mm = edit->getMarkerManager();
    auto number = mm.getNextUniqueID();

    if (auto marker = mm.createMarker (number, edit->getTransport().getPosition(), {}, nullptr))
        marker->setName ("Marker " + juce::String (number));
}

void MainComponent::newMidiClip()
{
    if (edit == nullptr)
        return;

    auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID));

    if (track == nullptr)
        track = te::getAudioTracks (*edit).getFirst();

    if (track == nullptr)
        return;

    auto range = editState.timeSelection;

    if (range.isEmpty())
    {
        auto start = edit->getTransport().getPosition();
        auto& sig = edit->tempoSequence.getTimeSigAt (start);
        auto barBeats = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
        auto startBeat = edit->tempoSequence.toBeats (start);
        range = { start, edit->tempoSequence.toTime (startBeat + te::BeatDuration::fromBeats (barBeats)) };
    }

    if (auto clip = track->insertMIDIClip ("MIDI", range, nullptr))
    {
        editState.selectedClipID = clip->itemID;
        MidiEditor::open (*clip);
    }
}

bool MainComponent::hasSelectedMidiClip() const
{
    return edit != nullptr && dynamic_cast<te::MidiClip*> (AtijEdit::findSelectedClip (*edit, editState)) != nullptr;
}

void MainComponent::quantizeSelectedMidiClip()
{
    if (edit == nullptr)
        return;

    auto* clip = dynamic_cast<te::MidiClip*> (AtijEdit::findSelectedClip (*edit, editState));

    if (clip == nullptr)
        return;

    // Grid steps in beats ("1 Bar" follows the meter at the clip's start).
    auto step = AtijEdit::stepInBeats (*edit, editState.gridIndex, clip->getPosition().getStart().inSeconds());
    auto* um = &edit->getUndoManager();

    // Copy -- moving notes can reorder the sequence's array.
    juce::Array<te::MidiNote*> notes (clip->getSequence().getNotes());

    for (auto* n : notes)
    {
        auto start = n->getStartBeat().inBeats();
        auto snapped = std::round (start / step) * step;

        if (snapped != start)
            n->setStartAndLength (te::BeatPosition::fromBeats (snapped), n->getLengthBeats(), um);
    }
}

void MainComponent::deleteSelectedClip()
{
    if (edit == nullptr)
        return;

    if (auto* clip = AtijEdit::findSelectedClip (*edit, editState))
    {
        // The clip, and its edit group's matching clips.
        auto clips = TrackGroups::getEditPartners (*clip);
        clips.insert (0, clip);
        editState.selectedClipID = {};

        for (auto* c : clips)
        {
            auto range = c->getPosition().time;
            auto* track = c->getClipTrack();
            c->removeFromParent();

            // Shuffle: the clips after it slide left to close the gap.
            if (editState.mode == AtijEdit::Mode::shuffle && track != nullptr)
                AtijEdit::rippleClips (*track, range.getEnd(), -range.getLength());
        }
    }
}

// PT's Clip > Mute/Unmute (Ctrl+M): the selected clip and its edit group's.
void MainComponent::toggleSelectedClipMute()
{
    if (edit == nullptr)
        return;

    if (auto* clip = AtijEdit::findSelectedClip (*edit, editState))
    {
        const bool mute = ! clip->isMuted();
        clip->setMuted (mute);

        for (auto* p : TrackGroups::getEditPartners (*clip))
            p->setMuted (mute);
    }
}

// PT's Trim Clip to Selection (Ctrl+T): the selected clip keeps only the
// part inside the time selection, its audio staying where it was.
void MainComponent::trimSelectedClipToSelection()
{
    if (edit == nullptr || editState.timeSelection.isEmpty())
        return;

    auto* clip = AtijEdit::findSelectedClip (*edit, editState);

    if (clip == nullptr)
        return;

    auto clips = TrackGroups::getEditPartners (*clip);
    clips.insert (0, clip);

    for (auto* c : clips)
    {
        const auto range = c->getEditTimeRange();
        const auto keep = range.getIntersectionWith (editState.timeSelection);

        if (keep.isEmpty() || keep == range)
            continue;

        c->setStart (keep.getStart(), true, false); // true: the audio stays put
        c->setEnd (keep.getEnd(), true);
    }
}

// PT's Heal Separation (Ctrl+H): joins the selected clip with a neighbour
// that continues it seamlessly -- the same file, butted up, picking up where
// it leaves off (what Separate made of one clip).
void MainComponent::healSelectedClip()
{
    if (edit == nullptr)
        return;

    auto* clip = dynamic_cast<te::WaveAudioClip*> (AtijEdit::findSelectedClip (*edit, editState));
    auto* track = clip != nullptr ? clip->getClipTrack() : nullptr;

    if (track == nullptr)
        return;

    constexpr double tolerance = 1.0e-4; // seconds

    // b continues a: same file, starts where a ends, its audio picking up where a's stops.
    auto continues = [] (te::WaveAudioClip& a, te::WaveAudioClip& b)
    {
        const auto aPos = a.getPosition(), bPos = b.getPosition();

        return a.getOriginalFile() == b.getOriginalFile()
            && std::abs ((aPos.getEnd() - bPos.getStart()).inSeconds()) < tolerance
            && std::abs (b.getSpeedRatio() - a.getSpeedRatio()) < 1.0e-9
            && std::abs (bPos.getOffset().inSeconds() - (aPos.getOffset().inSeconds() + aPos.getLength().inSeconds())) < tolerance; // offsets are in timeline time
    };

    juce::Array<te::Clip*> clips (track->getClips());

    for (int pass = 0; pass < 2; ++pass)
    {
        for (auto* other : clips)
        {
            auto* wave = dynamic_cast<te::WaveAudioClip*> (other);

            if (wave == nullptr || wave == clip)
                continue;

            if (continues (*clip, *wave))          // the next piece: take it in
            {
                const auto end = wave->getPosition().getEnd();
                wave->removeFromParent();
                clip->setEnd (end, true);
                clips.removeFirstMatchingValue (other);
                break;
            }

            if (continues (*wave, *clip))          // the previous piece: reach back over it
            {
                const auto start = wave->getPosition().getStart();
                wave->removeFromParent();
                clip->setStart (start, true, false);
                clips.removeFirstMatchingValue (other);
                break;
            }
        }
    }
}

void MainComponent::createFloatingTransport()
{
    if (edit == nullptr)
        return;

    floatingTransport = std::make_unique<FloatingTransport> (*edit, editState, [this] { saveFloatingTransportState(); resized(); });
    floatingTransport->onKey = [this] (const juce::KeyPress& k) { return keyPressed (k); }; // Space etc. work from it too

    if (auto saved = getSettings().getValue ("floatingTransportBounds"); saved.isNotEmpty())
        floatingTransport->restoreWindowStateFromString (saved);

    floatingTransport->setVisible (true);
}

// A colour theme (Themes.h), live: the palette and the global look change,
// then the session's panels are rebuilt (some copy colours when they're
// made) and every window repaints. Saved for the next start.
void MainComponent::applyTheme (const juce::String& name)
{
    Themes::apply (name);
    Themes::save (Themes::currentName());
    themeApplied();
}

// The Theme Editor's work in progress: shown, not remembered as the choice.
void MainComponent::applyTheme (const Themes::Theme& theme, bool remember)
{
    Themes::apply (theme);

    if (remember)
        Themes::save (theme.name);

    themeApplied();
}

// Everything redrawn (and rebuilt: themes change the layout too).
void MainComponent::themeApplied()
{

    if (auto* lnf = dynamic_cast<PTLookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel()))
        lnf->refreshColours();

    if (edit != nullptr)
    {
        const bool mix = showingMixView, master = showingMasterView;
        saveFloatingTransportState();
        floatingTransport.reset();
        transportBar.reset();
        rulerBar.reset();
        trackListPanel.reset();
        mixWindow.reset();   // (it shows the mixer about to go)
        mixPanel.reset();
        masterPanel.reset();
        rebuildEditUI();

        if (mix)         showMixView();
        else if (master) showMasterView();
    }

    editToolbar.updateButtonStates();

    for (int i = 0; i < juce::Desktop::getInstance().getNumComponents(); ++i)
        if (auto* c = juce::Desktop::getInstance().getComponent (i))
        {
            c->sendLookAndFeelChange();
            c->repaint();
        }

    resized();
    repaint();
}

// Toolbar controls shown or hidden (ToolbarLayout.h): every bar lays out again.
void MainComponent::toolbarLayoutChanged()
{
    editToolbar.resized();

    if (transportBar != nullptr)
        transportBar->resized();

    if (floatingTransport != nullptr)
        if (auto* content = floatingTransport->getContentComponent())
            content->resized();

    resized();
    repaint();
}

// Window layouts: what's shown, saved in the app's settings (not the session,
// so a layout works in every session).
namespace
{
    const char* const layoutBoolKeys[] = { "tracksListVisible", "clipsListVisible", "mediaBrowserVisible", "insertsColumnVisible",
                                           "rulerMeter", "rulerTempo", "rulerChords",
                                           "mixViewIO", "mixViewPan", "mixViewInserts", "mixViewNarrow", "toolbarOneRowV2", "mixViewComments", "mixViewConsole",
                                           "rulerArranger" };
    const bool layoutBoolDefaults[] = { true, true, false, true, true, true, true, true, true, true, false, true, true, true, true };
    static_assert (std::size (layoutBoolKeys) == std::size (layoutBoolDefaults));
}

void MainComponent::showStatus (const juce::String& message)
{
    if (auto* previous = statusBubble.getComponent())   // one at a time
        delete previous;

    auto* bubble = new juce::BubbleMessageComponent (250);   // deletes itself when done
    statusBubble = bubble;
    addChildComponent (bubble);
    juce::AttributedString text;
    text.append (message, juce::FontOptions (14.0f), PT::textPrimary);
    bubble->showAt (juce::Rectangle<int> (getWidth() / 2, 56, 1, 1), text, 2500, true, true);
}

bool MainComponent::hasWindowLayout (int n)
{
    return getSettings().containsKey ("windowLayout" + juce::String (n));
}

void MainComponent::saveWindowLayout (int n)
{
    juce::XmlElement xml ("LAYOUT");
    auto& s = getSettings();

    for (int i = 0; i < (int) std::size (layoutBoolKeys); ++i)
        xml.setAttribute (layoutBoolKeys[i], s.getBoolValue (layoutBoolKeys[i], layoutBoolDefaults[i]));

    xml.setAttribute ("view", showingMasterView ? "master" : showingMixView ? "mix" : "edit");
    xml.setAttribute ("toolbarHidden", ToolbarLayout::state().hidden.joinIntoString (","));
    xml.setAttribute ("floatingTransport", isShowingFloatingTransport());
    xml.setAttribute ("pixelsPerSecond", timelineView.pixelsPerSecond);
    xml.setAttribute ("markersWindow", isShowingMarkersWindow());

    if (floatingTransport != nullptr)
        xml.setAttribute ("floatingTransportBounds", floatingTransport->getWindowStateAsString());

    s.setValue ("windowLayout" + juce::String (n), xml.toString (juce::XmlElement::TextFormat().singleLine()));
    showStatus ("Saved layout " + juce::String (n));
}

void MainComponent::recallWindowLayout (int n)
{
    auto& s = getSettings();
    auto xml = juce::parseXML (s.getValue ("windowLayout" + juce::String (n)));

    if (xml == nullptr)
    {
        showStatus ("Layout " + juce::String (n) + " is empty");
        return;
    }

    for (int i = 0; i < (int) std::size (layoutBoolKeys); ++i)
        s.setValue (layoutBoolKeys[i], xml->getBoolAttribute (layoutBoolKeys[i], layoutBoolDefaults[i]));

    TimelineMetrics::insertsColumnOn = s.getBoolValue ("insertsColumnVisible", true);
    TimelineMetrics::showMeterRuler  = s.getBoolValue ("rulerMeter", true);
    TimelineMetrics::showTempoRuler  = s.getBoolValue ("rulerTempo", true);
    TimelineMetrics::showChordsRuler = s.getBoolValue ("rulerChords", true);
    TimelineMetrics::showArrangerRuler = s.getBoolValue ("rulerArranger", true);
    MixViews::io      = s.getBoolValue ("mixViewIO", true);
    MixViews::pan     = s.getBoolValue ("mixViewPan", true);
    MixViews::inserts = s.getBoolValue ("mixViewInserts", true);
    MixViews::comments = s.getBoolValue ("mixViewComments", true);
    MixViews::console = s.getBoolValue ("mixViewConsole", true);
    MixViews::narrow  = s.getBoolValue ("mixViewNarrow", false);

    ToolbarLayout::state().oneRow = s.getBoolValue ("toolbarOneRowV2", true);
    ToolbarLayout::state().hidden = juce::StringArray::fromTokens (xml->getStringAttribute ("toolbarHidden"), ",", {});
    ToolbarLayout::state().hidden.removeEmptyStrings();
    ToolbarLayout::changed();

    timelineView.pixelsPerSecond = juce::jlimit (TimelineMetrics::minPixelsPerSecond, TimelineMetrics::maxPixelsPerSecond,
                                                 xml->getDoubleAttribute ("pixelsPerSecond", timelineView.pixelsPerSecond));

    if (xml->getBoolAttribute ("floatingTransport") != isShowingFloatingTransport())
        toggleFloatingTransport();

    if (floatingTransport != nullptr && xml->hasAttribute ("floatingTransportBounds"))
        floatingTransport->restoreWindowStateFromString (xml->getStringAttribute ("floatingTransportBounds"));

    if (xml->getBoolAttribute ("markersWindow") != isShowingMarkersWindow())
        toggleMarkersWindow();

    auto view = xml->getStringAttribute ("view");

    if (view == "mix")          showMixView();
    else if (view == "master")  showMasterView();
    else                        showEditView();

    viewsChanged();

    if (trackListPanel != nullptr)
        trackListPanel->headerWidthChanged();

    showStatus ("Layout " + juce::String (n));
}

// A ruler row or a Mix window section shown or hidden: lay everything out again.
void MainComponent::viewsChanged()
{
    if (mixPanel != nullptr)
    {
        mixPanel->resized();

        for (auto* c : mixPanel->getChildren())
            c->resized();
    }

    if (rulerBar != nullptr)
        rulerBar->repaint();

    resized();
    repaint();
}

void MainComponent::saveFloatingTransportState()
{
    if (floatingTransport == nullptr)
        return;

    getSettings().setValue ("floatingTransportOpen", floatingTransport->isVisible());
    getSettings().setValue ("floatingTransportBounds", floatingTransport->getWindowStateAsString());
}

void MainComponent::toggleFloatingTransport()
{
    if (floatingTransport == nullptr)
        createFloatingTransport();
    else
        floatingTransport->setVisible (! floatingTransport->isVisible());

    saveFloatingTransportState();
    resized();   // the docked transport makes way for it, or comes back
}

void MainComponent::toggleDockedTransport()
{
    // One transport or the other: docking it closes the floating one.
    if (transportBar != nullptr)
        toggleFloatingTransport();
}

void MainComponent::createFadesFromSelection()
{
    if (edit == nullptr || editState.timeSelection.isEmpty())
        return;

    juce::Array<te::ClipTrack*> tracks;

    if (auto* selected = te::findTrackForID (*edit, editState.selectedTrackID))
    {
        for (auto* t : TrackGroups::withEditGroup (*selected))
            if (auto* ct = dynamic_cast<te::ClipTrack*> (t))
                tracks.add (ct);
    }
    else
    {
        for (auto* t : te::getAudioTracks (*edit))
            tracks.add (t);
    }

    edit->getUndoManager().beginNewTransaction ("Create Fades");

    for (auto* t : tracks)
        Fades::createFades (*t, editState.timeSelection);
}

void MainComponent::stripSilenceSelectedClip()
{
    if (edit != nullptr)
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (AtijEdit::findSelectedClip (*edit, editState)))
            ClipTools::showStripSilenceDialog (*ac);
}

void MainComponent::splitSelectedClipAtTransients()
{
    if (edit != nullptr)
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (AtijEdit::findSelectedClip (*edit, editState)))
        {
            edit->getUndoManager().beginNewTransaction ("Split at Transients");
            ClipTools::splitAtTransients (*ac);
        }
}

void MainComponent::quantizeClipStarts()
{
    if (edit == nullptr)
        return;

    if (auto* track = dynamic_cast<te::ClipTrack*> (te::findTrackForID (*edit, editState.selectedTrackID)))
    {
        edit->getUndoManager().beginNewTransaction ("Quantize Clip Starts");
        ClipTools::quantizeClipStarts (*track, editState.timeSelection, editState);
    }
}

void MainComponent::tabToTransient (int direction)
{
    if (edit == nullptr)
        return;

    auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID));

    if (track == nullptr)
        return;

    auto now = edit->getTransport().getPosition().inSeconds();
    auto times = ClipTools::getTrackTransients (*track);
    std::optional<double> target;

    if (direction > 0)
    {
        for (auto t : times)
            if (t > now + 0.001) { target = t; break; }
    }
    else
    {
        for (auto it = times.rbegin(); it != times.rend(); ++it)
            if (*it < now - 0.001) { target = *it; break; }
    }

    if (target)
        edit->getTransport().setPosition (te::TimePosition::fromSeconds (*target));
}

void MainComponent::splitAtPlayhead()
{
    if (edit == nullptr)
        return;

    auto t = edit->getTransport().getPosition();

    auto splitIfUnder = [t] (te::Clip& clip)
    {
        auto r = clip.getEditTimeRange();

        if (r.getStart() < t && t < r.getEnd())
            if (auto* ct = clip.getClipTrack())
                ct->splitClip (clip, ClipProcess::snapToZeroCrossings ? ClipProcess::nearestZeroCrossing (clip, t) : t);
    };

    // The selected clip if there is one; otherwise every clip under the
    // playhead on the selected track (PT separates on selected tracks).
    if (auto* clip = AtijEdit::findSelectedClip (*edit, editState))
    {
        auto partners = TrackGroups::getEditPartners (*clip);
        splitIfUnder (*clip);

        for (auto* p : partners)
            splitIfUnder (*p);

        return;
    }

    if (auto* selected = te::findTrackForID (*edit, editState.selectedTrackID))
    {
        for (auto* t : TrackGroups::withEditGroup (*selected))
        {
            if (auto* track = dynamic_cast<te::AudioTrack*> (t))
            {
                juce::Array<te::Clip*> clips (track->getClips()); // copy -- splitting adds clips

                for (auto* clip : clips)
                    splitIfUnder (*clip);
            }
        }
    }
}

bool MainComponent::hasSelectedClip() const
{
    return edit != nullptr && AtijEdit::findSelectedClip (*edit, editState) != nullptr;
}

void MainComponent::copySelectedClip()
{
    if (edit == nullptr)
        return;

    if (auto* clip = AtijEdit::findSelectedClip (*edit, editState))
    {
        clipboardClip = clip->state.createCopy();

        if (auto* audioClip = dynamic_cast<te::AudioClipBase*> (clip))
            clipboardClip.setProperty (te::IDs::source,
                                       audioClip->getSourceFileReference().getFile().getFullPathName(), nullptr);
    }
}

void MainComponent::setTestSelection (double start, double end, const juce::Array<int>& trackNumbers)
{
    auto tracks = te::getAudioTracks (*edit);
    editState.timeSelection = { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (end) };
    editState.selectionTracks.clearQuick();
    editState.selectedClipID = {};

    for (auto n : trackNumbers)
        if (auto* t = tracks[n - 1])
            editState.selectionTracks.add (t->itemID);

    edit->getTransport().setPosition (te::TimePosition::fromSeconds (start));
}

void MainComponent::setTestPicks (const juce::Array<int>& trackNumbers)
{
    auto tracks = te::getAudioTracks (*edit);
    editState.selectedTracks.clearQuick();

    for (auto n : trackNumbers)
        if (auto* t = tracks[n - 1])
            editState.selectedTracks.add (t->itemID);

    editState.selectedTrackID = editState.selectedTracks.isEmpty() ? te::EditItemID() : editState.selectedTracks.getFirst();

    if (trackListPanel != nullptr)
        trackListPanel->repaint();
}

bool MainComponent::hasRangeSelection() const
{
    return edit != nullptr && ! editState.timeSelection.isEmpty() && AtijEdit::findSelectedClip (*edit, editState) == nullptr;
}

juce::Array<te::AudioTrack*> MainComponent::getRangeTracks()
{
    juce::Array<te::AudioTrack*> result;

    for (auto* t : te::getAudioTracks (*edit))
        if (editState.selectionCovers (t->itemID))
            result.add (t);

    return result;
}

int MainComponent::rangePasteBaseIndex()
{
    auto tracks = te::getAudioTracks (*edit);

    for (int i = 0; i < tracks.size(); ++i)
        if (editState.selectionTracks.contains (tracks[i]->itemID))
            return i;

    for (int i = 0; i < tracks.size(); ++i)
        if (tracks[i]->itemID == editState.selectedTrackID)
            return i;

    return 0;
}

void MainComponent::copyRange()
{
    auto tracks = te::getAudioTracks (*edit);
    auto covered = getRangeTracks();

    if (covered.isEmpty())
        return;

    const int base = tracks.indexOf (covered.getFirst());
    const double s = editState.timeSelection.getStart().inSeconds(), e = editState.timeSelection.getEnd().inSeconds();
    rangeClipboard.clear();

    for (auto* t : covered)
        for (auto* c : t->getClips())
        {
            auto pos = c->getPosition();
            const double cs = pos.getStart().inSeconds(), ce = pos.getEnd().inSeconds();

            if (ce <= s || cs >= e)
                continue;

            auto state = c->state.createCopy();

            if (auto* audioClip = dynamic_cast<te::AudioClipBase*> (c))
                state.setProperty (te::IDs::source, audioClip->getSourceFileReference().getFile().getFullPathName(), nullptr);

            rangeClipboard.push_back ({ tracks.indexOf (t) - base, state, cs - s, juce::jmax (cs, s) - s, juce::jmin (ce, e) - s });
        }

    rangeClipboardLength = e - s;
    clipboardIsRange = true;
}

void MainComponent::clearRange()
{
    auto range = editState.timeSelection;

    for (auto* t : getRangeTracks())
    {
        t->deleteRegion (range, nullptr);

        // Shuffle: what follows slides left to close the gap.
        if (editState.mode == AtijEdit::Mode::shuffle)
            AtijEdit::rippleClips (*t, range.getEnd(), -range.getLength());
    }
}

void MainComponent::pasteRange (te::TimePosition at, int baseIndex)
{
    auto tracks = te::getAudioTracks (*edit);
    const double a = at.inSeconds();
    const auto length = te::TimeDuration::fromSeconds (rangeClipboardLength);

    // Make room on each track it lands on: Shuffle pushes what's there to the
    // right; the other modes paste over it, as PT does.
    juce::Array<te::AudioTrack*> targets;

    for (auto& rc : rangeClipboard)
        if (auto* t = tracks[baseIndex + rc.trackOffset])
            targets.addIfNotAlreadyThere (t);

    for (auto* t : targets)
    {
        if (editState.mode == AtijEdit::Mode::shuffle)
            AtijEdit::rippleClips (*t, at, length);
        else
            t->deleteRegion ({ at, at + length }, nullptr);
    }

    for (auto& rc : rangeClipboard)
    {
        auto* t = tracks[baseIndex + rc.trackOffset];

        if (t == nullptr)
            continue;

        auto state = rc.state.createCopy();
        te::EditItemID::remapIDs (state, nullptr, *edit);
        auto* clip = t->insertClipWithState (state);

        if (clip == nullptr)
            continue;

        clip->setStart (te::TimePosition::fromSeconds (a + rc.startRel), false, true);

        // Keep only the part that was inside the selection.
        const auto keepStart = te::TimePosition::fromSeconds (a + rc.keepStartRel);
        const auto keepEnd = te::TimePosition::fromSeconds (a + rc.keepEndRel);

        if (clip->getPosition().getStart() < keepStart)
            clip->trimAwayOverlap ({ clip->getPosition().getStart(), keepStart });

        if (clip->getPosition().getEnd() > keepEnd)
            clip->trimAwayOverlap ({ keepEnd, clip->getPosition().getEnd() });
    }
}

// PT's Duplicate (Ctrl+D) on a selection: a copy straight after it, and the
// selection moves onto the copy so pressing it again keeps going.
void MainComponent::duplicateRange()
{
    auto range = editState.timeSelection;
    auto covered = getRangeTracks();

    if (covered.isEmpty())
        return;

    copyRange();
    pasteRange (range.getEnd(), te::getAudioTracks (*edit).indexOf (covered.getFirst()));
    editState.timeSelection = { range.getEnd(), range.getEnd() + range.getLength() };
}

void MainComponent::cutSelectedClip()
{
    copySelectedClip();
    deleteSelectedClip();
}

void MainComponent::pasteClip()
{
    if (edit == nullptr || ! clipboardClip.isValid())
        return;

    auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, editState.selectedTrackID));

    if (track == nullptr)
        track = te::getAudioTracks (*edit).getFirst();

    if (track == nullptr)
        return;

    auto state = clipboardClip.createCopy();
    te::EditItemID::remapIDs (state, nullptr, *edit);

    if (auto* clip = track->insertClipWithState (state))
    {
        auto at = edit->getTransport().getPosition();
        clip->setStart (at, false, true);
        editState.selectedClipID = clip->itemID;

        // Shuffle: make room -- everything from the paste point on moves right.
        if (editState.mode == AtijEdit::Mode::shuffle)
            AtijEdit::rippleClips (*track, at, clip->getPosition().getLength(), clip);
    }
}

void MainComponent::duplicateSelectedClip()
{
    if (edit == nullptr)
        return;

    if (auto* clip = AtijEdit::findSelectedClip (*edit, editState))
    {
        // Every clip of the edit group goes after the selected one's end,
        // keeping their offsets to it.
        auto end = clip->getPosition().getEnd();
        auto shift = end - clip->getPosition().getStart();
        auto clips = TrackGroups::getEditPartners (*clip);
        clips.insert (0, clip);

        for (auto* c : clips)
        {
            auto at = c->getPosition().getStart() + shift;

            if (auto copy = te::duplicateClip (*c))
            {
                copy->setStart (at, false, true);

                if (c == clip)
                    editState.selectedClipID = copy->itemID;

                if (editState.mode == AtijEdit::Mode::shuffle)
                    if (auto* track = copy->getClipTrack())
                        AtijEdit::rippleClips (*track, at, copy->getPosition().getLength(), copy.get());
            }
        }
    }
}

void MainComponent::repeatSelectedClip()
{
    if (edit == nullptr || AtijEdit::findSelectedClip (*edit, editState) == nullptr)
        return;

    auto* window = new juce::AlertWindow ("Repeat", "Number of repeats:", juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("times", "2");
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<juce::AlertWindow> sw (window);
    juce::Component::SafePointer<MainComponent> sp (this);

    window->enterModalState (true, juce::ModalCallbackFunction::create ([sw, sp] (int result)
    {
        if (result != 1 || sw == nullptr || sp == nullptr || sp->edit == nullptr)
            return;

        auto times = juce::jlimit (1, 99, sw->getTextEditorContents ("times").getIntValue());

        if (auto* clip = AtijEdit::findSelectedClip (*sp->edit, sp->editState))
        {
            sp->edit->getUndoManager().beginNewTransaction ("Repeat Clip");

            if (auto* last = AtijEdit::repeatClip (*clip, times, sp->editState.mode))
                sp->editState.selectedClipID = last->itemID;
        }
    }), true);

    focusAlertTextField (*window, "times");
}

void MainComponent::nudgeSelectedClip (int direction)
{
    if (edit == nullptr)
        return;

    if (auto* clip = AtijEdit::findSelectedClip (*edit, editState))
    {
        auto start = clip->getPosition().getStart().inSeconds();
        auto newStart = AtijEdit::offsetBySteps (*edit, editState.nudgeIndex, start, direction);
        auto delta = te::TimeDuration::fromSeconds (newStart - start);
        auto clips = TrackGroups::getEditPartners (*clip);
        clips.insert (0, clip);

        for (auto* c : clips)
        {
            auto cStart = c->getPosition().getStart();

            if (cStart + delta < te::TimePosition())
                continue;

            // Shuffle: the clip carries everything after it along, keeping
            // the clips butted together.
            if (editState.mode == AtijEdit::Mode::shuffle)
                if (auto* track = c->getClipTrack())
                    AtijEdit::rippleClips (*track, c->getPosition().getEnd(), delta, c);

            c->setStart (cStart + delta, false, true);
        }
    }
}

void MainComponent::showPluginManager()
{
    PluginHosting::showPluginScanner (engine);
}

void MainComponent::showAudioSettings()
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = "Audio Settings";
    o.dialogBackgroundColour = PT::panelBg;
    o.content.setOwned (new juce::AudioDeviceSelectorComponent (engine.getDeviceManager().deviceManager,
                                                                 0, 512, 1, 512, false, false, true, true));
    o.content->setSize (450, 500);
    o.launchAsync();
}
