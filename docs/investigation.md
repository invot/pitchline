# ShaperBox 3.6.3 demo investigation

REA opened `Cableguys-ShaperBox-3.6.3-Demo-Win.zip` with SHA-256 `211602756ed512ddc3202ea56313fb9f8001a2aa3c59f3b621b3e8dfa72d3431`. The ZIP inventory identified the setup executable, manual, changelog, installation directions, and license notices. REA extracted the files in a temporary directory. The installation directions tell a reader to run Setup and the changelog directs owners to apply an updated license. Those are vendor directions within the archive. The investigation used static extraction and inspection.

| Evidence | Observation |
| --- | --- |
| `ev_d328fce317c7adb47d3b336cee5c432982d450e1910c97ae39ad365519588e87` | REA ZIP inventory verified the enclosed setup executable and reference documents. |
| `ev_157633a70b95d17dcea6373dd24e8dc9af53c99849d1be997464f75edc4c03b5` | REA verified the extracted members. The setup executable has SHA-256 `33993d6dfb5830155a3c55ef5e9396e5425cab7d265a50159f620c8a43a003b0`. |
| `ev_13a892832f24d6dcaf2b62f9e0d6f6f696d6d3689da3e38e68ea020ecf09f594` | REA inventoried PE resources on the setup executable. InnoUnp identified Inno Setup 6.3.0 and listed the shared ShaperBox 3 VST2, VST3, and AAX payloads. |
| `ev_7b91ef353fc70b6f290f0ed8254e72d5df59520edee09052d61eb01d008dbe72` | REA identified the extracted VST3 as x86-64. Its SHA-256 is `1f499d9a0e3080cc2ebbabab02c93e1e0250ae9b652650632019dacfccfa5254`. |

In that VST3 binary, printable strings include `PitchBandState` at file offset `0x7cd978`, `grainSizeWsola` at `0x7cd9a0`, `grainSizeCyclic` at `0x7cd9b0`, and `PitchShaper` at `0x7f2098`. These establish that names referring to pitch bands and grain size are present. They leave the signal flow, runtime behavior, and proprietary algorithm implementation unknown.

The bundled manual, pages 12–13 and 61, describes ±24-semitone transposition, fine tuning in cents, drawn modulation, and four source-specific modes with distinct latencies. Pages 41–45 cover the shared host and free clocks, MIDI triggering, one-shot playback, and multiband routing. The changelog identifies automation for Formant Link, Density, and Grain Size.

Pitchline implements the documented draw-and-shift workflow with two independently chosen processing modes and a single stereo band. Its import, pitch trace, scale correction, note editing, and WAV export follow a separate clip workflow. The interface and icon were made for the sibling plugin family. The comparison covers documented features and static artifacts. Audio parity with the commercial demo remains unverified.
