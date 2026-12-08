# LSP (Linux Studio Plugins) in Tonematic

LSP Plugins 1.2.35 by Vladimir Sadovnikov and contributors, LGPL-3
(COPYING.LESSER), from https://github.com/lsp-plugins/lsp-plugins, with the 63
modules its `make fetch` downloads (modules/, each at the version that
release pins). 198 plugins (190 effects, 8 instruments) in one VST3 bundle.

Left out: the git folders, each module's `test/` and `res/doc/` folders
(documentation screenshots and tests), the top-level res/doc, .github and IDE
project files. The `.gitignore` files were removed (one of them ignored the
whole modules/ folder, another a module's entire contents).

## How it's built

LSP builds only with GCC and GNU make, so on Windows it needs MSYS2 with its
MinGW-w64 compiler and make (`pacman -S mingw-w64-x86_64-gcc make`). PHP is
only used to build LSP's documentation, which isn't built.
`third_party/BundledPlugins.cmake` runs `third_party/lsp-build.sh` in MSYS2's
MINGW64 shell (default location C:/msys64, cache variable
TONEMATIC_MSYS2_DIR); without MSYS2, LSP is skipped and everything else builds.

GNU make can't handle spaces in paths, so the script mirrors this folder into
MSYS2's /tmp/tonematic-lsp, runs `make config FEATURES="vst3 ui"`, `make` and
`make install` there, and copies lsp-plugins.vst3 to build-win/ext/LSP with the
3D rendering library (lsp-r3d-wgl-lib, used by Room Builder etc.) placed next
to the plugin binary, where LSP looks for it.

## Change

- make/tools.mk, Windows: `-static` added to the shared-library link flags,
  so the plugin doesn't need MinGW's libwinpthread-1.dll at run time (it then
  depends on Windows system DLLs only).

## Note

LSP shows its own "Update notification" (a donation request) the first time
a plugin window opens after each LSP version change.
