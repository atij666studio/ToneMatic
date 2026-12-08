# Tonematic's bundled open-source plugins, built from the vendored sources
# in third_party/ as VST3s and copied next to Tonematic.exe into
# Plugins/<collection>/, where Tonematic registers them by itself and lists
# them in the insert menu under the collection's name (see PluginHosting's
# bundled plugins). Each one is its own VST3 module, so plugins that reuse
# the same class names (all four Dragonfly reverbs do) can't collide.
#
#   - Dragonfly Reverb (GPL-3): Hall, Room, Plate, Early Reflections   [DPF]
#   - ZAM (GPL-2+): compressors, multiband, maximiser, gates, EQs,
#     delay/echo, tube, saturation, Child 670, phono                    [DPF]
#   - Dexed (GPL-3): DX7 FM synth                                       [JUCE]
#   - Chowdhury DSP (GPL-3): BYOD, ChowTape                             [JUCE]
#   - IEM (GPL-3): the IEM Plugin Suite                                 [JUCE]
#   - Surge XT (GPL-3): Surge XT synth, Surge XT Effects                [JUCE]
#   - x42 (GPL-2+): x42-comp, x42-dpl, x42-eq                           [LV2, MSVC]
#   - LSP (LGPL-3): Linux Studio Plugins                                [MinGW, MSYS2]
#
# DPF plugins are built without DPF's UI library (DPF switches its UI off
# without it); Tonematic shows its own controls for them. JUCE plugins are
# separate CMake projects, built as sub-builds against Tonematic's own JUCE
# (no second JUCE in the repo) -- see each one's TONEMATIC.md for the
# small compatibility changes made to it.

set(DPF_LIBRARIES OFF CACHE BOOL "" FORCE)
set(DPF_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/dpf ${CMAKE_BINARY_DIR}/dpf EXCLUDE_FROM_ALL)

set(TONEMATIC_BUNDLED_PLUGINS)       # targets to build first
set(TONEMATIC_BUNDLED_VST3_DIRS)     # "<collection>|<.vst3 bundle path>" entries

function(tonematic_dpf_plugin COLLECTION NAME DIR)
    dpf_add_plugin(${NAME} TARGETS vst3 FILES_DSP ${ARGN})
    # DistrhoPluginInfo.h and the plugin's own headers.
    target_include_directories(${NAME} PUBLIC ${DIR})
    if (MSVC)
        target_compile_options(${NAME}-dsp PRIVATE /w /bigobj)
        target_compile_definitions(${NAME} PUBLIC _USE_MATH_DEFINES NOMINMAX)
    endif()
    set(TONEMATIC_BUNDLED_PLUGINS ${TONEMATIC_BUNDLED_PLUGINS} ${NAME}-vst3 PARENT_SCOPE)
    set(TONEMATIC_BUNDLED_VST3_DIRS ${TONEMATIC_BUNDLED_VST3_DIRS} "${COLLECTION}|${CMAKE_BINARY_DIR}/bin/${NAME}.vst3" PARENT_SCOPE)
endfunction()

# JUCE-based plugins: each is its own CMake project (with juce_add_plugin).
#   tonematic_juce_plugins (<name> <source dir> COLLECTION <name>
#                           TARGETS <vst3 targets...> BUNDLES <bundle paths in its build dir...>
#                           ARGS <cmake args...>)
include(ExternalProject)
set(TONEMATIC_JUCE_DIR ${CMAKE_CURRENT_LIST_DIR}/tracktion_engine/modules/juce)

# These are large builds (each compiles its own JUCE; together 30 GB+ of build
# output). OFF builds Tonematic without them -- for development builds on a full disk.
option(TONEMATIC_BUNDLE_JUCE_PLUGINS "Build and bundle the JUCE-based plugins (Surge XT, IEM, BYOD, ChowTape, Dexed)" ON)

