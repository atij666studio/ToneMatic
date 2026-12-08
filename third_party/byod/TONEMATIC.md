# BYOD in Tonematic

BYOD ("Build Your Own Distortion", GPL-3, Chowdhury DSP), copied from
github.com/Chowdhury-DSP/BYOD with its modules at the commits it pins
(VERSION.txt), minus their tests/examples/docs. Built by Tonematic as a VST3
(third_party/BundledPlugins.cmake) against Tonematic's own JUCE instead of the
JUCE it pins, and bundled in Plugins/.

Changes here (keep them when updating):
- modules/CMakeLists.txt: JUCE from BYOD_JUCE_PATH; JUCE version label fixed.
- CMakeLists.txt: VST3 only; CLAP off by default.
- Font::getStringWidth(Float) -> juce::GlyphArrangement::getStringWidth(Int)
  (removed from this JUCE) in src/gui/... and chowdsp_utils' PluginComponents.
- src/processors/other/poly_octave/PolyOctaveV2FilterBankImpl.cpp: SSE path
  also for MSVC x64 (it defines _M_X64, not __SSE2__; MSVC rejects #warning).
- modules/CMakeLists.txt: JUCE_JACK off on Windows.
- src/CMakeLists.txt: pch.h force-included (/FI) into BYOD's own .cpp files instead of
  being a precompiled header (that was also forced into the JUCE module sources).
- src/processors/drive/neural_utils/RNNAccelerated.h: the AVX variant also for MSVC x64.
- src/CMakeLists.txt: unity build off (Tonematic's JUCE module sources aren't excluded from it).
- src/processors/other/krusher/krusher_fallback_impl.h: #include <limits> (MSVC).
