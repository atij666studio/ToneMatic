# Tracktion Engine patches

Fixes Tonematic needs in Tracktion Engine. `third_party/tracktion_engine` stays
a plain submodule of upstream; CMake applies every `*.patch` here to its
working tree when configuring (skipping any that are already applied).

- `0001-channel-remapping-in-place-doubling.patch` -- `ChannelRemappingNode`
  accumulates into its output buffer, but the graph can hand it the input's
  own buffer, so a mono-to-stereo upmix added the signal onto itself. A mono
  clip with any clip plugin (which upmixes it for the plugin) played 6 dB
  hot. Only when the output buffer is the input's own buffer, the node now
  remaps from a copy of its input into a cleared output (clearing it in
  every case broke overlapping mono clips, which came out 3 dB hot).
- `0002-multi-mono.patch` -- a plugin with a mono main bus on a stereo track
  processed the left channel only (the graph narrowed it to one channel and
  passed the right around it). `ExternalPlugin` now creates a second instance
  for plugins whose scanned description is one in / one out, keeps its
  parameters in step every block (and its whole state on each initialise),
  and processes left through the first and right through the second;
  `createNodeForPlugin` gives such a plugin both channels.
- `0003-no-stall-adding-playback-context.patch` -- `DeviceManager::addContext`
  waited for the audio callback with up to 200 x `Thread::sleep (1)`. On
  Windows each sleep lasts ~15 ms, so it could freeze the UI for ~3 s, and
  it always did when no device was running yet (Tonematic opens the audio
  device after the window, so opening a session at launch took 3.9 s). It
  now skips the wait when no device is playing and gives up after 200 ms
  of real time.
- `0004-plugin-crash-guard.patch` -- a plugin that crashed while processing
  (an access violation inside its code) took the whole app down with it.
  On Windows, `PluginNode` now calls each plugin through a structured-
  exception guard: a crash marks the plugin `hasCrashed`, its output is
  silenced and it's skipped from then on, and `Plugin::crashHandler()` is
  called on the message thread (Tonematic switches it off and tells the user).
- `0005-chorus-phaser-parameters.patch` -- Tracktion's Chorus and Phaser kept
  their settings only as plain state values, so their windows showed no
  controls and they couldn't be automated. Each value is now also an
  `AutomatableParameter` (Chorus: depth, speed, width, mix; Phaser: depth,
  rate, feedback), attached to the same state, so old sessions load as before.
- `0006-app-control-surfaces.patch` -- `ExternalControllerManager` only
  creates its own control-surface types (`addNewController` is private), so an
  app can't add a driver of its own. A public `addControlSurface` adds one
  (and gives it the current edit and selection manager); its settings --
  enabled, MIDI ports -- are kept like the built-in ones'. Tonematic adds its
  HUI driver (`src/HuiControlSurface.h`) this way.
- `0007-stack-outputs-send-to-parent.patch` -- (1) A submix folder had no
  output of its own: `FolderTrack::getOutput()` was its first sub-track's
  output, so a stack's routing changed whenever its first track was moved
  out or reordered. `getOrCreateOwnOutput()` gives it one (set up quietly as
  a copy of where it played, so undoing the first change can't leave it
  silent); it's kept in the folder's own `OUTPUTDEVICES`, restored on load,
  and its destination track re-resolved after loading and flushed on save
  like audio tracks' (destinations are stored by track number). Sessions
  that never set one behave as before. (2) "Send to parent" off (Reaper):
  `Track::setExcludedFromParentSubmix` -- the track (or a nested folder)
  stays inside a submix folder but isn't summed into it; `isPartOfSubmix()`
  is false for it, so the graph builds it like a top-level track on its own
  output, and the submix skips it.
- `0008-retrospective-audio-without-project.patch` -- Retrospective record
  ("capture what you just played") on an audio input asserted and gave up
  when the Edit wasn't part of a Tracktion `Project` -- always the case for
  Tonematic's sessions. Without a project the recorded file goes into the
  clip directly (`insertWaveClip` with the file), as live recording already
  does.
- `0009-compressor-meters.patch` -- The Compressor/Limiter kept its level
  and gain reduction private, so a panel couldn't show them. Three atomics,
  written at the end of each block (input and output peaks, the gain
  reduction), for the hardware panel's VU meter.
