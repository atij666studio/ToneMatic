# Dexed in Tonematic

Dexed (GPL-3), copied from github.com/asb2m10/dexed (see VERSION.txt), with
its tuning-library, surgesynthteam_tuningui and MTS-ESP client. Built by
Tonematic as a VST3 (third_party/BundledPlugins.cmake) against Tonematic's
own JUCE (third_party/tracktion_engine/modules/juce) instead of its own JUCE
submodule, and bundled in Plugins/.

Changes here (keep them when updating):
- CMakeLists.txt: clap-juce-extensions only if present (not copied).
- Source/CMakeLists.txt: VST3 only (no Standalone); COPY_PLUGIN_AFTER_BUILD
  off (never install into the system VST3 folder); CLAP only if available.
- Source/TonematicCompat.h (new), SysexComm.cpp, ParamDialog.cpp: MIDI
  device lists/opening through JUCE 8's device-info API (the index-based
  getDevices()/openDevice(int) are gone).
- Source/PluginProcessor.h: CLAP base class only when the extensions exist.
- Source/CMakeLists.txt: JUCE_JACK off on Windows (no JACK headers there).
- Source/PluginParam.cpp: change gestures through the parameter (JUCE 8
  dropped the processor's index-based versions).
- Source/CartManager.h: text width through GlyphArrangement (JUCE 8).
