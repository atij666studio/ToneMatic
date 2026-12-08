# x42 plugins in Tonematic

LV2 plugins by Robin Gareus (https://x42-plugins.com), GPL-2+:

| Folder    | Plugin                        | Source                               |
|-----------|-------------------------------|--------------------------------------|
| darc.lv2  | x42-comp, dynamic compressor  | https://github.com/x42/darc.lv2 v0.7.4 (8d69a2f) |
| dpl.lv2   | x42-dpl, digital peak limiter | https://github.com/x42/dpl.lv2 v0.7.3 (8bcd25d)  |
| fil4.lv2  | x42-eq, parametric equalizer  | https://github.com/x42/fil4.lv2 v0.8.13 (885edf4) |

Each has mono and stereo variants. Kept: COPYING, README.md, src/ and lv2ttl/.
Left out: the robtk GUI toolkit submodule, gui/, img/, modgui/, the
Makefiles and the JACK apps.

## How they're built

Not with their Makefiles (GCC/MinGW): `X42Plugins.cmake` compiles the DSP
sources with MSVC into an LV2 bundle (`<name>.lv2/<name>.dll`) and writes the
`manifest.ttl` and `<name>.ttl` the Makefiles would, with the same
substitutions as their `sed` lines for a build without a GUI:

- no `@UITTL@` / GUI manifest (Tonematic shows its own controls),
- no inline display (`DISPLAY_INTERFACE` needs cairo/pango),
- no license signature, no MOD labels,
- `lv2:minorVersion` from the release tag (major*65536 + minor*256 +
  micro*2), `lv2:microVersion 0`, as git2lv2.mk does for tagged releases.

fil4 and dpl are compiled as C++ (their Makefiles use $(CXX) too); darc as C.
The LV2 headers are the ones JUCE ships (LV2_SDK).

## Changes to the sources

None.
