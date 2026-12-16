# Mr. Vocal Studio Desktop Edition - Compatibility Matrix

- Version: `1.0.0`
- Identity Manifest: `resources/manifests/mr_vocal_studio_desktop_manifest.json`

This document records the **honest, current verification status** of Mr. Vocal Studio Desktop Edition across operating systems, CPU architectures, audio formats, sample rates, buffer sizes, bus layouts, and DAW hosts. Status labels strictly distinguish automated CI checks, local developer verification, and unverified / pending manual host QA.

## Status Legend

- **CI-Verified:** Built and validated in automated CI (compile, unit tests, DSP/state/manifest checks, and/or validator where configured).
- **Locally Verified:** Built and tested on a local developer machine (not yet covered by a signed release candidate or multi-host QA matrix).
- **Pending Manual QA:** Target is designed and supported by the format specification, but has **not** yet completed hands-on manual testing in that host or OS environment. Do not claim as production-ready until signed off.
- **Not Supported:** Outside the scope of Desktop Edition v1.0.0.

---

## 1. Operating Systems and Architectures

| Platform | Target OS Minimum | Architecture | Outputs | Signing Status | Current Verification Status |
| --- | --- | --- | --- | --- | --- |
| Windows | Windows 10 (64-bit) / Windows 11 | x86_64 (x64) | Standalone (`.exe`), VST3 (`.vst3`), Inno Setup Installer | Unsigned QA build (Authenticode signing required for release) | Locally Verified (DSP/core); Desktop target CI & manual QA pending |
| macOS | macOS 12 Monterey or later | Universal (`arm64` + `x86_64`) | Standalone (`.app`), VST3 (`.vst3`), AUv2 (`.component`), `.pkg` Installer | Unsigned QA build (Developer ID signing + notarization required for release) | Pending macOS CI & manual QA |
| Windows ARM64 | Windows 11 ARM64 | arm64 | None | N/A | Not Supported in v1.0.0 |
| Linux | N/A | x86_64 / arm64 | None (Desktop Edition v1.0.0 targets Windows & macOS only) | N/A | Not Supported in v1.0.0 |

---

## 2. Audio Engine: Sample Rates and Block Sizes

Core `ms_dsp` processing is sample-rate agnostic and dynamically updates internal filters, delay lines, pitch detection windows, and reported latency on `prepare()`.

| Parameter | Supported Range | Verified Coverage | Notes |
| --- | --- | --- | --- |
| Sample Rates | `44.1 kHz`, `48 kHz`, `88.2 kHz`, `96 kHz` (and `192 kHz` nominal) | `44.1 kHz`, `48 kHz`, `96 kHz` verified in `ms_dsp` unit tests (`48 kHz` primary benchmark) | Tracking PitchTune latency target is `96` samples (`2.00 ms`) at `48 kHz`. |
| Block / Buffer Sizes | `32` to `4096` samples (including variable / odd host block sizes) | `64`, `128`, `256`, `512`, `1024` and split/variable block sizes verified in DSP tests | `64` or `128` samples @ `48 kHz` recommended for live Tracking. |
| Audio Drivers (Standalone) | Windows: WASAPI, ASIO 2.3.4; macOS: Core Audio | Driver compilation & JUCE AudioDeviceManager integration | Hardware ASIO & Core Audio round-trip testing: Pending Manual QA. |
| Offline Render / Bounce | Non-realtime (`setNonRealtime(true)`) | DSP offline determinism verified; DAW offline bounce Pending Manual QA | Temporary Solo/Delta/Listen monitor modes are forced off before export. |

---

## 3. Bus Layouts and MIDI Routing

| Bus Layout | Main In | Main Out | Sidechain In | MIDI In | Intended Use | Status |
| --- | --- | --- | --- | --- | --- | --- |
| Mono -> Mono | 1 ch | 1 ch | Optional (1 or 2 ch) | Optional | Mono vocal tracking or mono channel strip | DSP verified; Host QA pending |
| Mono -> Stereo | 1 ch | 2 ch | Optional (1 or 2 ch) | Optional | Mono mic input into stereo Double, Chorus, Echo, Space, 8-voice Harmony | DSP verified; Host QA pending |
| Stereo -> Stereo | 2 ch | 2 ch | Optional (1 or 2 ch) | Optional | Stereo vocal bus, double-tracked group, or stereo stems | DSP verified; Host QA pending |
| Surround / Multichannel (> 2 ch) | > 2 ch | > 2 ch | N/A | N/A | N/A | Not Supported in v1.0.0 |

