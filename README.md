# ToneMatic

A free, open-source DAW for Windows, with early macOS and Linux builds, by ATIJ 666 STUDIO: recording, editing,
MIDI, mixing and mastering, light and quick, with a classic studio workflow.
It brings together what Pro Tools, Logic and Reaper each do best: Pro Tools'
editing, Logic's instruments and players, Reaper's flexibility.

**Download:** the Windows installer is on the
[Releases page](https://github.com/atij666studio/ToneMatic/releases/latest),
with the User Guide and the complete source code.

**macOS and Linux (early builds):** the same page has
`Tonematic-<version>-macOS-arm64.zip` (Apple Silicon) and
`Tonematic-<version>-Linux-x64.tar.gz`. The bundled plugins, Safe Mode,
video and the speaking voices are Windows-only for now; VST3 and CLAP
plugins you have installed work. The Mac app isn't notarized: unzip it,
move it to Applications, then right-click it and choose Open (or allow it
in System Settings > Privacy & Security). On Linux, unpack it and run
`ToneMatic/Tonematic`; it needs ALSA or JACK, curl, FreeType and X11.

## Why ToneMatic exists

Most of my apps exist because I wanted something that suits the way I work,
so I built it. ToneMatic is one of them: a DAW made for my own needs first,
for recording, editing, mixing and mastering the way I like to. Everything in
it was built for me, but here it is, and I'm sharing it, free and open
source. If it suits you too, enjoy it.

— ATIJ 666 STUDIO

## What it does

- **Record and edit**: multitrack recording, loop and punch recording, take
  folders with swipe comping, Shuffle / Slip / Spot / Grid modes and the
  Smart Tool, clip gain, fades, elastic audio and warp markers, strip
  silence, tab to transient
- **MIDI**: piano roll, step input, score view, chord track, groove and
  quantize, MPE and note expression, MIDI file export
- **Session players**: a Drummer that follows your song, bass, keyboard and
  synth players that play the Chord track, and built-in instruments
- **Mix**: console-style channel strips with EQ and compressor, inserts,
  sends, Track Stacks, VCA faders, groups, sidechains, automation, cue mixes
- **Master**: a Mastering Assistant, loudness targets, reference A/B,
  album assembly, DDP export, Dolby Atmos (ADM BWF) and binaural export
- **Hundreds of effects**: every Airwindows effect built in, plus Surge XT,
  LSP, Chowdhury DSP, Dexed, Dragonfly, IEM, x42 and ZAM; hosts VST3 and
  CLAP plugins
- **Repair and tools**: de-click and de-clip, noise reduction, stem
  splitting, speech to text, pitch editing and correction
- **Open other DAWs' projects**: Pro Tools, Logic, Reaper, Ableton Live,
  Cubase, Studio One, FL Studio, energyXT and DAWproject
- **Make it yours**: themes and a Theme Editor, key shortcuts, custom
  actions, Lua scripts and Script FX, English / Español / Bahasa Indonesia,
  screen-reader support

The [User Guide](docs/UserGuide.html) covers all of it.

## Building

ToneMatic is developed on Windows. You need:

- Visual Studio 2022 with the "Desktop development with C++" workload
- CMake 3.22 or later, and Git
- Optional: [MSYS2](https://www.msys2.org) with its MinGW gcc and make, for
  the LSP plugins (skipped without it), and
  [Inno Setup 6](https://jrsoftware.org/isinfo.php), for the installer

```text
git -c url."https://github.com/".insteadOf=git@github.com: clone --recurse-submodules https://github.com/atij666studio/ToneMatic.git
cd ToneMatic
cmake --preset windows
cmake --build --preset windows-release
```

(The `-c` lets the JUCE submodule inside Tracktion Engine, which is named by
its SSH address, clone over HTTPS.) The first configure downloads the General MIDI sounds and ONNX Runtime, and
applies ToneMatic's fixes to Tracktion Engine (`patches/tracktion_engine`).
The app is `build-win/Tonematic_artefacts/Release/Tonematic.exe`.

To package it (a portable folder and zip, and the installer when Inno Setup
is there), build the installer's own parts too, then:

```text
cmake --build build-win --config Release --target TonematicSetup TonematicPluginHost
powershell -ExecutionPolicy Bypass -File tools\package-windows.ps1
```

**macOS and Linux:** Xcode's command-line tools (macOS) or GCC and the
development packages listed in `.github/workflows/macos-linux.yml` (Linux),
CMake, then:

```text
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target Tonematic --parallel 4
```

**On GitHub:** every push is built and packaged by GitHub Actions
for Windows, macOS and Linux (`.github/workflows/`; the builds are on each
run's page). Pushing a version tag that matches `src/Main.cpp`, with the
release notes as its message (`git tag -a v0.1.1 -m "..."`), publishes that
release with all three.

**Tests:** `bash tools/regress.sh` (Git Bash) runs ToneMatic's own tests
against a demo session; `bash tools/regress.sh <test> ...` runs some of them.

## How it's built

ToneMatic's own code is in `src/`; the audio engine underneath is
[Tracktion Engine](https://github.com/Tracktion/tracktion_engine), on
[JUCE](https://juce.com). See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Licence

ToneMatic is free software: you can redistribute it and/or modify it under
the terms of the GNU Affero General Public License, version 3 or (at your
option) any later version. See [LICENSE](LICENSE). The projects it's built
on and ships, and their licences, are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Copyright © 2026 ATIJ 666 STUDIO.
