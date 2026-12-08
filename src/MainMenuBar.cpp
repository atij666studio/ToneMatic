#include "PreFaderMetering.h"
#include "UpdateCheck.h"
#include "Language.h"
#include "AmpPlayer.h"
#include "MixSnapshots.h"
#include "ToolbarLayout.h"
#include "MixPanel.h"
#include "TimelineMetrics.h"
#include "MainMenuBar.h"
#include "Scripting.h"
#include "LiveLoops.h"
#include "MainComponent.h"
#include "Templates.h"
#include "PrePostRoll.h"
#include "Varispeed.h"
#include "VideoWindow.h"
#include "Themes.h"
#include "Themes.h"

MainMenuBar::MainMenuBar (MainComponent& owner)
    : mainComponent (owner)
{
}

juce::StringArray MainMenuBar::getMenuBarNames()
{
    juce::StringArray names { "File", "Edit", "View", "Track", "Clip", "Event", "Transport", "Options", "Window", "Help" };

    for (auto& n : names)
        n = Language::translate (n);

    return names;
}

void MainMenuBar::addAction (juce::PopupMenu& m, const juce::String& actionId, bool enabled, bool ticked,
                             const juce::String& label)
{
    auto& actions = mainComponent.getActions();
    auto* action = actions.find (actionId);
    jassert (action != nullptr); // a menu item for an action that isn't registered

    if (action == nullptr)
        return;

    actionIds.addIfNotAlreadyThere (actionId);

    juce::PopupMenu::Item item (label.isNotEmpty() ? label : action->name);
    item.itemID = actionIdBase + actionIds.indexOf (actionId);
    item.isEnabled = enabled;
    item.isTicked = ticked;
    item.shortcutKeyDescription = actions.getKeysDescription (actionId);
    m.addItem (std::move (item));
}

