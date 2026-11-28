#!/usr/bin/env bash
set -euo pipefail

target=${1:-all}
jobs=${2:-4}
if [[ $# -gt 2 || ! $jobs =~ ^[1-9][0-9]*$ ]]; then
    printf '%s\n' 'Usage: bash build-macos.sh [all|tests|smoke|configure] [jobs]' >&2
    exit 2
fi
if [[ $(uname -s) != Darwin ]]; then
    printf '%s\n' 'This build script requires macOS.' >&2
    exit 1
fi

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build="$root/build/macos"
options=()
case "$target" in
    tests) build="$build-dsp"; options+=(-DPITCHLINE_DSP_ONLY=ON) ;;
    all|smoke|configure) options+=(-DPITCHLINE_DSP_ONLY=OFF) ;;
    *) printf '%s\n' 'Usage: bash build-macos.sh [all|tests|smoke|configure] [jobs]' >&2; exit 2 ;;
esac
if [[ -n ${PITCHLINE_JUCE_DIR:-} ]]; then
    options+=("-DPITCHLINE_JUCE_DIR=$PITCHLINE_JUCE_DIR")
fi
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release "${options[@]}"

case "$target" in
    configure) ;;
    tests)
        cmake --build "$build" --parallel "$jobs" --target PitchlineTests
        ctest --test-dir "$build" --output-on-failure
        ;;
    smoke)
        cmake --build "$build" --parallel "$jobs" --target PitchlineSmoke
        "$build/PitchlineSmoke" --screenshots "$root/docs/screenshots"
        ;;
    all)
        cmake --build "$build" --parallel "$jobs" --target Pitchline_VST3 Pitchline_Standalone PitchlineTests PitchlineSmoke
        ctest --test-dir "$build" --output-on-failure
        printf 'VST3 %s\nStandalone %s\n' "$build/Pitchline_artefacts/Release/VST3/pitchline.vst3" \
            "$build/Pitchline_artefacts/Release/Standalone/pitchline.app"
        ;;
esac
