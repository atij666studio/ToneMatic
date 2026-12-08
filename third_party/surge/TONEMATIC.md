# Surge XT in Tonematic

Surge XT by the Surge Synth Team, GPL-3, from
https://github.com/surge-synthesizer/surge at 348cfb3d0, with its submodules at
the commits it pins (libs/sst/*, libs/luajitlib/LuaJIT, simde, fmt, zstd,
PEGTL, pffft, r8brain-free-src, tuning-library, eurorack, oddsound-mts,
melatonin_inspector).

Left out:
- libs/JUCE -- Tonematic's own JUCE 8 is used (SURGE_JUCE_PATH)
- libs/clap-juce-extensions (CLAP off), libs/pybind11 and src/surge-python
  (no Python bindings), .github
- resources/test-data
- resources/data/patches_3rdparty and wavetables_3rdparty (~400 MB of
  third-party patches and wavetables; the factory sets are kept)
- prebuilt binaries Surge's build doesn't use: r8brain-free-src/DLL and
  bench, oddsound-mts/MTS-ESP/libMTS

Built by `third_party/BundledPlugins.cmake` as VST3s only (Surge XT and Surge
XT Effects). The factory data in resources/data is copied next to them as
`SurgeXTData`, which Surge finds by itself (its portable layout).

## Changes

- src/common/CMakeLists.txt: `_WIN32_WINNT=0x0A00` (was 0x0602) -- JUCE 8
  uses Windows 10's GetDpiForWindow.
- libs/luajitlib/CMakeLists.txt: build-msvc-luajit.bat is run as
  `cmd /d /c call .\build-msvc-luajit.bat` -- a quoted .bat path with spaces
  in it loses its quotes in cmd, and a bare script name isn't found when
  NoDefaultCurrentDirectoryInExePath is set.
- libs/luajitlib/build-msvc-luajit.bat: clears
  NoDefaultCurrentDirectoryInExePath (the LuaJIT build runs tools from the
  current folder) and calls `.\msvcbuild.bat`.
