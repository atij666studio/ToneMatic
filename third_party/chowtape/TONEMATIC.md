# ChowTape in Tonematic

CHOWTapeModel (AnalogTapeModel) by Jatin Chowdhury, GPL-3, from
https://github.com/jatinchowdhury18/AnalogTapeModel at 604372e, with its
submodules at the commits it pins:

- Plugin/modules/RTNeural 0ec5023 (+ modules/xsimd 31298c8)
- Plugin/modules/chowdsp_utils 39851f1
- Plugin/modules/foleys_gui_magic bf56946 (Chowdhury-DSP fork)

Left out: the paper, simulations, manual, tests, installers, screenshots,
the pinned JUCE fork (Tonematic's own JUCE 8 is used, via CUSTOM_JUCE_PATH)
and clap-juce-extensions (CLAP is off); tests/benchmarks/examples of the
submodules.

Built by `third_party/BundledPlugins.cmake` as a VST3 only, with
`-DCHOWTAPE_BUILD_CLAP=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5` (the pinned
RTNeural asks for a CMake minimum that CMake 4 no longer accepts).

## Changes for JUCE 8 (each marked or trivially visible in place)

- `Font::getStringWidth/getStringWidthFloat` (removed) replaced with
  `GlyphArrangement::getStringWidthInt/getStringWidth` in
  Source/GUI/TitleComp.cpp, TooltipComp.cpp, Visualizers/TapeScope.cpp,
  chowdsp_utils PluginComponents (InfoComp, TitleComp, TooltipComp) and
  foleys_gui_magic Layout/foleys_Decorator.cpp.
- foleys_gui_magic General/foleys_MagicGUIState.cpp: `startThread (3)` ->
  `startThread (Thread::Priority::low)`.
- Source/Processors/Timing_Effects/FlutterProcess.h, WowProcess.h: the
  write-pointer arrays are `float* const*` (JUCE 8's
  `getArrayOfWritePointers` type).
