cmake_minimum_required(VERSION 3.22)

project(Tonematic VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if (APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Build architecture" FORCE)
endif()

# Tonematic's fixes to Tracktion Engine, kept as patches (patches/tracktion_engine)
# so the submodule still points at upstream: each is applied to the
# submodule's working tree here unless it already is.
file(GLOB TONEMATIC_TE_PATCHES "${CMAKE_CURRENT_SOURCE_DIR}/patches/tracktion_engine/*.patch")
foreach(patch IN LISTS TONEMATIC_TE_PATCHES)
    execute_process(COMMAND git apply --reverse --check "${patch}"
                    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tracktion_engine"
                    RESULT_VARIABLE already_applied OUTPUT_QUIET ERROR_QUIET)
    if(NOT already_applied EQUAL 0)
        execute_process(COMMAND git apply "${patch}"
                        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tracktion_engine"
                        RESULT_VARIABLE patch_result)
        if(NOT patch_result EQUAL 0)
            message(WARNING "Couldn't apply ${patch} to Tracktion Engine")
        endif()
    endif()
endforeach()

# Tracktion Engine bundles JUCE as a submodule; JUCE must be added first so
# the juce_add_modules()/juce_add_gui_app() CMake API exists before we use it.
add_subdirectory(third_party/tracktion_engine/modules/juce)
add_subdirectory(third_party/tracktion_engine/modules)

# Every Airwindows effect (MIT), as its own static library: ~520 small,
# self-contained C++ effects. Upstream code, so its warnings are silenced.
file(GLOB AIRWINDOWS_EFFECT_SOURCES CONFIGURE_DEPENDS third_party/airwindows/src/autogen_airwin/*.cpp)
add_library(airwindows STATIC
    ${AIRWINDOWS_EFFECT_SOURCES}
    third_party/airwindows/src/AirwinRegistry.cpp
    third_party/airwindows/src/airwin_consolidated_base.cpp)
target_include_directories(airwindows SYSTEM PUBLIC third_party/airwindows/src)
target_compile_definitions(airwindows PRIVATE _USE_MATH_DEFINES) # M_PI on MSVC
if (MSVC)
    target_compile_options(airwindows PRIVATE /w /bigobj /MP)
else()
    target_compile_options(airwindows PRIVATE -w)
endif()

# libptformat (LGPL-2.1+): reads Pro Tools sessions for File > Open Project
# from Another DAW (see third_party/ptformat/TONEMATIC.md).
add_library(ptformat STATIC third_party/ptformat/ptformat.cc)
target_include_directories(ptformat SYSTEM PUBLIC third_party/ptformat)
if (MSVC)
    target_compile_options(ptformat PRIVATE /w)
    target_compile_definitions(ptformat PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(ptformat PRIVATE -w)
endif()

# ATIJ 666 STUDIO's AtiNAMatiC Player (the PARAMETRIC NAM project's player,
# copied into third_party/atinamatic with the exact dependency versions it
# was built and tested against): its inference engine (pnam_core), NAM Core
# (NAM / NAM A2), RTNeural (AIDA-X / GuitarML), Eigen and nlohmann/json.
# An OBJECT library so NAM's model types, which register themselves from
# static initialisers, aren't dropped by the linker.
# It is closed source, so only in ATIJ 666 STUDIO's own copy: without the
# folder (the open-source build) Tonematic has no amp player (src/AmpPlayer.h).
set(ATN ${CMAKE_CURRENT_SOURCE_DIR}/third_party/atinamatic)
set(TONEMATIC_ATINAMATIC FALSE)
if(EXISTS ${ATN}/engine/src/parametric_lstm.cpp)
    set(TONEMATIC_ATINAMATIC TRUE)
    add_library(atinamatic_core OBJECT
        ${ATN}/engine/src/parametric_lstm.cpp
        ${ATN}/engine/src/json_loader.cpp
        ${ATN}/engine/src/foreign_model.cpp
        ${ATN}/deps/nam_core/NAM/activations.cpp
        ${ATN}/deps/nam_core/NAM/container.cpp
        ${ATN}/deps/nam_core/NAM/conv1d.cpp
        ${ATN}/deps/nam_core/NAM/convnet.cpp
        ${ATN}/deps/nam_core/NAM/dsp.cpp
        ${ATN}/deps/nam_core/NAM/get_dsp.cpp
        ${ATN}/deps/nam_core/NAM/linear.cpp
        ${ATN}/deps/nam_core/NAM/lstm.cpp
        ${ATN}/deps/nam_core/NAM/nam_file.cpp
        ${ATN}/deps/nam_core/NAM/ring_buffer.cpp
        ${ATN}/deps/nam_core/NAM/sequential.cpp
        ${ATN}/deps/nam_core/NAM/util.cpp
        ${ATN}/deps/nam_core/NAM/wavenet/a2_fast.cpp
        ${ATN}/deps/nam_core/NAM/wavenet/model.cpp
        ${ATN}/deps/nam_core/NAM/wavenet/slimmable.cpp
        ${ATN}/deps/rtneural/RTNeural/RTNeural.cpp)
    target_include_directories(atinamatic_core PUBLIC ${ATN}/engine/include)
    target_include_directories(atinamatic_core SYSTEM PUBLIC
        ${ATN}/deps/eigen ${ATN}/deps ${ATN}/deps/nlohmann ${ATN}/deps/nam_core ${ATN}/deps/nam_core/NAM ${ATN}/deps/rtneural)
    target_compile_definitions(atinamatic_core PUBLIC
        NAM_ENABLE_A2_FAST NAM_SAMPLE_FLOAT NOMINMAX WIN32_LEAN_AND_MEAN RTNEURAL_NAMESPACE=RTNeural)
    target_compile_features(atinamatic_core PUBLIC cxx_std_20)
    if (MSVC)
        target_compile_options(atinamatic_core PRIVATE /w /bigobj /MP)
    else()
        target_compile_options(atinamatic_core PRIVATE -w)
    endif()

    # The Player's artwork and typeface (BinaryData::...): the monochrome
    # AtiNAMatiC head (the user's own artwork, its white surround cut out); the
    # knobs and switches on it are drawn (shared/Source/MonoAmpArt.h).
    juce_add_binary_data(atinamatic_assets SOURCES
        ${ATN}/shared/Resources/amp_head_front.png
        ${ATN}/shared/Resources/fonts/SpaceGrotesk-Variable.ttf)

    # The Player's own sources (built into Tonematic itself, below): its
    # engine, screen and the VST3's AudioProcessor, which src/AtiNAMatiCPlugin
    # hosts. Upstream code, so its warnings are silenced.
    set(ATINAMATIC_PLAYER_SOURCES
        ${ATN}/shared/Source/AmpPostChain.cpp
        ${ATN}/shared/Source/ModelLoader.cpp
        ${ATN}/app/Source/PlayerEngine.cpp
        ${ATN}/app/Source/PlayerView.cpp
        ${ATN}/app/Source/AppLocation.cpp
        ${ATN}/app/Source/PythonToolRunner.cpp
        ${ATN}/plugin/Source/PluginProcessor.cpp
        ${ATN}/plugin/Source/PluginEditor.cpp)
    set_source_files_properties(${ATINAMATIC_PLAYER_SOURCES} PROPERTIES
        COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")
    # (ATINAMATIC_NO_APP_BUTTON: inside Tonematic the player has no "Open AtiNAMatiC App" button --
    # the trainer and the rest of the app aren't part of Tonematic.)
    set_source_files_properties(${ATINAMATIC_PLAYER_SOURCES} src/AtiNAMatiCPlugin.cpp PROPERTIES
        COMPILE_DEFINITIONS "JucePlugin_Name=\"AtiNAMatiC\";ATINAMATIC_NO_APP_BUTTON=1")
    set_source_files_properties(src/Tone3000Browser.cpp PROPERTIES
        COMPILE_DEFINITIONS "JucePlugin_Name=\"AtiNAMatiC\";TONEMATIC=1")
endif()

# Linux fetches URLs (update check, downloads) through libcurl; Windows and macOS through their own APIs.
if(UNIX AND NOT APPLE)
    set(TONEMATIC_NEEDS_CURL TRUE)
else()
    set(TONEMATIC_NEEDS_CURL FALSE)
endif()

juce_add_gui_app(Tonematic
    PRODUCT_NAME "Tonematic"
    COMPANY_NAME "ATIJ 666 Studio"
    BUNDLE_ID "com.atij666studio.tonematic"
    # Written from src/Branding.h by `Tonematic --write-icon resources/tonematic_icon.png`.
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/resources/tonematic_icon.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "ToneMatic needs audio interface access to record."
    NEEDS_CURL ${TONEMATIC_NEEDS_CURL}
    NEEDS_WEB_BROWSER FALSE
    PLUGINHOST_AU TRUE
    PLUGINHOST_VST3 TRUE)

juce_generate_juce_header(Tonematic)

target_sources(Tonematic PRIVATE
    src/Main.cpp
    src/PlatformPaths.h
    src/MainComponent.h
    src/MainComponent.cpp
    src/MainMenuBar.h
    src/MainMenuBar.cpp
    src/TransportBar.h
    src/TransportBar.cpp
    src/EditToolbar.h
    src/EditToolbar.cpp
    src/ToolbarLayout.h
    src/Themes.h
    src/Themes.cpp
    src/ThemeEditor.h
    src/ThemeEditor.cpp
    src/StartWindow.h
    src/StartWindow.cpp
    src/MidiFileExport.h
    src/MidiFileExport.cpp
    src/EditState.h
    src/RulerBar.h
    src/RulerBar.cpp
    src/TrackListPanel.h
    src/TrackListPanel.cpp
    src/MixPanel.h
    src/MixPanel.cpp
    src/PluginHosting.h
    src/PluginHosting.cpp
    src/ChannelStrip.h
    src/ChannelStrip.cpp
    src/SessionFiles.h
    src/SessionFiles.cpp
    src/TrackInputs.h
    src/TrackStacks.h
    src/Routing.h
    src/TempoMap.h
    src/TakeFolders.h
    src/TrackGroups.h
    src/GroupDialog.h
    src/ClipTools.h
    src/FloatingTransport.h
    src/Actions.h
    src/ActionsWindow.h
    src/Fades.h
    src/PrePostRoll.h
    src/MarkersWindow.h
    src/UndoHistoryWindow.h
    src/PluginPresets.h
    src/Templates.h
    src/ExportDialog.h
    src/ChordTrack.h
    src/SmartControls.h
    src/ParallelRack.h
    src/ParallelRack.cpp
    src/StepSequencer.h
    src/StepSequencer.cpp
    src/DrumKit.h
    src/MidiEditor.h
    src/MidiEditor.cpp
    src/Inspector.cpp
    src/StereoPan.cpp
    src/LowerZone.cpp
    src/RecordingOptions.cpp
    src/LiveLoops.h
    src/LiveLoops.cpp
    src/ConsolePlugin.h
    src/ConsolePlugin.cpp
    src/ui/ConsoleSection.h
    src/EngineHelpers.h
    src/AppInfo.h
    src/StartupProfile.h
    src/Dialogs.h
    src/MediaBrowser.h
    src/MediaBrowser.cpp
    src/PluginBrowser.h
    src/PluginBrowser.cpp
    src/InsertChainStrip.h
    src/Loudness.h
    src/MasterTap.h
    src/MasterTap.cpp
    src/MasterPanel.h
    src/MasterPanel.cpp
    src/MasteringPlugin.h
    src/MasteringPlugin.cpp
    src/dsp/MasterChain.h
    src/dsp/MasterChain.cpp
    src/dsp/AudioRepair.h
    src/dsp/AudioRepair.cpp
    src/RepairPlugin.h
    src/RepairPlugin.cpp
    src/ClipRepair.h
    src/ClipRepair.cpp
    src/UpdateCheck.h
    src/UpdateCheck.cpp
    src/Accessibility.h
    src/Accessibility.cpp
    src/Language.h
    src/Language.cpp
    src/Translations.h
    src/Translations.cpp
    src/MasteringAssistant.h
    src/MasteringAssistant.cpp
    src/MonoTap.h
    src/CrashLog.h
    src/CrashLog.cpp
    src/ClapPluginFormat.h
    src/ClapPluginFormat.cpp
    src/VideoExport.h
    src/VideoExport.cpp
    src/NoteExpression.h
    src/NoteExpression.cpp
    src/RoutingMatrix.h
    src/RoutingMatrix.cpp
    src/PieMenu.h
    src/PieMenu.cpp
    src/TrackAlign.h
    src/TrackAlign.cpp
    src/MonitorSection.h
    src/MonitorSection.cpp
    src/SessionCleanup.h
    src/SessionCleanup.cpp
    src/Arranger.h
    src/Arranger.cpp
    src/CueMixes.h
    src/CueMixes.cpp
    src/MidiSync.h
    src/MidiSync.cpp
    src/NoiseReduction.h
    src/NoiseReduction.cpp
    src/AlignTools.h
    src/AlignTools.cpp
    src/ClipProcess.h
    src/ClipProcess.cpp
    src/AudioEncode.h
    src/AudioEncode.cpp
    src/Timecode.h
    src/ClipRename.h
    src/SongKey.h
    src/SongTranspose.h
    src/SongTranspose.cpp
    src/ChordTools.h
    src/ChordTools.cpp
    src/NoteExtras.h
    src/NoteExtras.cpp
    src/Microtuning.h
    src/Microtuning.cpp
    src/MidiTransform.h
    src/MidiTransform.cpp
    src/Modulators.h
    src/Modulators.cpp
    src/AutomationItems.h
    src/AutomationItems.cpp
    src/ClipAliases.h
    src/ClipAliases.cpp
    src/SessionVersions.h
    src/SessionVersions.cpp
    src/AmpPlayer.h
    src/AudioAnalysis.h
    src/AudioAnalysis.cpp
    src/SpeechToText.h
    src/SpeechToText.cpp
    src/OscControl.h
    src/OscControl.cpp
    src/BatchConvert.h
    src/BatchConvert.cpp
    src/SyncIn.h
    src/SyncIn.cpp
    src/DawProject.h
    src/DawProject.cpp
    src/AlbumAssembly.h
    src/AlbumAssembly.cpp
    src/LinkSession.h
    src/LinkSession.cpp
    src/LinkSync.h
    src/LinkSync.cpp
    src/MasterPrint.h
    src/MasterPrint.cpp
    src/MidiGenerators.h
    src/MidiGenerators.cpp
    src/Assistant.h
    src/Assistant.cpp
    src/SapiVoice.h
    src/SapiVoice.cpp
    src/VocalSynth.h
    src/VocalSynth.cpp
    src/Ambisonics.h
    src/Ambisonics.cpp
    src/Ddp.h
    src/Ddp.cpp
    src/Cfb.h
    src/Cfb.cpp
    src/Aaf.h
    src/Aaf.cpp
    src/ui/Rack.h
    src/ui/BuiltInPanels.h
    src/ui/BuiltInPanels.cpp
    src/HuiControlSurface.h
    src/HuiControlSurface.cpp
    src/TunerPlugin.h
    src/TunerPlugin.cpp
    src/ScriptFX.cpp
    src/Branding.cpp
    src/AnalyzerPlugin.h
    src/AnalyzerPlugin.cpp
    src/PitchDetect.h
    src/PitchCorrectPlugin.h
    src/PitchCorrectPlugin.cpp
    src/SamplerPlayer.h
    src/SamplerPlayer.cpp
    src/InstrumentPlayer.h
    src/InstrumentPlayer.cpp
    src/ParamKnob.h
    src/VocalPlugins.h
    src/VocalPlugins.cpp
    src/PitchEditor.h
    src/PitchEditor.cpp
    src/Varispeed.h
    src/TrackRender.h
    src/ClipTempo.h
    src/MidiLearn.h
    src/MidiLearn.cpp
    src/MidiFxPlugins.h
    src/MidiFxPlugins.cpp
    src/VideoWindow.h
    src/VideoWindow.cpp
    src/VideoDecoder.h
    src/VideoDecoder.cpp
    src/InterfaceEditor.cpp
    src/ui/PluginPanels.cpp
    src/Drummer.cpp
    src/DrumKitLibrary.cpp
    src/SoundLibrary.cpp
    src/SessionPlayers.cpp
    src/ImportSessionData.cpp
    src/RemoteControl.cpp
    src/SpatialPanner.cpp
    src/Atmos.cpp
    src/StemSplitter.cpp
    src/Scripting.cpp
    src/ScoreView.cpp
    src/SpectralEditor.cpp
    src/Sidebars.h
    src/Sidebars.cpp
    src/MixSnapshots.h
    src/TrackComments.h
    src/PreFaderMetering.h
    src/ControlSurfaces.h
    src/LoopSync.h
    src/Branding.h
    src/ConvolutionPlugin.h
    src/ConvolutionPlugin.cpp
    src/AirwindowsPlugin.h
    src/AirwindowsPlugin.cpp
    src/import/ImportedProject.h
    src/import/ProjectBuilder.h
    src/import/ProjectBuilder.cpp
    src/import/ImportTests.cpp
    src/import/ReaperImport.h
    src/import/ReaperImport.cpp
    src/import/EnergyXTImport.h
    src/import/EnergyXTImport.cpp
    src/import/LogicImport.h
    src/import/LogicImport.cpp
    src/import/ProToolsImport.h
    src/import/ProToolsImport.cpp
    src/import/AbletonImport.h
    src/import/AbletonImport.cpp
    src/import/DawProjectImport.h
    src/import/DawProjectImport.cpp
    src/import/StudioOneImport.h
    src/import/StudioOneImport.cpp
    src/import/FLStudioImport.h
    src/import/FLStudioImport.cpp
    src/import/CubaseImport.h
    src/import/CubaseImport.cpp
    src/sandbox/SandboxShared.h
    src/sandbox/SandboxShared.cpp
    src/sandbox/SandboxedPlugin.h
    src/sandbox/SandboxedPlugin.cpp
    src/TimelineMetrics.h
    src/pt/PTColours.h
    src/pt/PTLookAndFeel.h
    src/pt/PTLookAndFeel.cpp)

# Plugin hosting. (juce_add_gui_app ignores its PLUGINHOST_* options -- those
# only apply to plugin targets -- so without these no VST3 could ever be
# scanned or loaded.) LV2 too, for the LV2-first open-source plugins.
target_compile_definitions(Tonematic PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1
    $<$<PLATFORM_ID:Darwin>:JUCE_PLUGINHOST_AU=1>)

# ASIO on Windows: audio interfaces' own low-latency drivers (Focusrite, UA,
# etc.), listed under Audio Settings > Device Type. Steinberg's ASIO SDK is
# GPLv3 since 2025 and the header ships inside JUCE (native/asio).
target_compile_definitions(Tonematic PRIVATE $<$<PLATFORM_ID:Windows>:JUCE_ASIO=1>)
# A linker map next to the exe: crash.log's module offsets -> function names (tools/crashmap.py).
target_link_options(Tonematic PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/MAP>)

# Time-stretching and pitch-shifting: Signalsmith Stretch (MIT, header-only,
# ships inside Tracktion). Without an engine, the Pitch Shifter and clip
# stretching/warping silently do nothing (TimeStretcher::defaultMode = disabled).
target_compile_definitions(Tonematic PRIVATE TRACKTION_ENABLE_TIMESTRETCH_SIGNALSMITH=1)

# No web views anywhere in ToneMatic (on Linux one would need WebKitGTK).
target_compile_definitions(Tonematic PRIVATE JUCE_WEB_BROWSER=0)

# Hardware control surfaces: Tracktion's Mackie Control (MCU/XT) driver
# (ControlSurfaces.h; AtijEngineBehaviour asks for only that one).
target_compile_definitions(Tonematic PRIVATE TRACKTION_ENABLE_CONTROL_SURFACES=1)

# ARA (Melodyne-style plugins that work on a clip's audio directly): Celemony's
# ARA SDK 2.2.0 (Apache 2.0), vendored in third_party/ARA_SDK (ARA_API +
# ARA_Library, added with the user's OK 2026-10-16). Tracktion's ARA host
# also needs the VST3 SDK headers that ship inside JUCE.
target_compile_definitions(Tonematic PRIVATE JUCE_PLUGINHOST_ARA=1 TRACKTION_ENABLE_ARA=1)
target_include_directories(Tonematic PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ARA_SDK
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tracktion_engine/modules/juce/modules/juce_audio_processors_headless/format_types/VST3_SDK)

target_include_directories(Tonematic PRIVATE src)

# The amp player (src/AmpPlayer.h): the AtiNAMatiC Player where its folder is there, otherwise none.
if(TONEMATIC_ATINAMATIC)
    target_sources(Tonematic PRIVATE
        src/AtiNAMatiCAmpPlayer.cpp
        src/AtiNAMatiCPlugin.h
        src/AtiNAMatiCPlugin.cpp
        src/Tone3000Browser.h
        src/Tone3000Browser.cpp
        src/Tone3000Key.h
        ${ATINAMATIC_PLAYER_SOURCES})
    target_include_directories(Tonematic PRIVATE ${ATN}/shared/Source ${ATN}/app/Source ${ATN}/plugin/Source)
    target_link_libraries(Tonematic PRIVATE atinamatic_core atinamatic_assets)
else()
    target_sources(Tonematic PRIVATE src/AmpPlayer.cpp)
endif()
# CLAP plugin hosting (src/ClapPluginFormat): the CLAP SDK's headers, MIT.
target_include_directories(Tonematic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include)

target_link_libraries(Tonematic PRIVATE
    airwindows
    ptformat
    juce::juce_dsp
    juce::juce_cryptography
    juce::juce_osc
    tracktion::tracktion_core
    tracktion::tracktion_engine
    tracktion::tracktion_graph
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_gui_extra
    juce::juce_recommended_warning_flags)

# The user guide (Help > User Guide), next to the executable.
add_custom_command(TARGET Tonematic POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/docs/UserGuide.html"
            "$<TARGET_FILE_DIR:Tonematic>/User Guide.html")

# The Airwindows effects' full descriptions, read at runtime by the plugin
# panel's "?" button -- next to the executable.
add_custom_command(TARGET Tonematic POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/airwindows/docs"
            "$<TARGET_FILE_DIR:Tonematic>/AirwindowsDocs")

# The sounds for Tonematic Instruments: GeneralUser GS (S. Christian Collins,
# free to use and redistribute in software; ~31 MB, so it's downloaded at
# configure time rather than kept in git), pinned to one release by hash,
# copied to Sounds/ next to the executable with its licence.
set(TONEMATIC_GM_SF2 "${CMAKE_BINARY_DIR}/downloads/GeneralUser-GS.sf2")
set(TONEMATIC_GM_SF2_URL "https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/684543d5e5efaef08d02be50dcda8d552478fa60/GeneralUser-GS.sf2")
set(TONEMATIC_GM_SF2_SHA256 "9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe")
if(NOT EXISTS "${TONEMATIC_GM_SF2}")
    message(STATUS "Downloading GeneralUser GS (31 MB) for Tonematic Instruments...")
    file(DOWNLOAD "${TONEMATIC_GM_SF2_URL}" "${TONEMATIC_GM_SF2}" EXPECTED_HASH SHA256=${TONEMATIC_GM_SF2_SHA256} STATUS sf2_status)
    list(GET sf2_status 0 sf2_code)
    if(NOT sf2_code EQUAL 0)
        file(REMOVE "${TONEMATIC_GM_SF2}")
        message(WARNING "GeneralUser GS couldn't be downloaded (${sf2_status}); Tonematic Instruments will ask for a SoundFont instead.")
    endif()
endif()
if(EXISTS "${TONEMATIC_GM_SF2}")
    add_custom_command(TARGET Tonematic POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Tonematic>/Sounds"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TONEMATIC_GM_SF2}" "$<TARGET_FILE_DIR:Tonematic>/Sounds/GeneralUser-GS.sf2"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/third_party/generaluser-gs/LICENSE.txt"
                "$<TARGET_FILE_DIR:Tonematic>/Sounds/GeneralUser-GS LICENSE.txt")
endif()

# The bundled open-source plugins (VST3s in Plugins/ next to the app).
# (Windows for now: on macOS and Linux they're still to be ported to the build.)
if(WIN32)
    include(third_party/BundledPlugins.cmake)
endif()
foreach(p ${TONEMATIC_BUNDLED_PLUGINS})
    add_dependencies(Tonematic ${p})
endforeach()
# Plugins/ is rebuilt from scratch each time, so a removed plugin doesn't linger.
add_custom_command(TARGET Tonematic POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:Tonematic>/Plugins")
foreach(entry ${TONEMATIC_BUNDLED_VST3_DIRS})
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 collection)
    list(GET parts 1 dir)
    get_filename_component(bundle ${dir} NAME)
    list(LENGTH parts n)
    if(n GREATER 2) # "<collection>|<dir>|<name in the collection>"
        list(GET parts 2 bundle)
    endif()
    add_custom_command(TARGET Tonematic POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${dir}" "$<TARGET_FILE_DIR:Tonematic>/Plugins/${collection}/${bundle}")
endforeach()


# TonematicSetup: the Windows installer / uninstaller (src/setup). The
# package script appends the app to it (tools/package-windows.ps1).
if (WIN32)
    juce_add_gui_app(TonematicSetup
        PRODUCT_NAME "Tonematic Setup"
        COMPANY_NAME "ATIJ 666 Studio"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/resources/tonematic_icon.png"
        NEEDS_CURL FALSE
        NEEDS_WEB_BROWSER FALSE)
    juce_generate_juce_header(TonematicSetup)
    juce_add_binary_data(TonematicSetupData SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/resources/tonematic_icon.png")
    target_sources(TonematicSetup PRIVATE src/setup/SetupMain.cpp)
    target_compile_definitions(TonematicSetup PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_APPLICATION_NAME_STRING="Tonematic Setup" JUCE_APPLICATION_VERSION_STRING="1.0")
    target_link_libraries(TonematicSetup PRIVATE
        TonematicSetupData
        juce::juce_gui_basics
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
endif()

# Safe Mode: TonematicPluginHost runs one third-party plugin in its own
# process, so a crash or hang in it can't take Tonematic down (src/sandbox/).
# Built with Tonematic and copied next to Tonematic.exe.
juce_add_gui_app(TonematicPluginHost
    PRODUCT_NAME "TonematicPluginHost"
    COMPANY_NAME "ATIJ 666 Studio"
    NEEDS_CURL FALSE
    NEEDS_WEB_BROWSER FALSE
    PLUGINHOST_VST3 TRUE)
juce_generate_juce_header(TonematicPluginHost)
target_sources(TonematicPluginHost PRIVATE
    src/sandbox/PluginHostMain.cpp
    src/sandbox/SandboxShared.h
    src/sandbox/SandboxShared.cpp
    src/ClapPluginFormat.h
    src/ClapPluginFormat.cpp)
target_compile_definitions(TonematicPluginHost PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1 JUCE_PLUGINHOST_ARA=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="TonematicPluginHost" JUCE_APPLICATION_VERSION_STRING="1.0")
# (ARA too: the host also scans plugins for Tonematic -- see PluginHosting's
# out-of-process scanner -- and the scan records ARA support.)
target_include_directories(TonematicPluginHost PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ARA_SDK
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tracktion_engine/modules/juce/modules/juce_audio_processors_headless/format_types/VST3_SDK)
target_link_libraries(TonematicPluginHost PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
add_dependencies(Tonematic TonematicPluginHost)

# A tiny CLAP instrument, only for testing the CLAP hosting (--batch clap,
# TONEMATIC_CLAP_TEST_FILE, which tools/regress.sh points at it); not shipped.
add_library(TonematicClapTestSynth MODULE EXCLUDE_FROM_ALL tools/clap-test-synth/TestSynth.cpp)
target_include_directories(TonematicClapTestSynth PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include)
set_target_properties(TonematicClapTestSynth PROPERTIES PREFIX "" SUFFIX ".clap" CXX_STANDARD 17)
add_dependencies(Tonematic TonematicClapTestSynth)   # (tiny; lands in build-win/Release, outside what's packaged)
add_custom_command(TARGET TonematicPluginHost POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Tonematic>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:TonematicPluginHost>" "$<TARGET_FILE_DIR:Tonematic>")

# ONNX Runtime (Microsoft, MIT; prebuilt, third_party/onnxruntime) for the Stem
# Splitter's model. Delay-loaded: Tonematic starts without touching it, and it
# loads from beside Tonematic.exe (not Windows' own older copy in System32).
# Its binaries (lib/) aren't kept in git: the first configure downloads
# Microsoft's release, pinned by hash, and takes them from it.
set(TONEMATIC_ORT_LIB "${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime/lib")
target_include_directories(Tonematic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime/include)
if(WIN32)
if(NOT EXISTS "${TONEMATIC_ORT_LIB}/onnxruntime.dll")
    set(ort_zip "${CMAKE_BINARY_DIR}/downloads/onnxruntime-win-x64-1.31.0.zip")
    message(STATUS "Downloading ONNX Runtime 1.31.0 (83 MB) for the Stem Splitter...")
    file(DOWNLOAD "https://github.com/microsoft/onnxruntime/releases/download/v1.31.0/onnxruntime-win-x64-1.31.0.zip" "${ort_zip}"
         EXPECTED_HASH SHA256=3958d8a44984160692c1b4ffd0de3cb48f8c39f9d34bb31e433db06e30b82195)
    file(ARCHIVE_EXTRACT INPUT "${ort_zip}" DESTINATION "${CMAKE_BINARY_DIR}/downloads"
         PATTERNS "*/lib/onnxruntime.dll" "*/lib/onnxruntime.lib" "*/lib/onnxruntime_providers_shared.dll")
    file(COPY "${CMAKE_BINARY_DIR}/downloads/onnxruntime-win-x64-1.31.0/lib/" DESTINATION "${TONEMATIC_ORT_LIB}")
endif()
target_link_libraries(Tonematic PRIVATE ${TONEMATIC_ORT_LIB}/onnxruntime.lib delayimp)
target_link_options(Tonematic PRIVATE /DELAYLOAD:onnxruntime.dll)
add_custom_command(TARGET Tonematic POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${TONEMATIC_ORT_LIB}/onnxruntime.dll
        ${TONEMATIC_ORT_LIB}/onnxruntime_providers_shared.dll
        $<TARGET_FILE_DIR:Tonematic>)
else()
    # macOS (Apple Silicon) and Linux (x64): Microsoft's builds of the same
    # version, linked normally and copied next to the executable, which finds
    # it there (rpath @executable_path / $ORIGIN).
    if(APPLE)
        set(ort_name onnxruntime-osx-arm64-1.31.0)
        set(ort_hash 1031b36dd3bdaa8d976a6130d9cf2a05e9be320b93ae804f8427b91dc3432afc)
        set(ort_file libonnxruntime.1.31.0.dylib)
        set(ort_rpath "@executable_path")
    else()
        set(ort_name onnxruntime-linux-x64-1.31.0)
        set(ort_hash cc5c72baf5ae5c8238a6841f0897227be2d02826b9cf98eaf02fdefaeeb03a57)
        set(ort_file libonnxruntime.so.1)
        set(ort_rpath "$ORIGIN")
    endif()
    set(ort_dir "${CMAKE_BINARY_DIR}/downloads/${ort_name}")
    if(NOT EXISTS "${ort_dir}/lib/${ort_file}")
        message(STATUS "Downloading ONNX Runtime 1.31.0 for the Stem Splitter...")
        file(DOWNLOAD "https://github.com/microsoft/onnxruntime/releases/download/v1.31.0/${ort_name}.tgz"
             "${CMAKE_BINARY_DIR}/downloads/${ort_name}.tgz" EXPECTED_HASH SHA256=${ort_hash})
        file(ARCHIVE_EXTRACT INPUT "${CMAKE_BINARY_DIR}/downloads/${ort_name}.tgz" DESTINATION "${CMAKE_BINARY_DIR}/downloads")
    endif()
    target_link_libraries(Tonematic PRIVATE "${ort_dir}/lib/${ort_file}")
    set_target_properties(Tonematic PROPERTIES BUILD_RPATH "${ort_rpath}" INSTALL_RPATH "${ort_rpath}")
    add_custom_command(TARGET Tonematic POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy "${ort_dir}/lib/${ort_file}" "$<TARGET_FILE_DIR:Tonematic>/${ort_file}")
endif()

# whisper.cpp (ggml-org, MIT; v1.9.5 source in third_party/whisper.cpp, the
# CPU backend only) for speech-to-text (src/SpeechToText.*). Static, no
# OpenMP (ggml's own threads), AVX2/FMA/F16C rather than this machine's own
# instruction set, so the build runs on any PC from the last ten years.
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(WHISPER_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
set(GGML_AVX ON CACHE BOOL "" FORCE)
set(GGML_AVX2 ON CACHE BOOL "" FORCE)
set(GGML_FMA ON CACHE BOOL "" FORCE)
set(GGML_F16C ON CACHE BOOL "" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
set(GGML_METAL OFF CACHE BOOL "" FORCE)   # (macOS: the CPU backend too, as everywhere)
set(GGML_BLAS OFF CACHE BOOL "" FORCE)    # (only the CPU backend is in third_party/whisper.cpp)
set(GGML_BACKEND_DL OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/whisper.cpp EXCLUDE_FROM_ALL)
target_link_libraries(Tonematic PRIVATE whisper)

# The AAF template (resources/aaf, made by tools/aaf/make_template.py): the dictionary every AAF needs.
juce_add_binary_data(tonematic_aaf_data HEADER_NAME BinaryData_Aaf.h NAMESPACE BinaryData_Aaf
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/resources/aaf/template.aaf)
target_link_libraries(Tonematic PRIVATE tonematic_aaf_data)

# The built-in languages (Options > Language; src/Language.h): JUCE translation files.
juce_add_binary_data(tonematic_languages HEADER_NAME BinaryData_Languages.h NAMESPACE BinaryData_Languages
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/resources/languages/es.txt ${CMAKE_CURRENT_SOURCE_DIR}/resources/languages/id.txt)
target_link_libraries(Tonematic PRIVATE tonematic_languages)

# Ableton Link (Ableton, GPLv2+; Link 4.1 headers and the asio they use, in
# third_party/link) for tempo and beat sync with other apps. Only
# src/LinkSession.cpp sees Link and asio (winsock clashes with JUCE's headers).
set_source_files_properties(src/LinkSession.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/link/include;${CMAKE_CURRENT_SOURCE_DIR}/third_party/link/asio/include"
    SKIP_PRECOMPILE_HEADERS ON)
if(WIN32)
    set_property(SOURCE src/LinkSession.cpp PROPERTY COMPILE_DEFINITIONS
        "LINK_PLATFORM_WINDOWS=1;INCL_EXTRA_HTON_FUNCTIONS=1;_WIN32_WINNT=0x0601;ASIO_STANDALONE=1;NOMINMAX=1;WIN32_LEAN_AND_MEAN=1")
    target_link_libraries(Tonematic PRIVATE ws2_32 iphlpapi winmm sapi ole32)   # (sapi: the Vocal Synth's voices)
elseif(APPLE)
    set_property(SOURCE src/LinkSession.cpp PROPERTY COMPILE_DEFINITIONS "LINK_PLATFORM_MACOSX=1;ASIO_STANDALONE=1")
else()
    set_property(SOURCE src/LinkSession.cpp PROPERTY COMPILE_DEFINITIONS "LINK_PLATFORM_LINUX=1;ASIO_STANDALONE=1")
    target_link_libraries(Tonematic PRIVATE atomic)   # (GCC: std::atomic of larger types)
endif()

# Lua 5.4 (MIT, source in third_party/lua) for Tonematic's scripts (src/Scripting.*).
file(GLOB TONEMATIC_LUA_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua/src/*.c)
add_library(tonematic_lua STATIC ${TONEMATIC_LUA_SOURCES})
target_include_directories(tonematic_lua PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua/src)
target_link_libraries(Tonematic PRIVATE tonematic_lua)
