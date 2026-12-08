# Architecture

## Built on Tracktion Engine

Building a DAW's audio engine from nothing means solving, correctly, in
real time, with no audible glitches: cross-platform low-latency audio I/O
(ASIO/WASAPI/CoreAudio), a multitrack timeline and mixer graph,
sample-accurate automation, plugin hosting with delay compensation, disk
streaming for long recordings, tempo and time-signature maps, undo/redo
across all of that, and a session file format.

[Tracktion Engine](https://github.com/Tracktion/tracktion_engine) is an
open-source C++ library (not a finished application), built on
[JUCE](https://juce.com/) by the team that makes Tracktion Waveform. It
already solves all of the above, as an engine an app is built on, the way
a game is built on a game engine. So ToneMatic's own code is the part that
makes it a DAW: every window, the editing, mixing and mastering workflow,
the importers for other DAWs' projects, the instruments and effects of its
own, and the tools around them. Ardour was considered and rejected as a
foundation because it's a finished application with its own interface.

ToneMatic's few fixes to Tracktion Engine are kept as patches
(`patches/tracktion_engine`, each one explained in its README); CMake
applies them to the submodule when it configures.

## Licensing

JUCE is AGPLv3 (or commercial) and Tracktion Engine GPLv3 (or commercial),
so ToneMatic is AGPLv3: see `LICENSE`, and `THIRD_PARTY_NOTICES.md` for every
bundled component and its licence.

## Layers

```text
┌─────────────────────────────────────────────┐
│  ToneMatic: the Edit, Mix and Master        │   <- src/ (this project)
│  windows, editors, dialogs, importers,      │
│  built-in instruments and effects (src/dsp  │
│  holds their engine-free DSP)               │
├─────────────────────────────────────────────┤
│  Tracktion Engine -- multitrack timeline,   │   <- third_party/tracktion_engine
│  mixer graph, automation, plugin hosting,   │      (a submodule, patched)
│  disk streaming, undo, session format       │
├─────────────────────────────────────────────┤
│  JUCE -- cross-platform audio I/O, GUI      │   <- inside Tracktion Engine
│  toolkit, VST3/AU plugin format support     │
└─────────────────────────────────────────────┘
```

Bundled third-party plugins (Airwindows, Surge XT, LSP, Chowdhury DSP,
Dexed, Dragonfly, IEM, x42, ZAM) are built from `third_party/` and either
compiled into ToneMatic (Airwindows) or installed beside it.

## Tests

`tools/regress.sh` runs ToneMatic's own tests: each one opens a copy of a
demo session in a headless ToneMatic (`--batch <test>`), does something and
checks the result. The tests live in `MainComponent::batchProcessSession`.

## Platforms

ToneMatic is developed and tested on Windows (MSVC 2022). GitHub Actions
also builds it for macOS (Apple Silicon, Clang) and Linux (x64, GCC) and
checks that it starts (`.github/workflows/macos-linux.yml`). Those builds
leave out what's still Windows-only: the bundled plugins
(`cmake/BundledPlugins.cmake`), Safe Mode's out-of-process plugin host
(`src/sandbox`), Media Foundation video and the SAPI voices
(`src/SapiVoice.cpp` has a stub). What differs by system -- where tools and
folders are -- goes through `src/PlatformPaths.h`.
