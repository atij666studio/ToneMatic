#pragma once

#include "Sidebars.h"
#include <JuceHeader.h>
#include "RemoteControl.h"
#include "TransportBar.h"
#include "EditToolbar.h"
#include "ui/HardwareStyle.h"
#include "Themes.h"
#include "RulerBar.h"
#include "FloatingTransport.h"
#include "ActionsWindow.h"
#include "MarkersWindow.h"
#include "UndoHistoryWindow.h"
#include "RoutingMatrix.h"
#include "PieMenu.h"
#include "TrackAlign.h"
#include "MonitorSection.h"
#include "SessionCleanup.h"
#include "CueMixes.h"
#include "MidiSync.h"
#include "NoiseReduction.h"
#include "AlignTools.h"
#include "ClipProcess.h"
#include "Timecode.h"
#include "ClipRename.h"
#include "SongKey.h"
#include "SongTranspose.h"
#include "ChordTools.h"
#include "NoteExtras.h"
#include "Microtuning.h"
#include "MidiTransform.h"
#include "Modulators.h"
#include "AutomationItems.h"
#include "ClipAliases.h"
#include "SessionVersions.h"
#include "OscControl.h"
#include "SyncIn.h"
#include "LinkSync.h"
#include "MasterPrint.h"
#include "Assistant.h"
#include "SmartControls.h"
#include "TrackListPanel.h"
#include "MixPanel.h"
#include "MasterPanel.h"
#include "TimelineMetrics.h"
#include "PluginHosting.h"
#include "SessionFiles.h"
#include "EditState.h"
#include "AppInfo.h"
#include "MediaBrowser.h"

namespace te = tracktion;

