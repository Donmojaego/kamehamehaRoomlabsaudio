#!/bin/zsh
# RealtimeSanitizer gate for the DSP engine (no plug-in framework): builds tests/RtsanTest.cpp twice with Homebrew LLVM
# clang (Apple clang rejects -fsanitize=realtime) — once as the real test, once with a deliberate malloc in the audio
# callback (positive control) — and fails unless the control aborts AND the real test is clean.
# Usage: tests/run_rtsan.sh [juce_dir]     (default: KMH_JUCE_DIR from build/CMakeCache.txt)
set -u
ROOT=${0:A:h:h}
JUCE=${1:-${KMH_JUCE_DIR:-$(sed -n "s/^KMH_JUCE_DIR:[A-Z]*=//p" "$ROOT/build/CMakeCache.txt" 2>/dev/null)}}
CXX=${RTSAN_CXX:-/opt/homebrew/opt/llvm/bin/clang++}
OUT="$ROOT/build/rtsan"
[[ -d "$JUCE/modules" ]] || { echo "JUCE modules not found (pass the JUCE folder as first argument)"; exit 2; }
[[ -x "$CXX" ]] || { echo "Homebrew LLVM clang++ not found at $CXX (brew install llvm)"; exit 2; }
mkdir -p "$OUT"
COMMON=(-std=c++20 -O1 -DNDEBUG -fsanitize=realtime -w
        -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_STANDALONE_APPLICATION=1 -DJUCE_USE_CURL=0 -DJUCE_USE_FLAC=0 -DJUCE_USE_OGGVORBIS=0 -DJUCE_USE_MP3AUDIOFORMAT=0
        -I"$JUCE/modules" -I"$ROOT/source"
        "$ROOT/tests/RtsanTest.cpp" "$ROOT/source/engine/Engine.cpp" "$ROOT/source/engine/Voice.cpp"
        "$ROOT/source/engine/Preset.cpp" "$ROOT/source/engine/FxChain.cpp" "$ROOT/source/engine/Hybrid.cpp" "$ROOT/source/engine/SampleClean.cpp"
        "$JUCE/modules/juce_core/juce_core.mm" "$JUCE/modules/juce_audio_basics/juce_audio_basics.mm"
        "$JUCE/modules/juce_dsp/juce_dsp.mm" "$JUCE/modules/juce_audio_formats/juce_audio_formats.mm"
        "$JUCE/modules/juce_core/juce_core_CompilationTime.cpp"
        -framework Foundation -framework Cocoa -framework IOKit -framework Accelerate -framework Security
        -framework CoreAudio -framework CoreMIDI -framework AudioToolbox -framework CoreMedia -framework AVFoundation)
"$CXX" "${COMMON[@]}" -o "$OUT/RtsanTest" || { echo "RTSan build failed"; exit 2; }
"$CXX" "${COMMON[@]}" -DKMH_RTSAN_POSITIVE_CONTROL -o "$OUT/RtsanPositive" || { echo "RTSan control build failed"; exit 2; }
"$OUT/RtsanPositive" > "$OUT/positive.log" 2>&1; POS=$?
"$OUT/RtsanTest" > "$OUT/test.log" 2>&1; RES=$?
echo "positive control exit: $POS (must be non-zero: RTSan must stop on the deliberate malloc)"
grep -m1 "Intercepted call" "$OUT/positive.log"
echo "engine test exit: $RES"; tail -1 "$OUT/test.log"
[[ $POS -ne 0 && $RES -eq 0 ]] && grep -q "Intercepted call" "$OUT/positive.log" && { echo "RTSAN GATE: PASS"; exit 0; }
echo "RTSAN GATE: FAIL"; grep -m3 -A12 "Intercepted call" "$OUT/test.log"; exit 1
