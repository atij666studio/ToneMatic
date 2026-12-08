# x42 LV2 plugins (Robin Gareus, GPL-2+), built here with MSVC instead of their
# Makefiles (which need GCC/MinGW): DSP only -- no robtk GUI and no inline
# display (that needs cairo/pango) -- Tonematic shows its own controls for
# them. Each becomes an LV2 bundle (<name>.lv2 with the .dll and the .ttl
# files the Makefile would generate) in Plugins/x42.
#
# Included from BundledPlugins.cmake; uses TONEMATIC_JUCE_DIR for the LV2
# headers JUCE ships.

set(X42_DIR ${CMAKE_CURRENT_LIST_DIR})
set(X42_LV2_HEADERS ${TONEMATIC_JUCE_DIR}/modules/juce_audio_processors_headless/format_types/LV2_SDK/lv2)

# Same substitutions as the Makefiles' sed lines, for a build without a GUI
# (no @UITTL@, no MOD labels, no signature).
function(x42_ttl_ports NAME SUFFIX NAMESUFFIX CTLSIZE MINOR OUT)
    file(READ ${X42_DIR}/${NAME}.lv2/lv2ttl/${NAME}.ports.ttl.in t)
    string(REPLACE "@LV2NAME@" "${NAME}" t "${t}")
    string(REPLACE "@URISUFFIX@" "${SUFFIX}" t "${t}")
    string(REPLACE "@NAMESUFFIX@" "${NAMESUFFIX}" t "${t}")
    string(REPLACE "@CTLSIZE@" "${CTLSIZE}" t "${t}")
    string(REPLACE "@SIGNATURE@" "" t "${t}")
    string(REPLACE "@VERSION@" "lv2:microVersion 0 ;lv2:minorVersion ${MINOR} ;" t "${t}")
    string(REPLACE "@UITTL@" "" t "${t}")
    string(REPLACE "@MODBRAND@" "" t "${t}")
    string(REPLACE "@MODLABEL@" "" t "${t}")
    file(READ ${X42_DIR}/${NAME}.lv2/lv2ttl/${NAME}.${SUFFIX}.ttl.in tail)
    set(${OUT} "${t}${tail}" PARENT_SCOPE)
endfunction()

# tonematic_x42_plugin (<name> <version> <mono ctl size> <stereo ctl size> <C|CXX> sources...)
function(tonematic_x42_plugin NAME VERSION CTL_MONO CTL_STEREO LANG)
    set(out ${CMAKE_BINARY_DIR}/x42/${NAME}.lv2)
    # LV2 minorVersion for a tagged release: major*65536 + minor*256 + micro*2
    string(REPLACE "." ";" v "${VERSION}")
    list(GET v 0 major)
    list(GET v 1 minor)
    list(GET v 2 micro)
    math(EXPR lv2min "${major} * 65536 + ${minor} * 256 + ${micro} * 2")

    file(READ ${X42_DIR}/${NAME}.lv2/lv2ttl/manifest.ttl.in m)
    string(REPLACE "@LV2NAME@" "${NAME}" m "${m}")
    string(REPLACE "@LIB_EXT@" ".dll" m "${m}")
    file(WRITE ${out}/manifest.ttl "${m}")

    file(READ ${X42_DIR}/${NAME}.lv2/lv2ttl/${NAME}.ttl.in head)
    string(REPLACE "@LV2NAME@" "${NAME}" head "${head}")
    x42_ttl_ports(${NAME} mono " Mono" ${CTL_MONO} ${lv2min} mono)
    x42_ttl_ports(${NAME} stereo " Stereo" ${CTL_STEREO} ${lv2min} stereo)
    file(WRITE ${out}/${NAME}.ttl "${head}${mono}${stereo}")

    set(target x42-${NAME})
    set(sources)
    foreach(s ${ARGN})
        list(APPEND sources ${X42_DIR}/${NAME}.lv2/${s})
    endforeach()
    add_library(${target} MODULE ${sources})
    if(LANG STREQUAL "CXX")
        set_source_files_properties(${sources} PROPERTIES LANGUAGE CXX)
    endif()
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME ${NAME} PREFIX ""
        LIBRARY_OUTPUT_DIRECTORY $<1:${out}>     # no per-config subfolder
        C_STANDARD 11)
    target_include_directories(${target} PRIVATE ${X42_LV2_HEADERS} ${X42_DIR}/${NAME}.lv2/src)
    target_compile_definitions(${target} PRIVATE HAVE_LV2_1_18_6 _USE_MATH_DEFINES NOMINMAX _CRT_SECURE_NO_WARNINGS)
    if(MSVC)
        target_compile_options(${target} PRIVATE /fp:fast /W1)
    endif()

    set(TONEMATIC_BUNDLED_PLUGINS ${TONEMATIC_BUNDLED_PLUGINS} ${target} PARENT_SCOPE)
    set(TONEMATIC_BUNDLED_VST3_DIRS ${TONEMATIC_BUNDLED_VST3_DIRS} "x42|${out}" PARENT_SCOPE)
endfunction()

# The control-port buffer sizes (@CTLSIZE@) are the Makefiles' own.
tonematic_x42_plugin(darc 0.7.4 1024 1024 C   src/lv2.c)               # x42-comp: compressor
tonematic_x42_plugin(dpl  0.7.3 1024 1024 CXX src/lv2.cc src/peaklim.cc)  # x42-dpl: peak limiter
tonematic_x42_plugin(fil4 0.8.13 65888 131424 CXX src/lv2.c)           # x42-eq: parametric EQ