// Top-level window content: owns the engine and the current session (Edit),
// and hosts the session bar, edit toolbar, transport, ruler and track list.
class MainComponent : public juce::Component,
                      public juce::DragAndDropContainer, // drags from the Workspace browser
                      private juce::FocusChangeListener,
                      private juce::Timer
{
public:
    // conversionOnly: no session and no UI timers -- just an engine for
    // convertForeignProject() (the --convert command line).
    explicit MainComponent (bool conversionOnly = false);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;

    // Public so MainMenuBar can drive the same actions the toolbar
    // buttons use -- one place each action actually happens.
    void createNewEdit (juce::File file = {});
    void openSession();
    void openSessionFile (const juce::File&); // e.g. from the command line

    // File > Open Project from Another DAW: converts a Reaper (and, as they
    // land, Pro Tools / AAF / energyXT...) project into a new untitled
    // session named after it, then reports what did and didn't come across.
    // Saving it the first time asks where to put it, and gathers its audio.
    void openForeignProject();
    void openForeignProjectFile (const juce::File&);

    // The conversion itself, without touching the open session: writes
    // `sessionFile` and fills `report` (or the error). Also used by the
    // command line: ToneMatic --convert <project> <out.tracktionedit> [--bounce <mix.wav>]
    // (bounceTo: also render the converted session's mix there).
    // ToneMatic --bounce <session> <out.wav>: renders a saved session the
    // way Bounce to Disk does, without a window (for checking sessions).
    bool bounceSession (const juce::File& sessionFile, const juce::File& out, juce::String& report);

    // ToneMatic --snapshot <session> <plugin type> <out.png>: draws the window of
    // the session's first plugin of that type to a PNG (checking plugin UIs
    // without opening windows or the audio device).
    // ToneMatic --pitch-test <session> <out.wav> <view.png>: the Pitch Editor's
    // analysis + Correct All on the first audio clip, then a bounce.
    bool pitchTestSession (const juce::File& sessionFile, const juce::File& out, const juce::File& png, juce::String& report);

    // ToneMatic --play-test <session> <out.wav> <speed %> <keep pitch 0/1> <seconds>:
    // plays the session through the real playback engine (a hosted audio device,
    // driven block by block in real time) with Varispeed set, recording the output.
    void startPlayTest (const juce::File& sessionFile, const juce::File& out, double percent, bool keepPitch,
                        double seconds, std::function<void (bool ok, juce::String report)> done);
    std::shared_ptr<void> playTest;

    struct SessionTab
    {
        std::unique_ptr<te::Edit> edit;   // empty for the shown one (that's `edit`)
        juce::File file;
    };

    std::vector<std::unique_ptr<SessionTab>> sessionTabs;   // (empty: one session, no tab bar)
    int activeTab = 0;
    std::unique_ptr<te::Edit>* parkOldEditInto = nullptr;   // setEdit keeps the old Edit here instead of freeing it
    juce::OwnedArray<juce::TextButton> tabButtons;
    juce::TextButton newTabButton { "+" };
    void ensureTabs();
    void updateTabBar();
    void mouseDown (const juce::MouseEvent&) override;   // (right-click on a tab)

    bool snapshotPluginWindow (const juce::File& sessionFile, const juce::String& pluginType, const juce::File& out, juce::String& report);

    // ToneMatic --batch <strip-silence|split-transients> <session> <out>:
    // runs the clip tool (ClipTools.h, default settings) on every audio
    // clip and saves the result as <out>.
    void runWarpTest (const juce::File& session, const juce::File& out, std::function<void (juce::String, bool)> done);   // --batch warp
    Assistant::Host assistantHost();
    void runOscTest (const juce::File& session, const juce::File& out, std::function<void (juce::String, bool)> done);   // --batch osc
    void runClipProcessTest (const juce::File& session, const juce::File& out, std::function<void (juce::String, bool)> done);   // --batch clip-process
    bool batchProcessSession (const juce::String& action, const juce::File& sessionFile,
                              const juce::File& out, juce::String& report, te::TimeRange range = {});

    bool convertForeignProject (const juce::File& source, const juce::File& sessionFile, juce::String& report,
                                const juce::File& bounceTo = {});
    // Save on a session that's still the temporary "Untitled" one goes
    // through Save As instead, so work is never left only in the app's
    // hidden temp folder. onDone(true) once the session is on disk;
    // onDone(false) if it failed or the user cancelled the file dialog.
    void saveEdit (std::function<void (bool)> onDone = nullptr);
    void saveEditAs (std::function<void (bool)> onDone = nullptr);

    // Runs action straight away if there's nothing unsaved; otherwise asks
    // Save / Don't Save / Cancel first, and only runs it for the first two.
    // Used before quitting, opening, or starting a new session.
    void runAfterConfirmingUnsavedChanges (std::function<void()> action);

    // Reaper's project tabs: sessions open side by side (File > Open Session
    // in New Tab...); the one shown is `edit`, the others wait loaded, their
    // audio engines released. Quitting asks about any with unsaved changes.
    void openSessionInNewTab (const juce::File&);   // (no file: a new untitled session)

    // File > Versions: the session's saved versions, to open in a tab (SessionVersions.h).
    void addVersionsMenu (juce::PopupMenu&);
    void switchToTab (int index);
    void closeTab (int index);
    int getNumTabs() const     { return juce::jmax (1, (int) sessionTabs.size()); }
    int getActiveTab() const   { return activeTab; }
    juce::String getTabName (int index) const;
    void confirmOtherTabsThen (std::function<void()> action);

    // Reaper's subprojects (Subprojects.h).
    void insertSubproject();
    void refreshSubprojects();
    juce::String renderSubproject (const juce::File& session, const juce::File& out);
    void showSessionInTab (const juce::File&);   // its tab if it's open, else a new one

    std::unique_ptr<RemoteControl::Server> remote;   // Options > Phone / Tablet Remote
    void showAudioSettings();
    void showPluginManager();
    void showEditView();
    void showMixView();
    void addTrack();

    // PT's Instrument track: a new track named "Inst N" with ToneMatic
    // Instruments (a grand piano to start) and the first MIDI input selected (if there is
    // one), selected and ready for New MIDI Clip / recording.
    void addInstrumentTrack();

    // The same with the built-in ToneMatic Sampler, its window open to drop a sample on.
    void addSamplerTrack();
    void addSynthTrack();   // the 4OSC synth

    // An audio track ready for a singer: Tune (natural speed) -> DeEss ->
    // compressor -> EQ, with Doubler and Harmony bypassed in the chain to switch on.
    void addVocalTrack();
    void addAuxTrack();

    // Logic's New Tracks dialog: a type, how many, an optional name, arm them.
    void showNewTracksDialog();

    // Scripts (Scripting.h): each .lua in the Scripts folder is an action.
    void refreshScriptActions();
    void runScript (const juce::File&);
    void showNewCustomActionDialog();

    // --make-test-session: a self-made session for the headless tests (TestSession.h).
    bool makeTestSession (const juce::File& folder, juce::String& report);
    void addTracks (int type, int count, const juce::String& name, bool arm);   // (the dialog's work; types as in the dialog)
    void batchRenameClips();
    void batchRenameTracks();
    void saveCopyIn();   // File > Save Copy In... (SessionFiles::saveCopyIn)
    void relinkAudio();  // File > Relink Missing Audio... (SessionFiles::relink)   // PT's Batch Track Rename: a pattern with numbering, find / replace    // PT's Aux Input: a track receiving on its own bus, fed by the selected tracks' sends
    te::AudioTrack* addInstrumentTrackWith (const juce::String& xmlType, const juce::String& baseName);

    // Logic's drum track: "Drums N" with the built-in kit (DrumKit.h) and
    // a one-bar pattern at the playhead, open in the step sequencer.
    void addDrumTrack();

    // Logic's track presets: a track set up for the instrument (types 8+ in
    // the New Tracks dialog) -- a guitar or bass through AtiNAMatiC, a piano,
    // organ, strings... ready to play. Returns the track.
    te::AudioTrack* addPatchTrack (int type);
    void openStepSequencer();

    // A new track "Amp N" with the AtiNAMatiC Player on it (returns the player).
    te::Plugin* addAmpTrack();
    // TONE3000's library (AmpPlayer.h), loading into the selected track's amp player.
    void openTone3000();

    // The Chords ruler (ChordTrack.h): type a chord at the playhead, detect
    // the chords of the selected MIDI clip, or write the chords (the time
    // selection's, else all of them) as a MIDI clip on the selected track
    // -- pattern 0 pad, 1 every beat, 2 8th notes, each with a bass note.
    void addChordAtPlayhead();
    void detectChordsFromSelectedClip();
    void createMidiFromChords (int pattern);
    static std::pair<double, double> getChordSpan (te::Edit&); // first chord .. a bar after the last, in beats
    void autoRouteInputs();

    // File > Import Audio: each chosen file lands on its own new track,
    // starting at the playhead, copied into the session's Audio Files.
    void importAudio();

    // PT's Bounce to Disk: renders the time selection (or, with none, the
    // whole session) through every track, insert and the master fader to
    // a 24-bit WAV at the current sample rate.
    void bounceToDisk();
    void deleteSelectedTrack();
    void deleteSelectedClip();
    void toggleSelectedClipMute();
    void trimSelectedClipToSelection();
    void healSelectedClip();

    // Logic's Create Track Stack: puts the selected track in a new summing
    // stack (see TrackStacks.h).
    void stackSelectedTracks (bool summing);
    void unstackSelectedTracks();

    // Session and track templates (Templates.h).
    void saveSessionAsTemplate();
    void showExportDialog (int defaultLevel = 0); // File > Export... (ExportDialog.h); defaultLevel: see Export::Dialog::show
    void newSessionFromTemplate (int index);   // into Templates::list (false)
    void newTrackFromTemplate (int index);     // into Templates::list (true)

    // Track > Groups (TrackGroups.h): New Group..., and per group: active
    // on/off, Edit..., Delete. Item ids are idBase + an offset that
    // groupsMenuItemChosen() takes back.
    // Options > MIDI Recording: merge / replace / takes, and input quantize,
    // for every MIDI input (Logic's / PT's MIDI record options).
    juce::PopupMenu getMidiRecordingMenu();
    juce::PopupMenu getRecordingMenu();   // Options > Recording (RecordingOptions.h)

    // Options > Pan Law (PT / Logic / Reaper): how much a centred mono track
    // is turned down, kept in the session and applied to every track and the master.
    juce::PopupMenu getPanLawMenu();
    void applyPanLaw (int law, bool undoable);
    juce::PopupMenu getGroupsMenu (int idBase);
    void groupsMenuItemChosen (int offset);

    // PT's "add Memory Location" (numpad Enter): a numbered marker at the
    // playhead, shown on the ruler.
    void addMarkerAtPlayhead();

    // An empty MIDI clip on the selected track over the time selection (or
    // one bar from the playhead), opened straight in the MIDI editor.
    void newMidiClip();

    // Snaps every note start in the selected MIDI clip to the Grid value
    // (lengths kept). PT's Event > Quantize, at its simplest.
    void quantizeSelectedMidiClip();

    // PT's audio-aware editing (ClipTools.h): Strip Silence on the selected
    // clip, splitting it at its transients, snapping clip starts on the
    // selected track (in the time selection, or all) to the grid, and Tab /
    // Shift+Tab moving the playhead to the next/previous transient there.
    void stripSilenceSelectedClip();
    void splitSelectedClipAtTransients();
    void quantizeClipStarts();
    void tabToTransient (int direction);

    // PT's Create Fades (Fades.h) from the time selection, on the selected
    // track (or every track if none is selected).
    void createFadesFromSelection();
    bool hasSelectedMidiClip() const;
    void splitAtPlayhead();
    void nudgeSelectedClip (int direction);

    // Clip clipboard (Ctrl/Cmd+C/X/V/D, as in PT). Paste goes on the
    // selected track at the playhead; Duplicate places a copy right after
    // the selected clip. The copied clip's audio path is stored absolute,
    // so pasting into another session still finds the file.
    void copySelectedClip();
    void cutSelectedClip();
    void pasteClip();
    void duplicateSelectedClip();

    // PT's Repeat (Alt+R): asks how many times, then places that many copies
    // of the selected clip back to back after it.
    void repeatSelectedClip();
    bool hasSelectedClip() const;
    bool canPaste() const noexcept { return clipboardClip.isValid(); }
    void undo();
    void redo();

    bool isShowingMixView() const noexcept { return showingMixView; }
    bool isShowingMasterView() const noexcept { return showingMasterView; }
    void showMasterView();

    // The Workspace (media) browser docked on the right -- Window menu or
    // Alt+; as in PT. Its visibility is remembered between launches.
    void toggleMediaBrowser();
    void toggleInsertsColumn();

    // Opens the audio and MIDI devices if startup left them for later (see
    // AtijEngineBehaviour::deferAudioDeviceOpen), then rebuilds playback.
    void openAudioDevices();
    bool isShowingInsertsColumn() const noexcept   { return TimelineMetrics::insertsColumnOn; }

    // PT's floating Transport window (Ctrl+1), and whether the transport
    // also shows docked at the top of the Edit/Mix window. Both remembered.
    void toggleFloatingTransport();
    bool isShowingFloatingTransport() const noexcept  { return floatingTransport != nullptr && floatingTransport->isVisible(); }
    void toggleDockedTransport();
    void showActionsWindow();
    void toggleMarkersWindow();
    void toggleUndoHistory();
    void toggleRoutingMatrix();

    // Hold Q: the pie menu for where you are (the Edit or the Mix window).
    void openPieMenu();
    bool isActionActive (const juce::String& actionId) const;   // (a tool or mode in use, the window showing)

    // Logic's Smart Controls (B): eight knobs for the selected track's plugins.
    void toggleSmartControls();
    bool isShowingSmartControls() const noexcept      { return smartControlsWindow != nullptr && smartControlsWindow->isVisible(); }
    bool isShowingUndoHistory() const noexcept        { return undoHistoryWindow != nullptr && undoHistoryWindow->isVisible(); }
    bool isShowingRoutingMatrix() const noexcept      { return routingMatrixWindow != nullptr && routingMatrixWindow->isVisible(); }
    bool isShowingMarkersWindow() const noexcept      { return markersWindow != nullptr && markersWindow->isVisible(); }
    void goToMarker (int number);            // 1-based, in time order
    void stepMarker (int direction);         // next (+1) / previous (-1) from the playhead
    const ActionList& getActions() const noexcept     { return actions; }

    // For the menu bar's ticks.
    te::Edit* getEdit() const noexcept                { return edit.get(); }
    const AtijEdit::State& getEditState() const noexcept { return editState; }
    juce::File getSessionFile() const;
    bool isShowingDockedTransport() const noexcept    { return transportBar != nullptr && transportBar->isVisible(); }
    bool isShowingMediaBrowser() const noexcept { return mediaBrowser != nullptr && mediaBrowser->isVisible(); }

    // File > Open Recent (last 10 sessions, kept in the app's settings).
    juce::StringArray getRecentSessions() const;
    bool isOfferingRecovery() const noexcept   { return recoveryOffered; }   // (the Start window then waits its turn)
    void openRecentSession (int index);
    void clearRecentSessions();

    // The app's settings file (Tracktion's), e.g. for the window position.
    juce::PropertiesFile& getSettings()   { return engine.getPropertyStorage().getPropertiesFile(); }

private:
    // AtijUIBehaviour is what lets plugin editor windows open at all --
    // the engine's default UIBehaviour creates none.
    te::Engine engine { AppInfo::name, std::make_unique<AtijUIBehaviour>(), std::make_unique<AtijEngineBehaviour>() };
    HardwareStyle::KeysLookAndFeel viewKeysLook;   // the Edit / Mix / Master keys
    std::unique_ptr<te::Edit> edit;
    te::SelectionManager controlSurfaceSelection { engine };   // what a control surface's select buttons pick
    juce::File currentEditFile;

    // File/Edit/Track/Audio-Settings actions live in the MainMenuBar now
    // (see Main.cpp) -- PT itself doesn't duplicate these as toolbar
    // buttons, just a menu. Edit/Mix stays here since it's a frequent,
    // one-click view switch standing in for PT's separate windows.
    juce::TextButton editViewButton { "Edit" };
    juce::TextButton mixViewButton  { "Mix" };
    juce::TextButton masterViewButton { "Master" };
    bool showingMasterView = false;
    void showView (int which); // 0 Edit, 1 Mix, 2 Master
    juce::Label sessionNameLabel;

    bool showingMixView = false;
    std::unique_ptr<juce::DocumentWindow> mixWindow;   // the Mix window on its own (View > Mix Window in Its Own Window)
    void setMixWindowFloating (bool);
public:
    bool isMixWindowFloating() const noexcept   { return mixWindow != nullptr; }
private:
    bool midiDockHosted = false;   // the MIDI Editor's dock is a child of this window

    // Shared with RulerBar and TrackListPanel (both take it by reference)
    // so scrolling/zooming the timeline in either one moves both -- see
    // TimelineMetrics.h.
    TimelineMetrics::TimelineView timelineView;

    // Edit mode/tool/grid and the clip/track/time selections, shared by
    // reference with EditToolbar and the track rows (see EditState.h).
    AtijEdit::State editState;

    juce::ValueTree clipboardClip; // see copySelectedClip()

    juce::RecentlyOpenedFilesList recentSessions;
    void rememberRecentSession (const juce::File&);

    EditToolbar editToolbar { editState };

    // Shows the tooltips on the edit tools and insert slots.
    juce::TooltipWindow tooltipWindow { this, 600 };
    std::unique_ptr<TransportBar> transportBar;
    std::unique_ptr<FloatingTransport> floatingTransport;

    // Every command, its shortcuts (user-changeable) and the window to
    // search/run/rebind them (Actions.h, ActionsWindow.h).
    ActionList actions;
    std::unique_ptr<ActionsWindow> actionsWindow;
    std::unique_ptr<class ControllerKeyboards> controllerKeyboards;   // a Launchkey's transport buttons
    int nextLoopScene = 0;                                             // its scene button steps through Live Loops
    std::unique_ptr<MarkersWindow> markersWindow;
    std::unique_ptr<UndoHistoryWindow> undoHistoryWindow;
    std::unique_ptr<RoutingMatrix::Window> routingMatrixWindow;
    std::unique_ptr<CueMixes::Window> cueMixesWindow;
    std::unique_ptr<ChordTools::PadsWindow> chordPadsWindow;
    std::unique_ptr<Modulators::Window> modulatorsWindow;
    std::unique_ptr<ClipAliases::Sync> aliasSync;
    std::unique_ptr<OscControl::Controller> osc;
    std::unique_ptr<SyncIn::Follower> syncIn;
    std::unique_ptr<LinkSync::Controller> link;
    std::unique_ptr<MasterPrint::Recorder> masterPrint;   // Transport > Print Master Output   // Transport > Ableton Link     // Options > MIDI Sync In (follows the session in view)   // Options > OSC Control (on at launch if it was left on)   // (the current session's clip aliases kept alike)
    std::unique_ptr<PieMenu::Ring> pieMenu;
    std::unique_ptr<SmartControls::Window> smartControlsWindow;
    void registerActions();
    void createFloatingTransport();
    void saveFloatingTransportState();
    void viewsChanged();

public:
    static constexpr int numWindowLayouts = 5;
    bool hasWindowLayout (int);

    // Test hook (--ui-shot sel:<start>-<end>:<track numbers>): a time
    // selection on those tracks (1-based, comma-separated), the playhead at its start.
    void setTestSelection (double start, double end, const juce::Array<int>& trackNumbers);
    void setTestPicks (const juce::Array<int>& trackNumbers);   // --ui-shot pick:: tracks Ctrl+clicked
    void testDropFile (const juce::File&);

    // UI tests: the tabs' names, the shown one marked, and the session's track names.
    juce::String describeTabs() const;

    // File > Import Session Data: tracks from another session (or another
    // DAW's project, converted first) into this one.
    void importSessionData();
    void importSessionDataFrom (const juce::File&);

    // UI tests: a left-button press at (x1, y1), dragged to (x2, y2) and
    // released, sent to whatever is under the press (window coordinates);
    // what happened goes to %TEMP%/tonematic_mouse.txt.
    void testMouseDrag (int x1, int y1, int x2, int y2, bool release = true, bool doubleClick = false);   // (release false: still held, for a shot of the drag)

    // UI tests: the first track's name opened for renaming, with text typed in.
    void testRenameFirstTrack (const juce::String& typed);

    // UI tests: record on the first audio track from its default input (armed);
    // then stop, keeping nothing. Returns what it recorded from.
    juce::String testStartRecording();
    void testStopRecording (bool keepTake);
    void testPrepareInputs();   // TONEMATIC_TEST_INPUT=midi and no MIDI inputs: a virtual one (removed at the stop)
    void testRulerDrag (int x1, int x2);
    void testRulerDoubleClick (int x);   // --ui-shot rulerdbl:<x>   // --ui-shot rulerdrag:<x1>-<x2>: a mouse drag across the bar ruler   // --ui-shot drop:<file>: as if dragged below the tracks
    void saveWindowLayout (int);
    void recallWindowLayout (int);
private:
    void showStatus (const juce::String&);   // a short message that fades by itself

    // Range editing: the time selection on the tracks it covers (PT's
    // multi-track selection, Reaper's razor edits). Delete/Cut/Copy/Paste/
    // Duplicate use it when there's a time selection and no clip selected.
    struct RangeClip { int trackOffset; juce::ValueTree state; double startRel, keepStartRel, keepEndRel; };
    std::vector<RangeClip> rangeClipboard;
    double rangeClipboardLength = 0.0;
    bool clipboardIsRange = false;
    juce::Array<double> tapTimes;   // Tap Tempo's recent taps (ms)
    bool hasRangeSelection() const;
    juce::Array<te::AudioTrack*> getRangeTracks();
    int rangePasteBaseIndex();
    void copyRange();
    void clearRange();
    void pasteRange (te::TimePosition at, int baseIndex);
    void duplicateRange();
    juce::Component::SafePointer<juce::Component> statusBubble;
    void toolbarLayoutChanged();

public:
    void applyTheme (const juce::String& name); // Themes.h, live
    void applyTheme (const Themes::Theme&, bool remember);   // (the Theme Editor: unsaved changes, shown live)
private:
    void themeApplied();
public:
private:
    std::unique_ptr<RulerBar> rulerBar;
    std::unique_ptr<TrackListPanel> trackListPanel;
    std::unique_ptr<class SessionOverview> overview; // the whole session in miniature, above the ruler
    std::unique_ptr<class Inspector> inspector;     // selected track / clip / time selection, left of the tracks
    std::unique_ptr<TracksSidebar> tracksSidebar;   // TRACKS / GROUPS, left (Sidebars.h)
    std::unique_ptr<ClipsSidebar> clipsSidebar;     // CLIPS, right of the Edit window
    std::unique_ptr<MixPanel> mixPanel;
    std::unique_ptr<MasterPanel> masterPanel;
    bool audioDevicesOpened = ! AtijEngineBehaviour::deferAudioDeviceOpen;
    std::unique_ptr<MediaBrowser> mediaBrowser;
    static constexpr int mediaBrowserWidth = 300;

    // Kept alive while a native file dialog is open (JUCE FileChooser
    // requirement for the async API).
    std::shared_ptr<juce::FileChooser> activeChooser;

    void loadEdit (const juce::File& file);
    void setEdit (std::unique_ptr<te::Edit>);
    void rebuildEditUI();
    bool isUntitled() const;
    juce::File getUntitledFile();
    void giveUntitledSessionInputs (int triesLeft);
    void setEditFile (const juce::File&);
    void updateSessionNameLabel();
    void timerCallback() override;

    // A clicked JUCE button keeps keyboard focus and treats Enter as
    // "click me again" -- so after "+ Add Track", Enter added another
    // track instead of a marker. Buttons hand focus straight back here,
    // so the app's shortcuts always apply (text fields keep theirs).
    void globalFocusChanged (juce::Component* focused) override;

    // Session File Backups: every backupIntervalMs, if the session has
    // changed since the last backup (see SessionFiles::writeBackup).
    static constexpr int backupIntervalMs = 5 * 60 * 1000;
    juce::uint32 lastBackupTime = juce::Time::getMillisecondCounter();
    bool changedSinceBackup = false;

    // Crash recovery: while the app runs, a note in the settings folder says
    // which session is open (deleted on a normal quit). Found at the next
    // start, with a backup newer than that session's last save, it offers
    // the backup. Untitled sessions back up to the settings folder's
    // Recovery folder (the temp folder is cleared at start).
    juce::File getRunningNote();
    juce::File getBackupFolder();   // {} = the session's own
    void writeRunningNote();
    void offerRecoveryFromLastRun();
    bool recoveryOffered = false;
    juce::String lastRunningNote;

    // Logic's take folders after loop recording: the clips that existed
    // when recording started, so the new loop-recorded ones (two or more
    // takes) can be opened as take folders when it stops.
    bool wasRecording = false;
    std::set<juce::String> clipsBeforeRecording;
    void openTakeFoldersForNewTakes();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