juce::PopupMenu MainMenuBar::getMenuForIndex (int topLevelMenuIndex, const juce::String&)
{
    juce::PopupMenu menu;

    auto* edit = mainComponent.getEdit();
    const bool hasEdit = edit != nullptr;
    const bool clip = mainComponent.hasSelectedClip();
    const bool midiClip = mainComponent.hasSelectedMidiClip();
    const auto& state = mainComponent.getEditState();

    switch (topLevelMenuIndex)
    {
        case 0: // File
        {
            addAction (menu, "startWindow");
            addAction (menu, "newSession");
            addAction (menu, "openSession");
            addAction (menu, "openForeign");
            addAction (menu, "importSessionData", hasEdit);
            addAction (menu, "openInNewTab", hasEdit);
            addAction (menu, "newTab", hasEdit);
            addAction (menu, "closeTab", mainComponent.getNumTabs() > 1);
            {
                juce::PopupMenu templates;
                auto files = Templates::list (false);

                for (int i = 0; i < files.size(); ++i)
                    templates.addItem (sessionTemplateBase + i, files[i].getFileNameWithoutExtension());

                if (files.isEmpty())
                    templates.addItem (-1, "(none yet -- File > Save Session as Template...)", false);

                menu.addSubMenu ("New Session from Template", templates);
            }
            {
                juce::PopupMenu recent;
                auto files = mainComponent.getRecentSessions();

                for (int i = 0; i < files.size(); ++i)
                    recent.addItem (fileRecentBase + i, juce::File (files[i]).getFileNameWithoutExtension()
                                                          + "   (in " + juce::File (files[i]).getParentDirectory().getFileName() + ")");

                if (files.isEmpty())
                    recent.addItem (-1, "(none yet)", false);
                else
                {
                    recent.addSeparator();
                    recent.addItem (fileClearRecent, "Clear Recent");
                }

                menu.addSubMenu ("Open Recent", recent);
            }
            menu.addSeparator();
            addAction (menu, "save", hasEdit);
            addAction (menu, "saveAs", hasEdit);
            addAction (menu, "saveCopyIn", hasEdit, false, "Save Copy In... (session + all its audio, e.g. for another studio)");
            addAction (menu, "saveVersion", hasEdit);
            mainComponent.addVersionsMenu (menu);
            addAction (menu, "relinkAudio", hasEdit, false, "Relink Missing Audio...");
            addAction (menu, "cleanUpSession", hasEdit);
            menu.addItem (fileSaveTemplate, "Save Session as Template...", hasEdit);
            addAction (menu, "showSessionFolder", hasEdit);
            addAction (menu, "closeSession", hasEdit);
            menu.addSeparator();
            addAction (menu, "import", hasEdit);
            addAction (menu, "importVideo", hasEdit);
            addAction (menu, "importAaf", hasEdit);
            addAction (menu, "importAmbisonics", hasEdit);
            addAction (menu, "importVideoAudio", hasEdit && VideoWindow::getVideoFile (*edit).existsAsFile());
            menu.addSeparator();
            addAction (menu, "bounce", hasEdit);
            addAction (menu, "export", hasEdit);
            addAction (menu, "exportMidi", hasEdit);
            addAction (menu, "exportScore", hasEdit);
            addAction (menu, "exportVideo", hasEdit);
            addAction (menu, "exportDawProject", hasEdit);
            addAction (menu, "exportAaf", hasEdit);
            addAction (menu, "albumAssembly");
            addAction (menu, "batchConvert");
            menu.addSeparator();
            addAction (menu, "quit");
            break;
        }

        case 1: // Edit
        {
            addAction (menu, "undo", hasEdit);
            addAction (menu, "redo", hasEdit);
            menu.addSeparator();
            addAction (menu, "cut", clip, false, "Cut");
            addAction (menu, "copy", clip, false, "Copy");
            addAction (menu, "paste", mainComponent.canPaste(), false, "Paste at Playhead");
            addAction (menu, "deleteClip", clip, false, "Clear (Delete)");
            menu.addSeparator();
            addAction (menu, "deselect", hasEdit);
            addAction (menu, "separate", hasEdit);
            addAction (menu, "snapToEdges", hasEdit, hasEdit && mainComponent.getEditState().snapToEdges);
            addAction (menu, "zeroCrossings", true, ClipProcess::snapToZeroCrossings);
            addAction (menu, "batchRenameClips", hasEdit);
            menu.addSeparator();

            juce::PopupMenu modes;
            addAction (modes, "modeShuffle", true, state.mode == AtijEdit::Mode::shuffle, "Shuffle");
            addAction (modes, "modeSlip",    true, state.mode == AtijEdit::Mode::slip,    "Slip");
            addAction (modes, "modeSpot",    true, state.mode == AtijEdit::Mode::spot,    "Spot");
            addAction (modes, "modeGrid",    true, state.mode == AtijEdit::Mode::grid,    "Grid");
            menu.addSubMenu ("Edit Mode", modes);

            juce::PopupMenu tools;
            addAction (tools, "toolZoom",   true, state.tool == AtijEdit::Tool::zoom,   "Zoom");
            addAction (tools, "toolTrim",   true, state.tool == AtijEdit::Tool::trim,   "Trim");
            addAction (tools, "toolSelect", true, state.tool == AtijEdit::Tool::select, "Select");
            addAction (tools, "toolGrab",   true, state.tool == AtijEdit::Tool::grab,   "Grab");
            addAction (tools, "toolScrub",  true, state.tool == AtijEdit::Tool::scrub,  "Scrub");
            menu.addSubMenu ("Edit Tool", tools);
            break;
        }

        case 2: // View
        {
            const bool mix = mainComponent.isShowingMixView(), master = mainComponent.isShowingMasterView();
            addAction (menu, "showEdit", hasEdit, ! mix && ! master, "Edit Window");
            addAction (menu, "showMix", hasEdit, mix, "Mix Window");
            addAction (menu, "showMaster", hasEdit, master, "Master Window");
            addAction (menu, "mixWindowFloating", hasEdit, mainComponent.isMixWindowFloating(), "Mix Window in Its Own Window (second screen)");
            menu.addSeparator();
            addAction (menu, "insertsColumn", hasEdit, mainComponent.isShowingInsertsColumn(), "Inserts Column (Edit Window)");
            addAction (menu, "browser", true, mainComponent.isShowingMediaBrowser());
            addAction (menu, "tracksList", hasEdit, mainComponent.getSettings().getBoolValue ("tracksListVisible", true));
            addAction (menu, "clipsList", hasEdit, mainComponent.getSettings().getBoolValue ("clipsListVisible", true));
            addAction (menu, "overview", hasEdit, mainComponent.getSettings().getBoolValue ("overviewVisible", true));
            addAction (menu, "inspector", hasEdit, mainComponent.getSettings().getBoolValue ("inspectorVisible", true));
            addAction (menu, "dockMidiEditor", true, mainComponent.getSettings().getBoolValue ("midiEditorDocked", true));
            addAction (menu, "hidePanels", hasEdit);
            {
                juce::PopupMenu size;
                const int now = juce::roundToInt (mainComponent.getSettings().getDoubleValue ("interfaceScale", 1.0) * 100.0);

                for (int percent : { 75, 90, 100, 110, 125, 150, 175, 200 })
                    addAction (size, "interfaceSize" + juce::String (percent), true, percent == now, juce::String (percent) + "%");

                size.addSeparator();
                addAction (size, "interfaceBigger");
                addAction (size, "interfaceSmaller");
                menu.addSubMenu ("Interface Size (" + juce::String (now) + "%)", size);
            }
            addAction (menu, "showAllTracks", hasEdit);
            {
                juce::PopupMenu rulers;
                addAction (rulers, "rulerMeter",  hasEdit, TimelineMetrics::showMeterRuler,  "Meter");
                addAction (rulers, "rulerTempo",  hasEdit, TimelineMetrics::showTempoRuler,  "Tempo");
                addAction (rulers, "rulerChords", hasEdit, TimelineMetrics::showChordsRuler, "Chords");
                addAction (rulers, "rulerArranger", hasEdit, TimelineMetrics::showArrangerRuler, "Arranger (song sections)");
                menu.addSubMenu ("Rulers", rulers, hasEdit);

                juce::PopupMenu mixViews;
                addAction (mixViews, "mixViewIO",      hasEdit, MixViews::io,      "I/O");
                addAction (mixViews, "mixViewPan",     hasEdit, MixViews::pan,     "Pan");
                addAction (mixViews, "mixViewInserts", hasEdit, MixViews::inserts, "Inserts / Sends");
                addAction (mixViews, "mixViewComments", hasEdit, MixViews::comments, "Comments");
                addAction (mixViews, "mixViewConsole", hasEdit, MixViews::console, "Console (trim, filters, EQ, compressor)");
                mixViews.addSeparator();
                addAction (mixViews, "mixViewNarrow",  hasEdit, MixViews::narrow,  "Narrow Mix");
                menu.addSubMenu ("Mix Window Views", mixViews, hasEdit);
            }
            menu.addSeparator();
            addAction (menu, "toggleTrackView", hasEdit);
            addAction (menu, "clipGainLines", hasEdit, hasEdit && mainComponent.getEditState().showClipGainLines, "Clip Gain Lines");
            menu.addSeparator();
            addAction (menu, "zoomIn", hasEdit);
            addAction (menu, "zoomOut", hasEdit);
            addAction (menu, "zoomFit", hasEdit);
            addAction (menu, "zoomSelection", hasEdit);
            addAction (menu, "waveformZoomIn", hasEdit);
            addAction (menu, "waveformZoomOut", hasEdit);
            addAction (menu, "waveformZoomReset", hasEdit);
            {
                juce::PopupMenu presets;

                for (int n = 1; n <= 5; ++n)
                    addAction (presets, "zoomPreset" + juce::String (n), hasEdit, false, "Preset " + juce::String (n));

                presets.addSeparator();

                for (int n = 1; n <= 5; ++n)
                    addAction (presets, "zoomPresetSave" + juce::String (n), hasEdit, false, "Store Current Zoom as " + juce::String (n));

                menu.addSubMenu ("Zoom Presets", presets, hasEdit);
            }
            menu.addSeparator();
            addAction (menu, "taller", hasEdit, false, "Taller Tracks");
            addAction (menu, "shorter", hasEdit, false, "Shorter Tracks");
            addAction (menu, "fitTracks", hasEdit);
            addAction (menu, "trackNumbers", true, TimelineMetrics::showTrackNumbers);
            {
                juce::PopupMenu heights;

                for (int i = 0; i < (int) std::size (TimelineMetrics::trackHeights); ++i)
                    addAction (heights, "allHeight" + juce::String (i), hasEdit, false, TimelineMetrics::trackHeights[i].name);

                menu.addSubMenu ("All Tracks Height", heights, hasEdit);
            }
            menu.addSeparator();
            addAction (menu, "dockedTransport", true, mainComponent.isShowingDockedTransport());
            addAction (menu, "floatingTransport", true, mainComponent.isShowingFloatingTransport(), "Floating Transport (drag it anywhere)");
            menu.addSeparator();
            addAction (menu, "toolbarOneRow", true, ToolbarLayout::state().oneRow);
            addAction (menu, "customizeToolbar", true, false);
            addAction (menu, "toolbarMinimal", true, false);
            addAction (menu, "toolbarFull", true, false);
            menu.addSeparator();
            {
                juce::PopupMenu themes;

                for (int i = 0; i < (int) Themes::builtIns().size(); ++i)
                    addAction (themes, "theme" + juce::String (i), true, Themes::currentName() == Themes::builtIns()[(size_t) i].name,
                               Themes::builtIns()[(size_t) i].name);

                // The user's own (made in the Theme Editor, or imported).
                if (! Themes::userThemes().empty())
                {
                    themes.addSeparator();

                    for (auto& t : Themes::userThemes())
                        themes.addItem (t.name, true, Themes::currentName() == t.name,
                                        [&mc = mainComponent, name = t.name] { mc.applyTheme (name); });
                }

                themes.addSeparator();
                addAction (themes, "themeEditor", true, false);

                menu.addSubMenu ("Theme", themes);
            }
            break;
        }

        case 3: // Track
        {
            addAction (menu, "newTrack", hasEdit, false, "New Audio Track");
            addAction (menu, "newInstrument", hasEdit, false, "New Instrument Track (piano, strings, drums...)");
            addAction (menu, "newSynthTrack", hasEdit, false, "New Synth Track (4OSC)");
            addAction (menu, "newVocalTrack", hasEdit, false, "New Vocal Track (Tune, de-ess, comp, EQ)");
            addAction (menu, "newAuxTrack", hasEdit, false, "New Aux Track (sends from the selected tracks)");
            addAction (menu, "newTracks", hasEdit, false, "New Tracks... (several at once)");
            addAction (menu, "batchRenameTracks", hasEdit, false, "Rename Tracks (batch: numbering, find / replace)...");
            addAction (menu, "songKey", hasEdit);
            addAction (menu, "transposeSong", hasEdit);
            menu.addSeparator();
            {
                juce::PopupMenu snaps;

                for (int i = 0; i < MixSnapshots::numSlots; ++i)
                {
                    const juce::String slot (MixSnapshots::slotNames[i]);
                    const bool has = hasEdit && MixSnapshots::has (*edit, i);
                    addAction (snaps, "mixSnapRecall" + slot, has, false, "Recall " + slot + (has ? "" : " (empty)"));
                }

                addAction (snaps, "mixSnapBack", hasEdit && MixSnapshots::has (*edit, MixSnapshots::beforeRecallSlot));
                snaps.addSeparator();

                for (int i = 0; i < MixSnapshots::numSlots; ++i)
                    addAction (snaps, "mixSnapSave" + juce::String (MixSnapshots::slotNames[i]), hasEdit, false,
                               "Save Current Mix as " + juce::String (MixSnapshots::slotNames[i]));

                juce::PopupMenu clear;

                for (int i = 0; i < MixSnapshots::numSlots; ++i)
                    addAction (clear, "mixSnapClear" + juce::String (MixSnapshots::slotNames[i]), hasEdit && MixSnapshots::has (*edit, i), false,
                               juce::String (MixSnapshots::slotNames[i]));

                snaps.addSubMenu ("Clear", clear, hasEdit);
                menu.addSubMenu ("Mix Snapshots (A/B compare)", snaps, hasEdit);
            }
            addAction (menu, "freezeTrack", hasEdit);
            addAction (menu, "dualPan", hasEdit);
            addAction (menu, "panAndWidth", hasEdit);
            addAction (menu, "bounceInPlace", hasEdit);
            addAction (menu, "newSamplerTrack", hasEdit, false, "New Sampler Track (drop a sample on it)");
            addAction (menu, "newDrumTrack", hasEdit, false, "New Drum Track (kit + step sequencer)");
            addAction (menu, "newDrummerTrack", hasEdit, false, "New Drummer Track (a drummer that plays itself)");
            addAction (menu, "newBassPlayerTrack", hasEdit, false, "New Bass Player Track (plays the chords)");
            addAction (menu, "newKeyboardPlayerTrack", hasEdit, false, "New Keyboard Player Track (plays the chords)");
            addAction (menu, "newSynthPlayerTrack", hasEdit, false, "New Synth Player Track (pads, arps, synth bass)");
            addAction (menu, "insertSubproject", hasEdit);
            addAction (menu, "updateSubprojects", hasEdit);
            if (AmpPlayer::isAvailable())
                addAction (menu, "newAmpTrack", hasEdit);
            {
                juce::PopupMenu templates;
                auto files = Templates::list (true);

                for (int i = 0; i < files.size(); ++i)
                    templates.addItem (trackTemplateBase + i, files[i].getFileNameWithoutExtension());

                if (files.isEmpty())
                    templates.addItem (-1, "(none yet -- right-click a track > Save Track as Template...)", false);

                menu.addSubMenu ("New Track from Template", templates, hasEdit);
            }
            menu.addSeparator();
            addAction (menu, "addFx", hasEdit);
            addAction (menu, "channelStrip", hasEdit);
            addAction (menu, "autoRoute", hasEdit);
            menu.addSeparator();
            addAction (menu, "newStack", hasEdit);
            addAction (menu, "newFolderStack", hasEdit);
            addAction (menu, "leaveStack", hasEdit);
            menu.addSubMenu ("Groups", hasEdit ? mainComponent.getGroupsMenu (groupsBase) : juce::PopupMenu(), hasEdit);
            menu.addSeparator();
            addAction (menu, "deleteTrack", hasEdit);
            break;
        }

        case 4: // Clip
        {
            addAction (menu, "duplicate", clip, false, "Duplicate");
            addAction (menu, "repeat", clip, false, "Repeat...");
            addAction (menu, "separate", hasEdit);
            addAction (menu, "healSeparation", clip);
            addAction (menu, "insertSilence", hasEdit && ! state.timeSelection.isEmpty());
            addAction (menu, "groupClips", hasEdit && ! state.timeSelection.isEmpty());
            addAction (menu, "ungroupClips", hasEdit);
            addAction (menu, "trimToSelection", clip && ! state.timeSelection.isEmpty());
            addAction (menu, "muteClip", clip);
            addAction (menu, "clipGainUp", clip);
            addAction (menu, "clipGainDown", clip);
            menu.addSeparator();
            addAction (menu, "nudgeLater", clip);
            addAction (menu, "nudgeEarlier", clip);
            menu.addSeparator();
            addAction (menu, "createFades", hasEdit);
            addAction (menu, "stripSilence", clip);
            addAction (menu, "editMidiClip", hasEdit);
            addAction (menu, "scoreView", hasEdit);
            addAction (menu, "pitchEditor", hasEdit);
            addAction (menu, "spectralEdit", hasEdit);
            addAction (menu, "splitTransients", clip);
            addAction (menu, "quantizeClips", hasEdit, false, "Quantize Clip Starts to Grid  (selected track, in the selection)");
            menu.addSeparator();
            addAction (menu, "newMidiClip", hasEdit);
            addAction (menu, "quantizeMidi", midiClip);
            addAction (menu, "stepSequencer", midiClip, false, "Step Sequencer...");
            break;
        }

        case 5: // Event
        {
            addAction (menu, "tempoChange", hasEdit);
            addAction (menu, "meterChange", hasEdit);
            menu.addSeparator();
            addAction (menu, "addMarker", hasEdit);
            addAction (menu, "markersWindow", hasEdit, mainComponent.isShowingMarkersWindow(), "Markers Window");
            addAction (menu, "liveLoops", hasEdit, LiveLoops::isShowing(), "Live Loops (clip launcher)");
            menu.addSeparator();
            addAction (menu, "addChord", hasEdit);
            addAction (menu, "detectChords", midiClip);
            {
                juce::PopupMenu toMidi;
                addAction (toMidi, "chordsToMidiPad", hasEdit, false, "Pad (whole chords)");
                addAction (toMidi, "chordsToMidiBeats", hasEdit, false, "Every Beat");
                addAction (toMidi, "chordsToMidiEighths", hasEdit, false, "8th Notes");
                menu.addSubMenu ("Chords to MIDI Clip on Selected Track", toMidi, hasEdit);
            }
            menu.addSeparator();
            addAction (menu, "quantizeMidi", midiClip);
            break;
        }

        case 6: // Transport
        {
            const bool playing = hasEdit && edit->getTransport().isPlaying();
            addAction (menu, "play", hasEdit, false, playing ? "Stop" : "Play");
            addAction (menu, "record", hasEdit, hasEdit && edit->getTransport().isRecording());
            addAction (menu, "captureMidi", hasEdit);
            addAction (menu, "printMaster", hasEdit);
            addAction (menu, "abletonLink", true, false);
            addAction (menu, "tapTempo", hasEdit);
            menu.addSeparator();
            addAction (menu, "goStart", hasEdit);
            addAction (menu, "goEnd", hasEdit);
            addAction (menu, "rewind", hasEdit);
            addAction (menu, "forward", hasEdit);
            addAction (menu, "prevMarker", hasEdit);
            addAction (menu, "nextMarker", hasEdit);
            addAction (menu, "prevTransient", hasEdit);
            addAction (menu, "nextTransient", hasEdit);
            menu.addSeparator();
            addAction (menu, "loop", hasEdit, hasEdit && edit->getTransport().looping.get());
            addAction (menu, "click", hasEdit, hasEdit && edit->clickTrackEnabled.get());
            {
                using CountIn = te::Edit::CountIn;
                auto current = hasEdit ? edit->getCountInMode() : CountIn::none;
                juce::PopupMenu count;
                count.addItem (countInBase + 0, "Off",     hasEdit, current == CountIn::none);
                count.addItem (countInBase + 1, "1 Beat",  hasEdit, current == CountIn::oneBeat);
                count.addItem (countInBase + 2, "2 Beats", hasEdit, current == CountIn::twoBeat);
                count.addItem (countInBase + 3, "1 Bar",   hasEdit, current == CountIn::oneBar);
                count.addItem (countInBase + 4, "2 Bars",  hasEdit, current == CountIn::twoBar);
                menu.addSubMenu ("Count-in", count, hasEdit, nullptr, current != CountIn::none);
            }
            addAction (menu, "punch", hasEdit, hasEdit && edit->recordingPunchInOut.get());
            addAction (menu, "prePostRoll", hasEdit, hasEdit && PrePostRoll::isOn (*edit));

            if (hasEdit)
            {
                juce::PopupMenu speed;
                Varispeed::addToMenu (speed, *edit, {});
                speed.addSeparator();
                addAction (speed, "varispeedSlower", true);
                addAction (speed, "varispeedFaster", true);
                addAction (speed, "varispeedNormal", true);
                menu.addSubMenu ("Varispeed (" + Varispeed::describe (*edit) + ")", speed, true, nullptr, Varispeed::isActive (*edit));
            }
            break;
        }

        case 7: // Options
        {
            addAction (menu, "audioSettings");
            addAction (menu, "pluginManager", true, false, "Plugin Manager (scan VST3/AU)...");
            addAction (menu, "preFaderMetering", hasEdit, hasEdit && PreFaderMetering::isOn (*edit));
            menu.addSubMenu ("Recording", mainComponent.getRecordingMenu(), hasEdit);
            menu.addSubMenu ("MIDI Recording", mainComponent.getMidiRecordingMenu());
            menu.addSubMenu ("Pan Law", mainComponent.getPanLawMenu(), hasEdit);
            addAction (menu, "measureLatency", true, false);
            addAction (menu, "phoneRemote", true, false);
            addAction (menu, "oscControl", true, false);
            addAction (menu, "controlSurface", true, false);
            addAction (menu, "mpeControllers", true, false);
            addAction (menu, "midiSync", true, false);
            addAction (menu, "midiSyncIn", true, false);
            addAction (menu, "midiLearnMappings", hasEdit, false, "MIDI Learn Mappings (controller knobs and faders)...");
            addAction (menu, "actionsWindow", true, false, "Keyboard Shortcuts & Actions...");
            {
                juce::PopupMenu languages;

                for (auto& name : Language::available())
                    languages.addItem (name, true, name == Language::current(), [this, name]
                    {
                        Language::apply (name);
                        Language::save (name);
                        menuItemsChanged();   // (the menu bar's own names)

                        for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                            juce::Desktop::getInstance().getComponent (i)->repaint();   // (buttons, labels...: drawn in it now)

                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, name,
                            Language::translate ("Some windows change language the next time they open; restart ToneMatic for all of them."));
                    });

                languages.addSeparator();
                languages.addItem ("Open Languages Folder (add your own)", []
                {
                    Language::getFolder().createDirectory();
                    Language::getFolder().startAsProcess();
                });
                menu.addSubMenu ("Language", languages);
            }
            {
                juce::PopupMenu scripts;

                for (auto& f : Scripting::getScripts())
                    addAction (scripts, "script:" + f.getFileNameWithoutExtension(), hasEdit);

                scripts.addSeparator();
                addAction (scripts, "newCustomAction", true, false, "New Custom Action...");
                addAction (scripts, "openScriptsFolder", true, false, "Open Scripts Folder");
                addAction (scripts, "rescanScripts", true, false, "Rescan Scripts");
                menu.addSubMenu ("Scripts", scripts);
            }
            break;
        }

        case 8: // Window
        {
            addAction (menu, "atmos", hasEdit, false, "Dolby Atmos (bed, objects, ADM master)...");
            const bool mix = mainComponent.isShowingMixView(), master = mainComponent.isShowingMasterView();
            addAction (menu, "showEdit", hasEdit, ! mix && ! master, "Edit");
            addAction (menu, "showMix", hasEdit, mix, "Mix");
            addAction (menu, "showMaster", hasEdit, master, "Master");
            menu.addSeparator();
            addAction (menu, "browser", true, mainComponent.isShowingMediaBrowser());
            addAction (menu, "markersWindow", hasEdit, mainComponent.isShowingMarkersWindow(), "Markers");
            addAction (menu, "videoWindow", hasEdit, VideoWindow::isShowing(), "Video");
            addAction (menu, "undoHistory", hasEdit, mainComponent.isShowingUndoHistory());
            addAction (menu, "routingMatrix", hasEdit, mainComponent.isShowingRoutingMatrix());
            addAction (menu, "cueMixes", hasEdit);
            addAction (menu, "chordPads", hasEdit);
            addAction (menu, "modulators", hasEdit);
            addAction (menu, "masteringAssistant", hasEdit);
            addAction (menu, "assistant", hasEdit);
            addAction (menu, "pieMenu", hasEdit);
            addAction (menu, "smartControls", hasEdit, mainComponent.isShowingSmartControls());
            addAction (menu, "floatingTransport", true, mainComponent.isShowingFloatingTransport(), "Transport (floating)");
            {
                juce::PopupMenu layouts;

                for (int n = 1; n <= MainComponent::numWindowLayouts; ++n)
                    addAction (layouts, "layoutRecall" + juce::String (n), hasEdit && mainComponent.hasWindowLayout (n), false,
                               "Layout " + juce::String (n) + (mainComponent.hasWindowLayout (n) ? "" : " (empty)"));

                layouts.addSeparator();
                juce::PopupMenu save;

                for (int n = 1; n <= MainComponent::numWindowLayouts; ++n)
                    addAction (save, "layoutSave" + juce::String (n), hasEdit, false, "Layout " + juce::String (n));

                layouts.addSubMenu ("Save Current Layout As", save, hasEdit);
                menu.addSubMenu ("Window Layouts", layouts);
            }
            menu.addSeparator();
            addAction (menu, "addFx", hasEdit, false, "Plugin Browser (selected track)...");
            if (AmpPlayer::isAvailable())
                addAction (menu, "tone3000", true, false, "TONE3000 Browser...");
            break;
        }

        case 9: // Help
        {
            addAction (menu, "userGuide");
            addAction (menu, "about");
            addAction (menu, "actionsWindow", true, false, "Keyboard Shortcuts...");
            menu.addSeparator();
            addAction (menu, "checkUpdates");
            addAction (menu, "updatesAutomatic", true, UpdateCheck::isAutomatic (mainComponent.getSettings()));
            menu.addSeparator();
            addAction (menu, "settingsFolder");
            break;
        }

        default:
            break;
    }

    Language::translateMenu (menu);
    return menu;
}

