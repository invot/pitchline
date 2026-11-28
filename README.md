# pitchline

A pitch-shifting and vocal-tuning effect for Windows and macOS, available as a VST3 and a standalone app. **Shape** draws pitch changes over live audio. **Clip** detects and tunes an imported vocal or transposes a whole recording.

## Screenshots

![Shape view with a drawn lift curve, host sync and pitch controls](docs/screenshots/pitchline-shape.png)

![Clip view with detected and corrected vocal pitch traces, note regions and tuning controls](docs/screenshots/pitchline-clip.png)

![Polyphonic shift view displaying a clip waveform and a minus five semitone transposition](docs/screenshots/pitchline-polyphonic.png)

## Tune an audio clip

1. Open **Clip → Import audio** and choose a mono or stereo WAV, AIFF, FLAC, or Ogg Vorbis file up to three minutes and 16 million samples per channel. **Vocal tuning** draws the detected pitch in grey and the correction in white. Click the graph to move the playhead, then use **Play** to audition the result.
2. Choose **Chromatic**, **Major**, or **Minor**, and set the key for a major or minor scale. **Center** controls how closely each note approaches its target. **Variance** at 0% flattens pitch inside a note, 100% retains the original variation, and settings above 100% exaggerate it. **Edge rounding** eases corrections in and out at note boundaries. These controls, **Transpose**, and the scale and formant settings are available to VST3 host automation.
3. Drag a note up or down to change its target, left or right to move it, or drag either edge to stretch or shorten it. Notes stay inside the clip and between their neighbors. Set the playhead inside a note and use **Split at cursor** to edit either half. **Mute note** silences a selected region. Use the **View** menu and horizontal scroll to edit long clips.
4. Choose **Polyphonic shift** for chords or full mixes. **Transpose** shifts all pitches together, up to two octaves, at the clip’s current duration. Use **Export WAV** to write a new 24-bit file at the source sample rate.

Vocal tuning tracks one fundamental at a time. Polyphonic shift processes the whole recording together. The VST3 saves edit data and a link to the source file, so keep the original accessible to the host project. Within Clip, preview audio mixes into the latency-compensated host output and follows the plugin’s playhead. The corrected trace shows the requested correction.

## Shape live audio

Draw the bipolar pitch curve or load **Flat**, **Lift**, **Glide**, **Octave step**, or **Vibrato**. Curve depth, the range setting, base pitch, and fine tune combine within ±24 semitones. Host sync follows the transport and musical cycle length. Free runs in Hertz, and MIDI restart restarts the curve on note-on. **One shot** holds the final point in free-running and retriggered modes.

**Spectral** uses frequency-domain transposition with formant controls. **Grain** produces a more textured shift and exposes grain size. The plugin reports a fixed, sample-rate-dependent latency of roughly 46 ms for host delay compensation. Flat pitch and neutral formants produce a sample-exact delayed signal at 0 dB output.

## Build

Use CMake 3.22+ and JUCE 8.0.6. Set `PITCHLINE_JUCE_DIR` to a JUCE source checkout, reuse the sibling `SightLine` checkout, or fetch JUCE locally.

```sh
git clone --depth 1 --branch 8.0.6 https://github.com/juce-framework/JUCE.git .tools/JUCE-8.0.6
```

On Windows, use the sibling MinGW toolchain or Visual Studio 2022 with the C++ desktop workload.

```powershell
.\build.ps1
.\build.ps1 tests
.\build.ps1 smoke
```

On macOS, install the Xcode command-line tools and run the build script with Bash.

```sh
bash build-macos.sh
bash build-macos.sh tests
bash build-macos.sh smoke
```

`all` builds the VST3 and standalone targets under `build/<platform>/Pitchline_artefacts/Release/` and runs both test suites. `tests` runs the DSP suite without JUCE. `smoke` checks the processor and editor and regenerates the README screenshots using a synthesized pitch study.

[Windows GitHub Actions workflow](.github/workflows/windows.yml) builds and packages the installer and VST3 ZIP on pushes to `main` and pull requests. A `v*` tag publishes the tested packages to its matching GitHub release.

## Sources

- Pitch tracking uses the difference function and confidence measure described in [de Cheveigné and Kawahara’s YIN paper](https://doi.org/10.1121/1.1458024).
- Spectral transposition, formant processing, and pitch-preserving note timing use [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch). The vendored headers include the Stretch and Linear MIT notices.
- [JUCE 8](https://github.com/juce-framework/JUCE/tree/8.0.6) provides the VST3, audio file, and editor infrastructure.
- The [installer investigation](docs/investigation.md) identifies which PitchShaper controls informed Shape and what was established from the attached demo.
