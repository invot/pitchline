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
juce_license=""
for candidate in "${PITCHLINE_JUCE_DIR:-}" "$root/.tools/JUCE-8.0.6" "$root/../SightLine/.tools/JUCE-8.0.6"; do
    if [[ -n "$candidate" && -f "$candidate/LICENSE.md" ]]; then
        juce_license="$candidate/LICENSE.md"
        break
    fi
done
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
        cmake --build "$build" --parallel "$jobs" --target Pitchline_VST3 Pitchline_AU Pitchline_Standalone PitchlineTests PitchlineSmoke
        ctest --test-dir "$build" --output-on-failure
        artifacts="$build/Pitchline_artefacts/Release"
        vst3="$artifacts/VST3/pitchline.vst3"
        au="$artifacts/AU/pitchline.component"
        standalone="$artifacts/Standalone/pitchline.app"
        printf 'VST3 %s\nAU %s\nStandalone %s\n' "$vst3" "$au" "$standalone"

        components="$HOME/Library/Audio/Plug-Ins/Components"
        mkdir -p "$components"
        rm -rf "$components/pitchline.component"
        ditto "$au" "$components/pitchline.component"
        printf 'AU installed %s\n' "$components/pitchline.component"

        version=$(sed -n 's/^project(Pitchline VERSION \([0-9][0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
        if [[ -z "$version" ]]; then
            printf '%s\n' 'Could not read the project version from CMakeLists.txt.' >&2
            exit 1
        fi
        stage="$root/dist/pitchline-$version-macos"
        archive="$stage-$(uname -m).zip"
        rm -rf "$stage" "$archive"
        mkdir -p "$stage/AU" "$stage/VST3" "$stage/Standalone" "$stage/licenses"
        ditto "$au" "$stage/AU/pitchline.component"
        ditto "$vst3" "$stage/VST3/pitchline.vst3"
        ditto "$standalone" "$stage/Standalone/pitchline.app"
        cp "$root"/third_party/*-LICENSE.txt "$stage/licenses/"
        if [[ -n "$juce_license" ]]; then
            cp "$juce_license" "$stage/licenses/JUCE-LICENSE.md"
        fi
        ditto -c -k --sequesterRsrc "$stage" "$archive"
        printf 'macOS ZIP %s\n' "$archive"
        ;;
esac
