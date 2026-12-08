# IEM Plugin Suite in Tonematic

IEM Plugin Suite (GPL-3, IEM Graz), copied from git.iem.at/audioplugins/IEMPluginSuite
(VERSION.txt) with its ht-api-juce submodule, without its JUCE submodule.
Built by Tonematic as VST3s (third_party/BundledPlugins.cmake: VST3 on,
Standalone off, IEM_POST_BUILD_INSTALL=NO so nothing is copied into system
folders) against Tonematic's own JUCE, and bundled in Plugins/.

Changes here (keep them when updating):
- CMakeLists.txt: IEM_JUCE_PATH (Tonematic's JUCE) used when set; BinauralDecoder
  left out of PLUGINS_TO_BUILD (it needs FFTW).