void MainMenuBar::menuItemSelected (int menuItemID, int)
{
    if (menuItemID >= actionIdBase && menuItemID < actionIdBase + actionIds.size())
    {
        mainComponent.getActions().run (actionIds[menuItemID - actionIdBase]);
        return;
    }

    if (menuItemID == fileClearRecent)
        mainComponent.clearRecentSessions();
    else if (menuItemID == fileSaveTemplate)
        mainComponent.saveSessionAsTemplate();
    else if (menuItemID >= fileRecentBase && menuItemID < fileRecentBase + 10)
        mainComponent.openRecentSession (menuItemID - fileRecentBase);
    else if (menuItemID >= countInBase && menuItemID < countInBase + 5)
    {
        if (auto* edit = mainComponent.getEdit())
        {
            using CountIn = te::Edit::CountIn;
            const CountIn modes[] = { CountIn::none, CountIn::oneBeat, CountIn::twoBeat, CountIn::oneBar, CountIn::twoBar };
            edit->setCountInMode (modes[menuItemID - countInBase]);
        }
    }
    else if (menuItemID >= sessionTemplateBase && menuItemID < sessionTemplateBase + 500)
        mainComponent.newSessionFromTemplate (menuItemID - sessionTemplateBase);
    else if (menuItemID >= trackTemplateBase && menuItemID < trackTemplateBase + 500)
        mainComponent.newTrackFromTemplate (menuItemID - trackTemplateBase);
    else if (menuItemID >= groupsBase && menuItemID < groupsBase + 1000)
        mainComponent.groupsMenuItemChosen (menuItemID - groupsBase);
}
