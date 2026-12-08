#!/usr/bin/env bash
# Runs Tonematic's --batch self-tests, each on a fresh copy of a generated test
# session, and prints one line per test (exit code, seconds, start of its report).
#
#   tools/regress.sh [test ...]          (no names: all of them)
#
# Work files go to $TONEMATIC_TEST_DIR (default: a "tonematic-tests" folder in
# the temp directory). The app's Settings.xml is backed up and restored.
REPO="$(cd "$(dirname "$0")/.." && pwd)"
EXE="$REPO/build-win/Tonematic_artefacts/Release/Tonematic.exe"
WORK="${TONEMATIC_TEST_DIR:-${TEMP:-/tmp}/tonematic-tests}"
export TONEMATIC_NO_RECENT=1
# --batch clap: the test CLAP instrument the build makes.
[ -f "$REPO/build-win/Release/TonematicClapTestSynth.clap" ] && export TONEMATIC_CLAP_TEST_FILE="$(cygpath -w "$REPO/build-win/Release/TonematicClapTestSynth.clap" 2>/dev/null || echo "$REPO/build-win/Release/TonematicClapTestSynth.clap")"

mkdir -p "$WORK"
[ -f "$WORK/demo/Test.tracktionedit" ] || timeout 60 "$EXE" --make-test-session "$WORK/demo" > /dev/null 2>&1
OUT="$WORK/regress"
# --batch aaf: an AAF from pyaaf2 to import, and pyaaf2 reading the one Tonematic writes (when pyaaf2 is there:
# pip install pyaaf2, or PYAAF2_PATH at its package folder).
if python -c "import sys, os; sys.path.insert(0, os.environ.get('PYAAF2_PATH', '')); import aaf2" 2>/dev/null; then
    python "$REPO/tools/aaf/make_import_test.py" "$WORK/aaf-import.aaf" "$WORK/aaf-import" > /dev/null 2>&1 && export TONEMATIC_AAF_IMPORT="$(cygpath -w "$WORK/aaf-import.aaf" 2>/dev/null || echo "$WORK/aaf-import.aaf")"
    AAF_CHECK=1
fi
export TONEMATIC_DDP_REFERENCE="$(cygpath -w "$REPO/tools/ddp-reference" 2>/dev/null || echo "$REPO/tools/ddp-reference")"
# --batch speech: words spoken by Windows' own voice (System.Speech).
if [ ! -f "$WORK/speech.wav" ]; then
    powershell -NoProfile -Command "Add-Type -AssemblyName System.Speech; \$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; \$s.Rate = -1; \$s.SetOutputToWaveFile('$(cygpath -w "$WORK/speech.wav" 2>/dev/null || echo "$WORK/speech.wav")'); \$s.Speak('Hello and welcome to Tonematic. This is a test of speech to text. The quick brown fox jumps over the lazy dog.'); \$s.Dispose()" > /dev/null 2>&1
fi
export TONEMATIC_SPEECH_FILE="$(cygpath -w "$WORK/speech.wav" 2>/dev/null || echo "$WORK/speech.wav")"
rm -rf "$OUT"; mkdir -p "$OUT"
cp "$APPDATA/Tonematic/Settings.xml" "$WORK/settings.bak"

TESTS="${*:-playlists relink save-copy-in pan-law live-loops console smart-tempo groove slice drum-replace gainline solo-safe event-list export-regions midi-out cc-lane step-input midi-look latency dither remote spatial-panner atmos mix-snapshots prefader clip-groups loop-sync pitch-timing control-surfaces hui stacks stack-routing clap video-export mpe routing-matrix pie-menu track-align monitor clean-up arranger cue-mix midi-sync noise-reduction align batch1 clip-process batch2 batch3 analysis speech osc batch-convert sync-in dawproject import-formats inspector overview mix-strips stereo-pan master-tools plugin-header plugin-browser recording-options album link master-print generators assistant vocal-synth ambisonics ddp aaf analyzer plugin-chain realtime-props new-tracks track-types session-players import-session-data subprojects stem-model drum-samples interface-editor drummer scripts script-fx score spectral stems-clip stems6 mastering-live master-chain themes midi-export audio-repair update-check languages}"

for t in $TESTS; do
    rm -rf "$OUT/s_$t"; cp -r "$WORK/demo" "$OUT/s_$t"
    start=$(date +%s)
    timeout ${TONEMATIC_TEST_TIMEOUT:-300} "$EXE" --batch "$t" "$OUT/s_$t/Test.tracktionedit" "$OUT/$t.txt" > /dev/null 2>&1
    code=$?
    secs=$(( $(date +%s) - start ))
    first=$(head -c 160 "$OUT/$t.txt.log" 2>/dev/null | tr '\r\n' '  ')
    printf "%-18s exit %-3s %3ss  %s\n" "$t" "$code" "$secs" "$first"
    if [ "$t" = aaf ] && [ -n "$AAF_CHECK" ]; then
        python "$REPO/tools/aaf/check.py" "$OUT/aaf/Test.aaf" >> "$OUT/$t.txt.log" 2>&1
    fi
done

cp "$WORK/settings.bak" "$APPDATA/Tonematic/Settings.xml"
