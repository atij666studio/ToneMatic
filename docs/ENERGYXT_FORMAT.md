# energyXT project format (.xt) -- notes

Reverse-engineered from the user's own album sessions (energyXT 2.x,
"Horde hater.xt", 2009), because no documentation exists. Implemented in
`src/import/EnergyXTImport.cpp`. Everything is little-endian.

## Container

```
u32 3, "XTF"                       magic
then a list of chunks, to the end of the file:
    u32 nameLength, name (ASCII)   e.g. "bpm", "samples2", "comp2"
    u32 dataLength, data
```

A chunk's data is often itself a chunk list. A run of chunks always covers
its buffer exactly, which is how the parser tells nested lists from raw
data.

## Top level (in file order)

| chunk | contents |
|---|---|
| `bpm` | f32 tempo (130.0) |
| `loop` | i32 |
| `audiodir` | u32 length + name of the recordings folder, relative to the .xt ("Horde hater_audio") |
| `samples2` | u32 count, then per sample: u32 length, path (NUL-terminated within length -- the *original* absolute path, e.g. `D:\Program Files\energyXT\projects\...\rec5.wav`), f32 sample rate, 5 bytes (bits?, channels, flags) |
| `samples` | older copy of the same list |
| `page` x3, `pagei` | UI pages: Modular / Sequencer / Mixer |
| `comp2` (repeated) | a component of the modular graph, each followed by `comped`, `hideChs`, and its I/O (`min`, `mout`, `ain`, `aout`) and mixer chunks (`strip2`, `eq`, `eq2`, `sends`) |

## Components (`comp2`)

```
11 bytes header (type/flags, size?), u32 nameLength, name,
then ~16 bytes, then the component's own chunk list
```

Seen: `energy`, `MIDI In`, `MIDI Out`, `Audio In`, `Audio Out`,
`Sequencer`, and plugin instances (`ezdrummer` x7, with `filename`,
`chunkpath`, `chunk2`, `chunk` = the VST state, `mch`, `prog`, `macro`).

## Sequencer

Chunk list, in this order:

1. `options`, `sync`, `mxv`, `snap`
2. per track: `track`, `trackCol`, `trackInSens`, `tracked`, `trackGroove`,
   `sub`, `subex`, `arp`, `arped`. `track` = 8 bytes, u32 nameLength, name, ...
3. the **pattern pool**: `part` + `partCol` + `mevents`, repeated
4. `progi`, `prog`
5. per track, in track order: `ptrack` (1 byte) then that track's parts
6. `amarker`, `editored`, `edopt`

Positions are ticks, **960 per beat**.

### `part` (27 bytes)

| bytes | meaning |
|---|---|
| 0 | 02 |
| 1 | 01 = MIDI, 02 = audio |
| 2 | 00 = own events, 01 = linked / audio |
| 3-6 | linked MIDI: pool pattern index; otherwise ff ff ff ff |
| 7-10 | i32 start (ticks) |
| 11-14 | i32 offset (ticks; content shift, e.g. -1920) |
| 15-18 | i32 length (ticks) |
| 19.. | flags; audio parts then carry u32 length + the part's name ("rec.wav") |

### `mevents` (MIDI)

u32 count, then 13-byte events: i32 delta ticks (from the previous event),
1 byte, status, data1, data2, 1 byte, i32 duration ticks. Notes are 0x9n
with a duration (no separate note-offs). A note sits at
`(cumulative ticks + part offset)` within the part.

### `aevents` (audio)

u32 count, then 51-byte events:

| bytes | meaning |
|---|---|
| 0-3 | i32 time (ticks, within the part) |
| 4 | 1 byte |
| 5-8 | i32 index into `samples2` |
| 9-12 | f32 gain (1.0) |
| 13-18 | 6 bytes (unknown, zero) |
| 19-22 | i32 source start (samples) |
| 23-26 | i32 source end (samples) -- end - start = the played length |
| 27-30 | i32 960 |
| 31.. | zero |

`aevents2` is a longer (84-byte) variant of the same; `achs` = channel count.

## Not decoded yet

- Mixer levels/pans (`strip2`: the first f32 looks like the fader) and which
  track feeds which mixer channel through the modular graph.
- Time signature (assumed 4/4), markers (`amarker`), automation.
- Plugin states could be handed to the same plugin if installed (the VST2
  chunk is in `chunk`).
