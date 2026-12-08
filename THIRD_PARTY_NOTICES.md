# Third-party notices

ToneMatic is free software under the GNU Affero General Public License v3
(`LICENSE`). It is built on, and ships, the open-source projects below; each
one's own licence file is in its folder under `third_party/` (and is
installed with ToneMatic). Their copyrights belong to their authors.

## Built with

| Project | Used for | Licence | Where |
|---|---|---|---|
| [JUCE](https://juce.com) | Application framework, audio I/O, plugin formats | AGPLv3 | `third_party/tracktion_engine/modules/juce` |
| [Tracktion Engine](https://github.com/Tracktion/tracktion_engine) | Audio engine (ToneMatic's fixes: `patches/tracktion_engine`) | GPLv3 or later | `third_party/tracktion_engine` |
| [Ableton Link](https://github.com/Ableton/link) | Tempo sync with other apps and devices | GPLv2 or later | `third_party/link` |
| [ARA SDK](https://github.com/Celemony/ARA_SDK) | Audio Random Access plugin support | Apache 2.0 | `third_party/ARA_SDK` |
| [CLAP](https://github.com/free-audio/clap) | CLAP plugin hosting | MIT | `third_party/clap` |
| [DPF](https://github.com/DISTRHO/DPF) | Framework for the bundled DPF plugins | ISC | `third_party/dpf` |
| [Lua](https://www.lua.org) | Scripting and Script FX | MIT | `third_party/lua` |
| [ONNX Runtime](https://onnxruntime.ai) | Stem splitting (downloaded at configure time) | MIT | `third_party/onnxruntime` |
| [ptformat](https://github.com/zamaudio/ptformat) | Reading Pro Tools sessions | LGPLv2.1 or later | `third_party/ptformat` |
| [TinySoundFont](https://github.com/schellingb/TinySoundFont) | SoundFont playback | MIT | `third_party/tinysoundfont` |
| [whisper.cpp](https://github.com/ggml-org/whisper.cpp) | Speech to text | MIT | `third_party/whisper.cpp` |
| [GeneralUser GS](https://www.schristiancollins.com/generaluser.php) | General MIDI sounds (downloaded at configure time) | GeneralUser GS licence | `third_party/generaluser-gs` |
| [SoundCraft](https://github.com/storytold/soundcraft) | Colours and clip drawing of the SoundCraft theme (no code) | MIT or Apache 2.0 | `third_party/soundcraft` |

## Bundled plugins

| Project | What | Licence | Where |
|---|---|---|---|
| [Airwindows](https://www.airwindows.com) (via [Airwindows Consolidated](https://github.com/baconpaul/airwin2rack)) | Every Airwindows effect, built in | MIT | `third_party/airwindows` |
| [BYOD](https://github.com/Chowdhury-DSP/BYOD) | Build-your-own distortion | GPLv3 | `third_party/byod` |
| [ChowTape](https://github.com/jatinchowdhury18/AnalogTapeModel) | Tape emulation | GPLv3 | `third_party/chowtape` |
| [Dexed](https://github.com/asb2m10/dexed) | DX7-style FM synth | GPLv3 | `third_party/dexed` |
| [Dragonfly Reverb](https://github.com/michaelwillis/dragonfly-reverb) | Hall, room, plate and early-reflection reverbs | GPLv3 | `third_party/dragonfly-reverb` |
| [IEM Plug-in Suite](https://plugins.iem.at) | Spatial audio and utility plugins | GPLv3 | `third_party/iem` |
| [LSP Plugins](https://lsp-plug.in) | Linux Studio Plugins | LGPLv3 | `third_party/lsp` |
| [Surge XT](https://surge-synthesizer.github.io) | Synth and effects | GPLv3 | `third_party/surge` |
| [x42 plugins](https://x42-plugins.com) | Compressor, limiter and EQ | GPLv2 or later | `third_party/x42` |
| [ZAM Plugins](https://github.com/zamaudio/zam-plugins) | Compressors, EQs, gates, delays and saturation | GPLv2 or later | `third_party/zam-plugins` |

Test data: `tools/ddp-reference` holds reference DDP files from the
[ddp-reverse-eng](https://github.com/ddp-reverse-eng/ddp-reverse-eng) project (MIT).
