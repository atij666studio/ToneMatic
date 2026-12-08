# ptformat in Tonematic

libptformat (LGPL-2.1-or-later, Damien Zammit and Robin Gareus) reads Pro Tools
sessions (.ptx / .ptf / .pts): audio files, regions, tracks and their region
placements, MIDI regions. Tonematic compiles `ptformat.cc` into the app and uses
it from `src/import/ProToolsImport.cpp`.

Vendored from https://github.com/zamaudio/ptformat at af15ee90825f59b84b9977591862cce96bb1d781,
with one change -- two MIDI chunk indexes read from the file are bounds-checked (ptformat.cc, "Tonematic:" comments) so a damaged session can't read past the list. Removed from the copy: the git metadata, sample sessions (`tests`,
`bins`), and the extra command-line tools. `ptftool.cc` (the dump tool) is kept
for diagnosing sessions; it isn't built into Tonematic.
