#!/bin/sh
# Builds the LSP plugins' VST3 bundle for Tonematic (run by BundledPlugins.cmake
# in MSYS2's MINGW64 shell -- LSP builds only with GCC and GNU make).
#
#   lsp-build.sh <LSP source dir> <output dir>
#
# GNU make can't cope with spaces in paths, and this project's path has them,
# so the source is mirrored into a work folder under MSYS2's /tmp and built
# there; the finished lsp-plugins.vst3 is copied to <output dir>, with LSP's
# 3D rendering library (Room Builder etc.) inside it next to the plugin binary,
# where LSP looks for it.
set -e

SRC=$(cygpath -u "$1")
OUT=$(cygpath -u "$2")
WORK=/tmp/tonematic-lsp

export PATH=/mingw64/bin:$PATH

mkdir -p "$WORK"
cp -ru "$SRC/." "$WORK/"
cd "$WORK"

[ -f .config.mk ] || make config FEATURES="vst3 ui"
make -j"$(nproc)"
rm -rf INSTALL
make install > /dev/null

rm -rf "$OUT/lsp-plugins.vst3"
mkdir -p "$OUT"
cp -r INSTALL/lib/vst3/lsp-plugins.vst3 "$OUT/"
cp INSTALL/lib/lsp-r3d-wgl-lib-*.dll "$OUT/lsp-plugins.vst3/Contents/x86_64-win/"
echo "LSP: $OUT/lsp-plugins.vst3"