function(tonematic_juce_plugins NAME SOURCE_DIR)
    if (NOT TONEMATIC_BUNDLE_JUCE_PLUGINS)
        return()
    endif()
    cmake_parse_arguments(P "" "COLLECTION" "TARGETS;BUNDLES;ARGS" ${ARGN})
    ExternalProject_Add(${NAME}-build
        SOURCE_DIR ${SOURCE_DIR}
        BINARY_DIR ${CMAKE_BINARY_DIR}/ext/${NAME}
        CMAKE_ARGS ${P_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release --target ${P_TARGETS} --parallel
        INSTALL_COMMAND ""
        BUILD_ALWAYS TRUE
        USES_TERMINAL_BUILD TRUE)
    set(dirs ${TONEMATIC_BUNDLED_VST3_DIRS})
    foreach(b ${P_BUNDLES})
        list(APPEND dirs "${P_COLLECTION}|${CMAKE_BINARY_DIR}/ext/${NAME}/${b}")
    endforeach()
    set(TONEMATIC_BUNDLED_PLUGINS ${TONEMATIC_BUNDLED_PLUGINS} ${NAME}-build PARENT_SCOPE)
    set(TONEMATIC_BUNDLED_VST3_DIRS ${dirs} PARENT_SCOPE)
endfunction()

# --- Dragonfly Reverb ------------------------------------------------------------
set(DF ${CMAKE_CURRENT_LIST_DIR}/dragonfly-reverb)
set(DF_FREEVERB
    ${DF}/common/kiss_fft/kiss_fft.c ${DF}/common/kiss_fft/kiss_fftr.c
    ${DF}/common/freeverb/allpass.cpp ${DF}/common/freeverb/biquad.cpp ${DF}/common/freeverb/comb.cpp
    ${DF}/common/freeverb/delay.cpp ${DF}/common/freeverb/delayline.cpp ${DF}/common/freeverb/earlyref.cpp
    ${DF}/common/freeverb/efilter.cpp ${DF}/common/freeverb/nrev.cpp ${DF}/common/freeverb/nrevb.cpp
    ${DF}/common/freeverb/progenitor.cpp ${DF}/common/freeverb/progenitor2.cpp ${DF}/common/freeverb/revbase.cpp
    ${DF}/common/freeverb/slot.cpp ${DF}/common/freeverb/strev.cpp ${DF}/common/freeverb/utils.cpp
    ${DF}/common/freeverb/zrev.cpp ${DF}/common/freeverb/zrev2.cpp)

foreach(df hall-reverb room-reverb plate-reverb early-reflections)
    string(REPLACE "-" ";" parts ${df})
    set(name "Dragonfly")
    foreach(part ${parts})
        string(SUBSTRING ${part} 0 1 first)
        string(TOUPPER ${first} first)
        string(SUBSTRING ${part} 1 -1 rest)
        string(APPEND name "${first}${rest}")
    endforeach()
    set(dir ${DF}/plugins/dragonfly-${df})
    tonematic_dpf_plugin("Dragonfly Reverb" ${name} ${dir} ${dir}/DSP.cpp ${dir}/Plugin.cpp ${DF_FREEVERB})
    target_include_directories(${name} PUBLIC ${DF}/common)
    target_compile_definitions(${name} PUBLIC LIBFV3_FLOAT)
endforeach()

# --- ZAM Plugins -----------------------------------------------------------------
set(ZAM ${CMAKE_CURRENT_LIST_DIR}/zam-plugins/plugins)

foreach(z ZaMaximX2 ZaMultiComp ZaMultiCompX2 ZamAutoSat ZamComp ZamCompX2 ZamDelay ZamDynamicEQ
          ZamEQ2 ZamEcho ZamGEQ31 ZamGate ZamGateX2 ZamPhono)
    tonematic_dpf_plugin(ZAM ${z} ${ZAM}/${z} ${ZAM}/${z}/${z}Plugin.cpp)
endforeach()

tonematic_dpf_plugin(ZAM ZamChild670 ${ZAM}/ZamChild670
    ${ZAM}/ZamChild670/ZamChild670Plugin.cpp ${ZAM}/ZamChild670/sidechainamplifier.cpp
    ${ZAM}/ZamChild670/tubemodel.cpp ${ZAM}/ZamChild670/variablemuamplifier.cpp
    ${ZAM}/ZamChild670/wdfcircuits.cpp ${ZAM}/ZamChild670/wavechild670.cpp)
if (MSVC)
    target_compile_options(ZamChild670 INTERFACE "/FI${CMAKE_CURRENT_LIST_DIR}/zam-plugins/msvc_compat.h")
endif()

tonematic_dpf_plugin(ZAM ZamTube ${ZAM}/ZamTube
    ${ZAM}/ZamTube/ZamTubePlugin.cpp ${ZAM}/ZamTube/tonestacks.cpp ${ZAM}/ZamTube/triode.cpp)

# --- Dexed (GPL-3): the DX7 FM synth ------------------------------------------------
tonematic_juce_plugins(Dexed ${CMAKE_CURRENT_LIST_DIR}/dexed
    COLLECTION "Dexed"
    TARGETS Dexed_VST3
    BUNDLES Source/Dexed_artefacts/Release/VST3/Dexed.vst3
    ARGS -DDEXED_JUCE_PATH=${TONEMATIC_JUCE_DIR})

# --- Chowdhury DSP (GPL-3): BYOD, build-your-own-distortion ------------------------
tonematic_juce_plugins(BYOD ${CMAKE_CURRENT_LIST_DIR}/byod
    COLLECTION "Chowdhury DSP"
    TARGETS BYOD_VST3
    BUNDLES BYOD_artefacts/Release/VST3/BYOD.vst3
    ARGS -DBYOD_JUCE_PATH=${TONEMATIC_JUCE_DIR})

# --- Chowdhury DSP (GPL-3): ChowTape, the analog tape model --------------------------
# Its pinned RTNeural predates CMake 4's minimum, hence the policy version.
tonematic_juce_plugins(ChowTape ${CMAKE_CURRENT_LIST_DIR}/chowtape/Plugin
    COLLECTION "Chowdhury DSP"
    TARGETS CHOWTapeModel_VST3
    BUNDLES CHOWTapeModel_artefacts/Release/VST3/CHOWTapeModel.vst3
    ARGS -DCUSTOM_JUCE_PATH=${TONEMATIC_JUCE_DIR} -DCHOWTAPE_BUILD_CLAP=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5)

# --- IEM Plugin Suite (GPL-3) -----------------------------------------------------------
set(IEM_PLUGINS AllRADecoder CoordinateConverter DirectionalCompressor DirectivityShaper DistanceCompensator
    DualDelay EnergyVisualizer FdnReverb GranularEncoder MatrixMultiplier MultiBandCompressor MultiEncoder
    MultiEQ OmniCompressor ProbeDecoder RoomEncoder SceneRotator SimpleDecoder StereoEncoder ToolBox)
set(IEM_TARGETS)
set(IEM_BUNDLES)
foreach(p ${IEM_PLUGINS})
    list(APPEND IEM_TARGETS ${p}_VST3)
    list(APPEND IEM_BUNDLES ${p}/${p}_artefacts/Release/VST3/${p}.vst3)
endforeach()
tonematic_juce_plugins(IEM ${CMAKE_CURRENT_LIST_DIR}/iem
    COLLECTION "IEM"
    TARGETS ${IEM_TARGETS}
    BUNDLES ${IEM_BUNDLES}
    ARGS -DIEM_JUCE_PATH=${TONEMATIC_JUCE_DIR} -DIEM_BUILD_VST3=ON -DIEM_BUILD_STANDALONE=OFF -DIEM_POST_BUILD_INSTALL=NO)

# --- Surge XT (GPL-3): synth + Surge XT Effects -------------------------------------
# third_party/surge, trimmed (see its TONEMATIC.md). The factory data goes next
# to the plugins as SurgeXTData (Surge's portable layout).
set(SURGE ${CMAKE_CURRENT_LIST_DIR}/surge)
tonematic_juce_plugins(Surge ${SURGE}
    COLLECTION "Surge XT"
    TARGETS surge-xt_VST3 surge-fx_VST3
    BUNDLES "src/surge-xt/surge-xt_artefacts/Release/VST3/Surge XT.vst3"
            "src/surge-fx/surge-fx_artefacts/Release/VST3/Surge XT Effects.vst3"
    ARGS -DSURGE_JUCE_PATH=${TONEMATIC_JUCE_DIR} -DSURGE_BUILD_CLAP=OFF -DSURGE_BUILD_LV2=OFF
         -DSURGE_SKIP_STANDALONE=ON -DSURGE_COPY_AFTER_BUILD=OFF -DBUILD_TESTING=OFF
         -DSURGE_BUILD_TESTRUNNER=OFF -DSURGE_BUILD_PYTHON_BINDINGS=OFF)
foreach(d fx_presets modulator_presets tuning_library wavetables skins impulses_factory patches_factory)
    list(APPEND TONEMATIC_BUNDLED_VST3_DIRS "Surge XT|${SURGE}/resources/data/${d}|SurgeXTData/${d}")
endforeach()

# --- x42 (GPL-2+): compressor, peak limiter, parametric EQ -------------------------
# LV2 plugins, built with MSVC from the vendored sources (see x42/X42Plugins.cmake).
include(${CMAKE_CURRENT_LIST_DIR}/x42/X42Plugins.cmake)

# --- LSP (LGPL-3): the Linux Studio Plugins, ~200 plugins in one VST3 --------------
# LSP builds only with GCC and GNU make, so this needs MSYS2 with its MinGW
# compiler and make (pacman -S mingw-w64-x86_64-gcc make); without them LSP is
# skipped and everything else still builds. See lsp-build.sh and lsp/TONEMATIC.md.
set(TONEMATIC_MSYS2_DIR "C:/msys64" CACHE PATH "MSYS2 installation (for the LSP plugins)")
if(EXISTS ${TONEMATIC_MSYS2_DIR}/mingw64/bin/gcc.exe AND EXISTS ${TONEMATIC_MSYS2_DIR}/usr/bin/make.exe)
    add_custom_target(LSP-build
        COMMAND ${CMAKE_COMMAND} -E env MSYSTEM=MINGW64
                ${TONEMATIC_MSYS2_DIR}/usr/bin/bash.exe -l ${CMAKE_CURRENT_LIST_DIR}/lsp-build.sh
                ${CMAKE_CURRENT_LIST_DIR}/lsp ${CMAKE_BINARY_DIR}/ext/LSP
        USES_TERMINAL VERBATIM)
    list(APPEND TONEMATIC_BUNDLED_PLUGINS LSP-build)
    list(APPEND TONEMATIC_BUNDLED_VST3_DIRS "LSP|${CMAKE_BINARY_DIR}/ext/LSP/lsp-plugins.vst3")
else()
    message(STATUS "LSP plugins skipped: no MSYS2 MinGW gcc/make at ${TONEMATIC_MSYS2_DIR}")
endif()