**Sidechain Safety:** When an external sidechain bus is disabled or disconnected, `03b Mr. Soother` never self-keys silently; it uses internal detection or reports `Choose a key` when External Key is selected.

**MIDI Input (`aumf` / VST3 Event Bus):** Optional MIDI input drives real-time chords in the 8-voice Harmony Builder. Hosts that do not route MIDI to audio insert effects fall back cleanly to manual Key/Scale/Chord selection.

---

## 4. DAW Host Compatibility Matrix

The table below tracks plug-in host testing for the frozen Desktop Edition plug-in binaries (`Dnoz` / `Mvst` / `aumf`). No host is marked **Verified** until actual load, audio processing, PDC, state recall, automation, MIDI harmony, sidechain, and UI resize/zoom checks pass on that host.

| DAW Host | Platform | Format | Scan / Load | Audio & PDC | State Recall & Automation (48 params) | Sidechain & MIDI Harmony | UI Zoom (50%..200%) | Overall Status |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| **REAPER** | Windows (x64) | VST3 | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |
| **REAPER** | macOS (Universal) | VST3 / AUv2 | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |
| **FL Studio** | Windows (x64) | VST3 | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |
| **FL Studio** | macOS (Universal) | VST3 / AUv2 | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |
| **Ableton Live** | Windows (x64) | VST3 | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |
| **Ableton Live** | macOS (Universal) | VST3 / AUv2 | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |
| **Logic Pro** | macOS (Universal) | AUv2 (`aumf`) | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |
| **GarageBand** | macOS (Universal) | AUv2 (`aumf`) | Pending | Pending | Pending | Pending | Pending | **Pending Manual QA** |

### Automated Validator Status

| Validator | Platform | Format | Status |
| --- | --- | --- | --- |
| `pluginval` (strictness level 5+) | Windows / macOS | VST3 / AUv2 | Pending CI / local execution on built Desktop binaries |
| `auval -v aumf Mvst Dnoz` | macOS | AUv2 | Pending macOS runner / local Mac execution |

---

## 5. Interoperability with Mr Music Studio DAW

- **Side-by-Side Installation:** Mr. Vocal Studio Desktop Edition uses independent bundle IDs (`com.danyeloz.mrvocalstudio*`), Windows AppId (`{8C4E2A91-5D13-4F7A-B2E0-9A61D3C4E802}`), and install directories so it never overwrites or conflicts with **Mr Music Studio**.
- **Shared Core DSP (`ms_dsp`):** Both products compile against the same `ms::dsp::mrVocalStudio` engine and factory preset catalog (`111` parent presets, `44` Mr. Soother child presets, `12` Vocal Moment actions).
- **Portable Preset Exchange:** `.mvpreset` files exported from Mr. Vocal Studio Desktop Edition (Windows/macOS, Standalone/VST3/AUv2) are format-compatible with the native Mr. Vocal Studio rack inside Mr Music Studio.
- **No Runtime Dependency:** Mr. Vocal Studio Desktop Edition does not require Mr Music Studio to be installed.

---

## 6. Release Readiness Gate

Before removing **Pending Manual QA** / **Unsigned QA** caveats and shipping a public `1.0.0` release:

1. Pass automated Windows and macOS CI builds and unit/validator suites (`pluginval`, `auval -v aumf Mvst Dnoz`).
2. Complete manual QA pass across REAPER, FL Studio, Ableton Live, Logic Pro, and GarageBand (including Mono->Mono, Mono->Stereo, Stereo->Stereo, sidechain, MIDI harmony, Tracking/Mixing latency switching, and offline bounce).
3. Complete human listening sign-off for the `111` factory presets and `12` Vocal Moment actions (`Ear review: PENDING`).
4. Sign Windows binaries/installer with Authenticode and sign + notarize macOS binaries/installer with an Apple Developer ID certificate.
