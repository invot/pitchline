# pitchline

Pitchline edits pitch and timing in prerecorded audio. It runs as a VST3 effect or a standalone app on Windows and macOS, and as an AU effect in Logic Pro and GarageBand on macOS.

## Bring in a clip

- **In a VST3 host**, insert Pitchline on the track with the clip. With the transport stopped at the clip start, click **Transfer track** and play the section. Stop at the end or click **Finish transfer**. On subsequent passes, Pitchline plays the edited audio in place over the transferred range. If the host stops sending audio callbacks immediately after Stop, click **Finish transfer** to load the audio.
- **In Logic Pro or GarageBand**, insert the Audio Units version on the track (**Audio Units > Cdbx > pitchline**) and use the same transfer flow. `build-macos.sh` installs it into `~/Library/Audio/Plug-Ins/Components`.
- **In standalone or when the host cannot transfer**, click **Import audio** or drop an audio file onto the editor. Import accepts mono or stereo WAV, AIFF, FLAC, and Ogg Vorbis. Clips can be up to three minutes and 16 million samples per channel. Use **Export WAV** to save a 24-bit edit at the original sample rate that you can bring back into your DAW.

Pitchline receives audio and transport position from the host during transfer. This works with a single continuous section of the track. Host project state saves the clip reference and edits, so keep imported sources and the WAV files in Pitchline’s application-data **Transfers** folder accessible.

## Edit pitch and timing

- **Auto-Tune** detects one vocal pitch at a time. Choose Chromatic, Major, or Minor and a key as needed. **Center** controls how closely each note approaches its target. **Variance** controls how much pitch movement remains within a note. At 0% the note flattens, at 100% it keeps its original variation, and above 100% the variation increases. **Edge Rounding** eases correction in and out at note boundaries.
- Drag a note vertically to retune it or horizontally to move it. Drag either end to stretch or shorten it. Select **1/8** or **1/16** under **Timing Grid** to snap timing edits. Click **Snap notes** to move note starts to the nearest grid line where they fit without overlapping. Transferred clips use the DAW tempo and beat position at the start of the transfer. For other clips, set **Grid Tempo** in Pitchline.
- **Pitch Shift** transposes chords, instruments, or a full mix by up to two octaves in either direction while keeping the original timing.
- Click the graph to set the audition cursor, then use **Play**. Enable **Loop** to audition the same edit repeatedly. A DAW transport loop also reapplies edits to the transferred range each pass.

## Screenshots

![Auto-Tune editor with detected notes, correction traces, and timing controls](docs/screenshots/pitchline-clip.png)
![Pitch Shift editor showing the waveform and a five-semitone downward transposition](docs/screenshots/pitchline-polyphonic.png)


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

### macOS

Download `pitchline-macOS.zip` for macOS 11 or later on Apple Silicon or Intel.
It contains the VST3, Audio Unit, and standalone app. The bundles are ad-hoc
signed. [Latest release](https://github.com/invot/pitchline/releases/latest)

- For Logic Pro and GarageBand, copy the complete `pitchline.component` to
  `~/Library/Audio/Plug-Ins/Components/`, then reopen the host. To validate the
  installed Audio Unit in Terminal, run `auval -v aufx PtLn Cdbx`.
- For VST3 hosts, copy `pitchline.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and rescan.
- To run the standalone app, open `pitchline.app` or copy it to `/Applications`.

Running `bash build-macos.sh` or `bash build-macos.sh all` also runs both test
suites and installs the AU in your user Components directory. Use `build` to
package the bundles without installing them.

To build locally, install the Xcode Command Line Tools (`xcode-select --install`),
CMake 3.22 or later, and JUCE 8.0.6. Set `PITCHLINE_JUCE_DIR` to an existing JUCE
checkout or use `.tools/JUCE-8.0.6`.

```sh
git clone --depth 1 --branch 8.0.6 https://github.com/juce-framework/JUCE.git .tools/JUCE-8.0.6
```

```sh
bash build-macos.sh build       # build and package all three formats
bash build-macos.sh tests       # run the headless checks; JUCE is optional
bash build-macos.sh smoke       # run the editor checks and render screenshots
bash build-macos.sh clean build # remove the macOS build tree before building
```

The bundles are under `build/macos/Pitchline_artefacts/Release/` in `VST3/`, `AU/`,
and `Standalone/`. The script copies the Audio Unit to `dist/pitchline.component`
and writes `dist/pitchline-macOS.zip`. Set `PITCHLINE_MACOS_ARCHITECTURES=arm64` or
`x86_64` for a single-architecture build. Set `JOBS` or pass a job count as the
second argument to control build parallelism. `MACOSX_DEPLOYMENT_TARGET` defaults
to `11.0`.

The [GitHub Actions workflow](.github/workflows/windows.yml) builds the Windows
and macOS packages on pushes to `main` and pull requests. Successful pushes
to `main` replace the rolling `latest` release.

## Sources

- Pitch tracking uses the difference function and confidence measure described in [de Cheveigné and Kawahara’s YIN paper](https://doi.org/10.1121/1.1458024).
- Spectral transposition, formant processing, and pitch-preserving note timing use [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch). The vendored headers include the Stretch and Linear MIT notices.
- [JUCE 8](https://github.com/juce-framework/JUCE/tree/8.0.6) provides the VST3, audio file, and editor infrastructure.
