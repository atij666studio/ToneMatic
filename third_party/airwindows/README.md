# Airwindows (vendored)

Every Airwindows effect by Chris Johnson (https://www.airwindows.com,
MIT licence), as adapted for open-source hosts by the Airwindows
Consolidated project (https://github.com/baconpaul/airwin2rack, MIT
licence, see LICENSE.md) -- that adaptation removes the dependency on
Steinberg's VST2 SDK and adds a registry of names, categories, one-line
descriptions and parameter counts.

Taken from airwin2rack commit b6eef0af60cd32641b09837096e41bbcdb030341:

- `src/autogen_airwin/` -- the effects themselves (unchanged)
- `src/airwin_consolidated_base.*`, `src/ModuleAdd.h` -- the host-neutral
  base class and the generated registrations (unchanged)
- `src/AirwinRegistry.h` -- one change: upstream skips the newest effects
  that don't have a description yet; Tonematic keeps all of them
- `src/AirwinRegistry.cpp` -- trimmed for Tonematic (no cmrc resource
  library; documentation is read from `docs/` at runtime instead)
- `docs/` -- each effect's full description from airwindows.com

Tonematic wraps these as a built-in plugin type in `src/AirwindowsPlugin.*`.

To update: copy the same files from a newer airwin2rack checkout.
