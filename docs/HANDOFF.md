# Mr Music Studio DAW — Developer Handoff & Engineering Activity Record

**Repository:** `https://github.com/dcvizcayno/music-studio-daw` *(unchanged)*
**Product Brand & Title:** **`Mr Music Studio v0.1.0`** (`ADR-0135`, shared build formatter `ADR-0169`)
**Handoff Date:** `2026-12-16` (`UTC`)
**Current Application Version:** `0.1.0` (`CMakeLists.txt:8-9`, propagated to app title, `--version`, Inno Setup, and CLAP host; reviewable SemVer `v0.2.0` release proposal ready via `scripts/propose-release.mjs`)
**GitHub `origin/main` HEAD:** `5520b72` (`ADR-0183` — PR `#177`, `BL-3 · Mix Snapshots` merged, completing **100% of Phase 3, Phase P2 `P2-1`..`P2-6`, and Backlog `BL-1`..`BL-4`**)
**Latest Published Release:** `build-452-d3566f1` *(rolling `main` CI build; newer post-`#176`/`#177` builds publish automatically)*
**Local Working Checkout:** `E:\Projects\Music Studio\qa-2026-12-10\repo` (`main`)

---

## 1. Executive Summary

Between `2026-12-13` and `2026-12-14`, Music Studio DAW went through a complete external technical & real-stem audio fidelity audit and a 24-PR remediation and feature wave (**PRs `#103`–`#127`**, **`ADR-0105`**, **`ADR-0109`–`ADR-0134`**), closing **100% of Audit Phase P0 and Phase P1**, **Milestone 3 (Clip & Waveform Polish)**, **Milestone 4 (Guitar Fretboard)**, and **100% of Milestone 5 (Starter / Rhythm Engine — 5A, 5B, 5C, 5D)** alongside speaker `OutputGuard`, `MrToneEq`, UI/multi-monitor polish, and CLAP note expressions.

- **Audit Health Score Progression:** `74 / 100` (`b487466`, Audit v1) → `81 / 100` (`4911efa`, Re-Audit v2 after `#104`–`#115`) → **all Phase P0 + Phase P1 fixes (`40ff8ee`, `ed6e703`, `4a3dafe`, `552e166`, `15b67d1`), `MrToneEq` (`d4539b7`), CLAP note expressions (`b06a196`), Milestone 3 (`36d9171`), Milestone 4 (`e0b1b75`), and Milestones 5A–5C (`c2935c5`, `ae2a734`, `7eb062d`) merged on `main`**, plus **Milestone 5D (`ADR-0134`)** completing the multi-section Arrangement Builder & Section Transitions.
- **Audio Engine & Fidelity Wins:**
  - Full 9-stem 48 kHz unity null depth improved from **`-42.60 dBFS` → `-126.99 dBFS`** (final-sample drop fixed: `LastSmpDiff -42.60 → -155.51 dBFS`).
  - `Resampling::sinc` 1:1 unity null improved from **`-50.72 dBFS` → `-240.00 dBFS`** (bit-exact zero) + ratio-adaptive steep downsampling added.
  - **Sidechain PDC (`ADR-0126`, PR `#119`):** Linear-phase Studio EQ ahead of a sidechained compressor improved from **`-4,374 smp (-91.12 ms)` → `-11 smp (-0.23 ms)`** (both faster-key and slower-key directions, including Master sidechains and hosted plugins).
  - **De-Clicking (`ADR-0126`, PR `#119`):** Pre-fader mute step dropped **`-12.08 → -51.30 dBFS`**, insert bypass toggle dropped **`-2.57 → -40.17 dBFS`**, and chorus loop wrap on continuous stems dropped **`-25.01 → -54.18 dBFS`**.
  - **Parameter Smoothing & Automation (`ADR-0127`, PR `#120`):** `SpaceReverb::mix` zipper dropped **`+8.09 dB → -0.23 dB`**, `Compressor::mix` zipper dropped **`+3.67 dB → -0.06 dB`**, all remaining built-in FX smoothed per sample, and `ProjectPlayer` slices active automation at 32-sample sub-blocks (`0.67 ms` @ 48 kHz).
  - **DSP Quality Polish (`ADR-0127`, PR `#120`):** `Saturator` 4× oversampling crushed 18 kHz / 2 kHz fold-back aliasing **`-12.07 / -21.13 dBFS → -88.15 / -87.68 dBFS`** (**-76.1 dB** cleaner); `Limiter` gained a 1.5 ms O(1) lookahead attack ramp (zero extra latency, `-0.96 dBTP` ceiling compliance); `StudioEq` linear-phase FIR redesign moved off the audio thread (**`0.96 ms → 0.05 ms`**, 19.2× lower audio-thread spike); `Space` Spring chirp & `Echo` Lo-fi scaled by sample rate with a 5 Hz feedback DC blocker in `Echo`.
  - `NaN`/`Inf` safety: `StudioEQ` output NaNs dropped **`502 / 512` → `0 / 512`**, per-insert/plugin/output sanitization added (`ADR-0121`), and always-on hardware speaker `OutputGuard` (`0 dBFS` clamp, 2 ms mute / 50 ms recovery, red `"Guard"` UI dot) added (`ADR-0122`).
  - Disk streaming (`ADR-0120`) + cold-start prefetch (`ADR-0121`) dropped 9-stem RAM usage to **`1.89 MB` RAM / `482.92 MB` disk-streamed** (`0` leaked `.f32` files) and kept real-time 9-stem + 20-channel FX playback at **`0` xruns (`29.09%` max peak @ 256 buf)**.
  - Auto-chain & trim fixes (`ADR-0121`): `"drumBus"` chain added (`2 Drums.wav` now routes to `Drums bus` with 2 FX instead of unprocessed Master), ungated first-30s RMS replaced with full-file 100 ms `-50 dBFS`-gated active RMS + `-3 dBFS` peak ceiling, and `untouched()` hardened.
  - `MrToneEq` (`ADR-0123`) + UI polish (`ADR-0124`, `ADR-0125`): 4× oversampled transformer-balanced active Baxandall EQ (`16` smp APDC), shared `Oversampler4.h`, 6 built-in presets, scalable `50%–200%` `MrToneEqView`, floating resizable `PresetWindow`, built-in effects in F8 Plugin Picker/Browser, and single-monitor active-display centering for all dialogs/child windows.
  - **CLAP Note Expressions (`ADR-0105`, PR `#103`):** Per-note pan, fine pitch, mod X (brightness), and mod Y (pressure) forwarded to CLAP-dialect instruments, closing the MIDI 2.0 plan.
  - **Mixing, Session Portability & CI Gate (`ADR-0128`, PR 2C):** Selectable constant-power pan laws (`linear0dB` default, `-3.01 dB`, `-4.52 dB`, `-6.02 dB` verified exact on all 9 real stems; Master locked to `0 dB` balance), true non-destructive VCA entity (`model::Vca`, multiplicative stacking, scales post-fader + volume automation + post-fader sends without altering member faders/pre-fader sends, verified exact `-6.02 dB` at `0.5` on all 9 stems), portable folder-relative `.mssong` media paths on save & unzip, O(1) copy-on-write `model::SharedBlob` for undo `pluginState` blobs, and automated `AudioFidelityRegressionTests.cpp` CI gate in `ms_engine_tests`.
  - **Clip & Waveform Polish (`ADR-0129`, Milestone 3):** Compact 3-byte per-channel `(min, max, rms)` peaks (`-25%` peak RAM on stereo stems while adding full L/R + RMS + `> 0 dBFS` overload caps), viewport-culled 3-tier zoom-adaptive `drawWaveform()` (peaks+RMS → exact samples → smooth sample polyline), stereo L/R split on rows `>= 42 px`, live fade/crossfade waveform shaping, loop seams, WCAG 2.2 AA adaptive clip header contrast (`>= 4.58:1` across all looks, closing `docs/DESIGN.md` Known Gap #1), interactive horizontal on-clip gain line, hover-revealed fade handles with quick shape menu & live drag readouts, and visible equal-power **X-crossfade overlays** on overlapping clips.
  - **Guitar Fretboard View (`ADR-0130`, Milestone 4):** Pure `ms::model::fretboard` theory model (10 built-in tunings across 6/7-string guitar, Drop D, DADGAD, Open G/D, Eb, 4/5-string bass, and ukulele; capo `0..12`; distinct-string position assignment; 4-finger playable chord voicing solver; down/up strum generator) plus self-contained **`Guitar`** dock tab (`FretboardView.h/.cpp`) with 24-fret neck, scale overlay, Chord Lane sync, live 30 Hz playback note display, drag-to-strum audition, custom right-click chord grips, and step-write/chord stamping into the active pattern.
  - **Rhythm & Groove Pattern Engine (`ADR-0131`, Milestone 5A):** Pure C++20 `ms::model::rhythm` engine with exact Bjorklund `euclidean()` generator, 8 parametric genre styles (`popRock`, `hipHop`, `house`, `funk`, `rnb`, `latin`, `metalRock`, `lofiChill`), deterministic SplitMix64 humanization, automatic bar-end turnaround fills, pocket-locked `extractBassSlots()` / `extractCompSlots()`, locked-voice `applyToProject()`, and isolated `makeAuditionCopy()`.
  - **Harmonic & Multi-Part Song Starter (`ADR-0132`, Milestone 5B):** Pure C++20 `ms::model::starter` engine generating style-matched chord progressions (major & minor palettes across all 8 styles), multi-bar drums, pocket-locked basslines, Keys/Guitar-strum/Pad comping, and optional in-key melodic motifs with per-part locking (`Chords`/`Drums`/`Bass`/`Comp`/`Melody`), locked-chord regeneration (`generateForProject`), role-tagged instrument reuse, and isolated audition copies.
  - **Interactive Starter & Rhythm Panel UI (`ADR-0133`, Milestone 5C):** Self-contained `Starter` dock tab (`RhythmStarterView`, `ui::icons::starter()`, `dockCount = 12`) with Style/Key/Mode/BPM/Bars/Comp selectors, 6 rotary feel knobs, 5 per-part lock toggles, multi-lane visual preview (chord cards, drum step grid, Bass/Comp/Melody lanes), non-destructive Listen/Stop audition, 1-undo-step Apply + auto-chain, and dark/light headless CI screenshots (`103-rhythm-starter-*`).
  - **Arrangement Builder & Section Transitions (`ADR-0134`, Milestone 5D):** `starter::buildArrangement()` expands any starter spec into 3 full-song forms (`Pop standard 60b`, `Club build 40b`, `Compact sketch 24b`) with per-section energy/density ramps, hats-only drop-outs, contrasting Bridge/Pre-Chorus chord progressions, bar-end transition drum fills, dedicated part tracks, Chord Lane harmonic arc, and section markers — wired to `ARRANGEMENT FORM` + `Build arrangement` in `RhythmStarterView` (1-undo-step).
- **CI & Packaging Maturity:** All 7 CI jobs (`Linux GCC`, `Windows MSVC`, `macOS Apple Silicon`, `ASan + UBSan`, `TSan`, `Choose systems`, `GitGuardian`) green on `main` (`7eb062d`). Repo shrunk **`64.7 MB → 16.87 MB` (`-74%`)**, stray root `.whl` removed, version bumped `0.0.1 → 0.1.0`, `v*` SemVer publishing fixed, and `.sha256` checksums added for all 4 OS downloads.

---

## 2. Branches, Sync State, Versioning & Releases Registry

### 2.1 Versioning & Release Pipeline Changes
- **`CMakeLists.txt:8-9`:** Bumped from `VERSION 0.0.1` (`"Phase 0"`) → **`VERSION 0.1.0`** (`"Music Studio DAW"`). Single source of truth propagated to app `--version`, Windows Inno Setup (`AppVersion`), and CLAP host version.
- **`.github/workflows/ci.yml`:**
  - Added **`sanitizers` job** (`ubuntu-24.04`, GCC): `ASan + UBSan` (`ms_core/model/dsp/engine_tests`) + `TSan` (`[threads]`, `[rtsafety]`), plus removed broken `microsoft-prod` apt source (`ADR-0109`, `PR #115`).
  - Added **`publish-version` job** triggered on `refs/tags/v*` tags: asserts `v<CMake VERSION> == GITHUB_REF_NAME`, generates `.sha256` for all 4 OS packages, and publishes non-pruned SemVer releases with `--generate-notes` (`ADR-0110`).
  - **`publish-latest` job:** Publishes rolling `build-<run>-<sha>` releases on `main` pushes (`KEEP_BUILDS: 5`), now emitting `.sha256` checksums for all 4 OS packages (`ADR-0110`).
- **`packaging/windows/MusicStudio.iss`:**
  - Line 25: Updated copyright/license from `"All rights reserved"` → **`Free software under the GNU AGPL-3.0-only`** (`ADR-0110`).
  - Line 39: Added **`PrivilegesRequiredOverridesAllowed=dialog`** for optional non-admin per-user installation (`ADR-0121`).

### 2.2 Published GitHub Releases (Rolling Window — Latest 5)
| Release Tag | Published (UTC) | Commit | Assets (8 per release) |
|---|---|---|---|
| **`build-339-e0b1b75` (Latest)** | `2026-12-14 13:06:59Z` | `e0b1b75` (PR `#123`) | `Linux-x86_64.AppImage`, `macOS.dmg`, `Windows-Portable.zip`, `Windows-Setup.exe` + 4 `.sha256` files |
| `build-336-36d9171` | `2026-12-14 12:36:45Z` | `36d9171` (PR `#122`) | Same 8 assets |
| `build-334-15b67d1` | `2026-12-14 11:57:12Z` | `15b67d1` (PR `#121`) | Same 8 assets |
| `build-332-552e166` | `2026-12-14 10:42:47Z` | `552e166` (PR `#120`) | Same 8 assets |
| `build-330-4a3dafe` | `2026-12-14 10:22:55Z` | `4a3dafe` (PR `#119`) | Same 8 assets |

### 2.3 GitHub Remote Branches
| Remote Branch | Status / Purpose |
|---|---|
| `origin/main` | Production main branch (`7eb062d`: includes PRs `#103`–`#126`, `ADR-0105`, `ADR-0109`–`ADR-0133`). |
| `origin/feat/starter-arrangement-5d` | Active Milestone 5D PR (`ADR-0134`: multi-section `buildArrangement()` across 3 song forms + `RhythmStarterView` `ARRANGEMENT FORM` & `Build arrangement` action; deleted on merge). |
| `origin/claude/qa-stems-session` | Open PR **#54** (`QA: headless session pass on real stems`). |
| *(Deleted on merge)* | `feat/rhythm-starter-ui-5c` (PR `#126`), `feat/song-starter-5b` (PR `#125`), `feat/rhythm-engine-5a` (PR `#124`), `feat/guitar-fretboard` (PR `#123`), `feat/clip-waveform-polish` (PR `#122`), `audit-p1c-mixing-session-ci-gate` (PR `#121`), `audit-p1b-dsp-polish-smoothing` (PR `#120`), `audit-p1a-sidechain-pdc-declick` (PR `#119`), `claude/project-thread-1je7r0` (PR `#103`), `feat/mr-tone-eq` (PR `#118`), `audit-p0-fixes` (PR `#117`), `claude/project-thread-mw29a2` (PR `#116`), `claude/project-thread-k7hddt` (PRs `#104`–`#115`), plus 47 stale branches pruned earlier. |

### 2.4 Local Checkout Branches (`E:\Projects\Music Studio\qa-2026-12-10\repo`)
- Active branch: `feat/starter-arrangement-5d` (Milestone 5D, branched off `origin/main` @ `7eb062d`).
- After Milestone 5D PR merges, fast-forward `main` (`git checkout main; git pull --ff-only origin main`) and delete `feat/starter-arrangement-5d`.

---

## 3. Complete Chronological PR & ADR Activity Log (`#103`–`#120`)

| PR / Work | State | Merged (UTC) | `main` SHA | ADR | Summary |
|---|---|---|---|---|---|
| **PR #104** | MERGED | `2026-12-13 10:30Z` | `88fac99` | `ADR-0109` | Real-time safety UAF/race fixes (`ProjectPlayer` snapshot hash, `AudioLog`, browser preview retire order, atomic looper progress), `ScopedNoDenormals`, bounded `FET`/`Opto` colour (`soft*soft`), per-channel note-off tracking, **ASan+UBSan & TSan CI jobs**. |
| **PR #105** | MERGED | `2026-12-13 10:50Z` | `47bb3fe` | `ADR-0110` | `VERSION 0.1.0`, `v*` SemVer `publish-version` job, `.sha256` for all 4 OS downloads, AGPL-3.0-only Windows setup copyright. |
| **PR #106** | MERGED | `2026-12-13 13:54Z` | `6abe1a2` | `ADR-0111` | Host transport to plugins (`AudioPlayHead` + `clap_event_transport`), stranded-instrument safe teardown, detached CLAP editors, plugin instrument latency in PDC, live PDC rebuild on Linear-Phase/Oversample toggles (`Studio.cpp:2330`). |
| **PR #107** | MERGED | `2026-12-13 15:16Z` | `065701d` | `ADR-0112` | Sidechain audio bus routing to VST3/AU/LV2/CLAP plugin effects (`setSidechain`), thread-safe CLAP parameter updates. |
| **PR #108** | MERGED | `2026-12-13 17:00Z` | `ffc6d22` | `ADR-0113` | Security: OS-protected API key storage at rest (`Secrets.cpp/.h`), safe HTTP header sanitization. |
| **PR #109** | MERGED | `2026-12-13 17:09Z` | `a277a04` | `ADR-0114` | Security: FFmpeg restricted to local files only, zip-bomb decompression limits (`ProjectPackages.cpp`), no API keys over plain `http://`. |
| **PR #110** | MERGED | `2026-12-13 17:29Z` | `4ca7f63` | `ADR-0115` | Linked fader recovery from `-inf` (`TrackGroups::parkedLevels`), SoundFont retry, instrument icon rule ordering. |
| **PR #111** | MERGED | `2026-12-13 17:42Z` | `7ac16cf` | `ADR-0116` | `SoftClipper` oversample switch-click state clear, fader restoration after automation write, MIDI buffer headroom. |
| **PR #112** | MERGED | `2026-12-13 18:07Z` | `a940d63` | `ADR-0117` | `Glide.h` 10 ms one-pole smoothing on `Fet`, `Opto`, `Saturator`, `SoftClipper`, `StudioEq::output`; removed `daw-` prefix from 6 SVG instrument icons. |
| **PR #113** | MERGED | `2026-12-13 20:30Z` | `bda5e5f` | `ADR-0118` | `Limiter` O(1) `SlidingMinimum` monotonic deque, mono audio clips read once, live MIDI distributed per sub-chunk. |
| **PR #114** | MERGED | `2026-12-13 20:44Z` | `0fe3f7c` | `ADR-0119` | Audio memory meter (`audioMemoryBytes()`), removed unused spike-1 file player from `EngineProcessor`/`AudioEngine`. |
| **PR #115** | MERGED | `2026-12-14 03:37Z` | `4911efa` | `ADR-0120` | Memory-mapped disk streaming (`DiskAudio.h/.cpp`) for clips `> 30 s` + 20 ms / 3 s read-ahead thread + CI apt fix. *(Note: accidentally added `git_filter_repo-*.whl` to root, later removed in PR #117.)* |
| **PR #117** | MERGED | `2026-12-14 05:13Z` | `40ff8ee` | `ADR-0121` | **Audit P0 Remediation:** `NaN`/`Inf` sanitization (`Biquad`, `StudioEq`, plugin hosts, `ProjectPlayer`), heap `ProjectPlayer` in `Export.cpp` + halved `sizeof(ProjectPlayer)`, `Sinc` unity bypass + steep downsampling + final-sample fix, `"drumBus"` chain + gated active-RMS auto-trim + stricter `untouched()`, ExportDialog `1–12 s` tail selector, `--crash-test` Release gate, Inno Setup non-admin dialog, synchronous initial mmap prefetch, deleted stray root `.whl`. |
| **PR #116** | MERGED | `2026-12-14 05:56Z` | `ed6e703` | `ADR-0122` | **Speaker Output Guard:** Rebased onto `main`, renumbered `ADR-0121 → ADR-0122`, added `dsp::OutputGuard` at end of `EngineProcessor::process()` (`0 dBFS` live clamp, 2 ms fade-out / 0.5 s hold / 50 ms fade-in on NaN/Inf/`> +24 dBFS`), wired `ProjectPlayer::outputFaults()` into `EngineProcessor::outputGuardTrips()` without double-counting, red `"Guard"` dot + tooltip in `TransportBar`. |
| **PR #118 (`MrToneEq`)** | MERGED | `2026-12-14 07:14Z` | `d4539b7` | `ADR-0123` | **MrTone EQ & Developer Handoff:** 4× oversampled transformer-balanced active Baxandall EQ (`16` smp APDC), extracted shared `Oversampler4.h`, 6 built-in presets, scalable `50%–200%` `MrToneEqView`, persistent `.mssong` `windowScale` + duplication copy, 7 new unit tests (`752/752` `ctest` passing), and `docs/HANDOFF.md`. |
| **Plugin Picker & Presets Window Fix** | PUSHED | `2026-12-14 08:12Z` | `a8b78ed` | `ADR-0124` | Surfaced all built-in effects (including `MrTone EQ`) in F8 Plugin Picker (`Effects`) and Browser → Plugins (`Built-in effects`); moved `EffectPresetView` out of clipped `CallOutBox` into a resizable floating `PresetWindow` (`520×380`–`1600×1200`, dynamic 1–5 columns, MrTone EQ Baxandall curve thumbnails); added `ContentAspectConstrainer` to exclude native OS title bar from `MrToneEqView` aspect ratio and increased base height to `640×192`. |
| **Multi-Monitor Active-Display Centering** | PUSHED | `2026-12-14 08:35Z` | `9cc6467` | `ADR-0125` | Added `activeMonitorArea()`, `centreWindowOnActiveMonitor()`, and `launchDialogOnActiveMonitor()` anchored to `MainWindow`'s display (`getDisplayForPoint(bounds.getCentre())`) so every modal dialog, effect editor, preset window, plugin window, Setup, Video, and FloatingStrip centres strictly on the single monitor where Music Studio is displayed or maximized. |
| **PR #103 (CLAP Note Expressions)** | MERGED | `2026-12-14 09:11Z` | `b06a196` | `ADR-0105` | Rebased onto `main` and merged: per-note pan, fine pitch (tuning), mod X (brightness), and mod Y (pressure) sent as `CLAP_EVENT_NOTE_EXPRESSION` to CLAP-dialect instruments (`753/753` local `ctest`, all 7 CI checks green). |
| **PR #119 (Audit P1-A: Sidechain PDC & De-Click)** | MERGED | `2026-12-14 10:14Z` | `4a3dafe` | `ADR-0126` | Graph-wide per-slot sidechain PDC (`C1`, faster-key tap delay + slower-key target `inputLine` + Master sidechain fix) and click-free ~5 ms insert bypass crossfade, ~5 ms pre-fader send mute ramp, and ~3 ms equal-sum transport loop-wrap crossfade (`H1`). Verified `756/756` `ctest`, all 7 CI checks green, + real-stem audit (`-4,374 → -11 smp`, bypass `-2.57 → -40.17 dBFS`, mute `-12.08 → -51.30 dBFS`, loop `-25.01 → -54.18 dBFS`). |
| **PR #120 (Audit P1-B: DSP Quality & Smoothing)** | MERGED | `2026-12-14 10:36Z` | `552e166` | `ADR-0127` | Per-sample `Glide` smoothing on all remaining built-in FX (`Space`, `Echo`, `Compressor`, `Limiter`, `Reverb`, `Delay`, `Chorus`, `Filter`, `Phaser`, `PitchShift`, `TransientShaper`, `SoftClipper::ceiling`), 32-sample automation slicing in `ProjectPlayer`, `Saturator` 4× OS (`-12.07 → -88.15 dBFS` 18 kHz alias), smooth 1.5 ms `Limiter` lookahead attack ramp, off-audio-thread `StudioEq` linear-phase FIR redesign (`0.96 → 0.05 ms`), and `Space`/`Echo` rate scaling + 5 Hz feedback DC blocker. Verified `761/761` `ctest`, all 7 CI checks green, + real-stem audit. |
| **PR #121 (Audit P1-C: Mixing, Portability & CI Gate)** | MERGED | `2026-12-14 11:46Z` | `15b67d1` | `ADR-0128` | Selectable constant-power pan laws (`M1`: `0 / -3 / -4.5 / -6 dB`, Master locked to `0 dB`), true non-destructive VCA entity (`M2`: `model::Vca` multiplicative stacking + post-fader/automation/send scaling + VCA mute), portable relative `.mssong` media paths on save & unzip (`M3`), COW `model::SharedBlob` for `pluginState` (`M7`), and `AudioFidelityRegressionTests.cpp` CI gate (`P1.6`). Verified `768/768` `ctest`, all 7 CI checks green, + real-stem audit. |
| **PR #122 (Milestone 3: Clip & Waveform Polish)** | MERGED | `2026-12-14 12:30Z` | `36d9171` | `ADR-0129` | Compact 3-byte per-channel `(min, max, rms)` peaks (`-25%` peak RAM), viewport-culled 3-tier zoom-adaptive stereo + RMS + clip-cap `drawWaveform()`, WCAG 4.5:1 adaptive clip header contrast (`model::palette::textOn`, `ui::textOnColour`), horizontal on-clip gain line, hover-revealed fade handles with quick shape menu & live drag readouts, and visible equal-power X-crossfade overlays. Verified `770/770` `ctest`, all 7 CI checks green, + headless screenshot inspection across dark/light looks. |
| **PR #123 (Milestone 4: Guitar Fretboard)** | MERGED | `2026-12-14 13:01Z` | `e0b1b75` | `ADR-0130` | Pure `ms::model::fretboard` theory engine (10 tunings, capo `0..12`, distinct-string position mapper, 4-finger playable chord voicing solver, down/up strum generator) + self-contained `FretboardView` (`Guitar` dock tab) with 24-fret neck, scale overlay, Chord Lane sync, live 30 Hz playback display, drag-to-strum audition, custom right-click grips, and step-write/chord stamp into active pattern. Verified `774/774` `ctest`, all 7 CI checks green, + headless screenshot inspection across dark/light looks. |
| **PR #124 (Milestone 5A: Rhythm & Groove Engine)** | MERGED | `2026-12-14 13:14Z` | `c2935c5` | `ADR-0131` | Pure C++20 `ms::model::rhythm` engine: exact Bjorklund Euclidean rhythms, 8 parametric styles, deterministic SplitMix64 humanization, bar-end turnaround fills, pocket-locked bass & comping rhythm slot extractors, locked-voice `applyToProject`, and isolated `makeAuditionCopy`. Verified `778/778` `ctest`, all 7 CI checks green. |
| **PR #125 (Milestone 5B: Harmonic & Multi-Part Song Starter)** | MERGED | `2026-12-14 13:31Z` | `ae2a734` | `ADR-0132` | Pure C++20 `ms::model::starter` engine: style-matched major/minor chord progressions across all 8 styles, pocket-locked bassline, Keys/Guitar-strum (`Fretboard.h`)/Pad comping, optional in-key melody motif, per-part locks (`Chords`/`Drums`/`Bass`/`Comp`/`Melody`), locked-chord regeneration, role-tagged instrument reuse, and isolated audition copy. Verified `782/782` `ctest`, all 7 CI checks green. |
| **PR #126 (Milestone 5C: Interactive Starter & Rhythm Panel UI)** | MERGED | `2026-12-14 13:45Z` | `7eb062d` | `ADR-0133` | Self-contained `Starter` dock tab (`RhythmStarterView.h/.cpp`, `ui::icons::starter()`, `dockCount = 12`): Style/Key/Mode/BPM/Bars/Comp selectors, 6 rotary feel knobs, 5 per-part lock toggles, live multi-lane visual preview (chords, drum grid, Bass/Comp/Melody), isolated Listen/Stop audition, 1-undo-step Apply + auto-chain, and dark/light headless CI screenshots (`103-rhythm-starter-*`) visually verified. Verified `782/782` `ctest` & all 7 CI checks green. |
| **PR #127 (Milestone 5D: Arrangement Builder & Transitions)** | MERGED | `2026-12-14 13:57Z` | `624d460` | `ADR-0134` | Multi-section `starter::buildArrangement()` across 3 song forms (`Pop standard 60b`, `Club build 40b`, `Compact sketch 24b`) with per-section energy/density ramps, hats-only drop-outs, contrasting Bridge/Pre-Chorus progressions, bar-end transition drum fills, dedicated part tracks, Chord Lane harmonic arc, and section markers — wired to `ARRANGEMENT FORM` + `Build arrangement` in `RhythmStarterView` (1-undo-step). Verified `784/784` `ctest`, all 7 CI checks green, + dark/light screenshots verified. |
| **PR #128 (Pre-P2 Batch 0 + A1: Rebrand, 18 Renames & `Mr Tuner`)** | MERGED | `2026-12-14 14:43Z` | `3d71ded` | `ADR-0135` | Rebranded app to `Mr Music Studio (Ver 0.1.0)`, renamed 18 built-in plugin display names with immutable stored IDs + `EffectPresets` legacy folder fallback, and delivered `A1 · Mr Tuner` (`PitchDetector` YIN/FFT + `MrTuner` 0-smp SPSC DSP + `MrTunerView` 50–200% scalable editor + 4 presets + Catch2 tests). Registry `20 -> 21` effects; `788/788` `ctest` & 7/7 CI green. |
| **PR #129 (Pre-P2 R1+R2: `Mr Utility`)** | MERGED | `2026-12-14 15:19Z` | `5d2c475` | `ADR-0136` | Combined `R1+R2 · Mr Utility` (`mrUtility`, 0 smp): calibrated `±36 dB` trim, `0–200%` Mid/Side width, balance, click-free `5 ms` L/R polarity invert, mono collapse, L/R swap, live phase correlation meter, `MrUtilityView` (`500×204`, `50%–200%` scalable via refactored `EffectEditor::open` `makeScalable`), 6 built-in presets, and `MrUtilityTests.cpp`. Registry `21 -> 22` effects; `791/791` `ctest` & 7/7 CI green. |
| **PR #130 (Pre-P2 A2: `Mr Glue`)** | MERGED | `2026-12-14 15:34Z` | `ee7a56e` | `ADR-0137` | Stereo-linked VCA bus compressor (`mrGlue`, 0 smp, sidechain key): stepped `2/4/10` ratios, stepped attack/release + dual-stage Auto, detector-only `scHpf`, makeup, aligned parallel mix, `MrGlueView` (`580×244`, `50%–200%` scalable), 5 built-in presets, and `MrGlueTests.cpp`. Registry `22 -> 23` effects; `793/793` `ctest` & 7/7 CI green. |
| **PR #131 (Pre-P2 A3: `Mr MultiComp`)** | MERGED | `2026-12-14 15:49Z` | `8b2b52d` | `ADR-0138` | 3-band Linkwitz-Riley 4th-order (LR4) phase-matched multiband compressor (`mrMultiComp`, 0 smp, `±0.05 dB` flat 30 Hz–16 kHz): draggable crossover bar (`120 Hz / 2.5 kHz`), 3 independent stereo-linked bands with Solo/On + live GR meters, `MrMultiCompView` (`680×312`, `50%–200%` scalable), 5 presets, and `MrMultiCompTests.cpp`. Registry `23 -> 24` effects; `795/795` `ctest` & 7/7 CI green. |
| **PR #132 (Pre-P2 A4: `Mr Doubler`)** | MERGED | `2026-12-14 16:04Z` | `5bdfde4` | `ADR-0139` | Dual-voice vocal doubler (`mrDoubler`, 0 smp): 42 ms Hann-windowed cubic pitch shift L/R, micro-delay L/R, deterministic multi-sine drift, wet-only HPF & M/S width, exact dry identity at `Blend = 0%`, click-free Mono Check, `MrDoublerView` (`560×240`, `50%–200%` scalable), 5 presets, and `MrDoublerTests.cpp`. Registry `24 -> 25` effects; `797/797` `ctest` & 7/7 CI green. |
| **PR #133 (Pre-P2 B1: `Mr AutoPitch`)** | MERGED | `2026-12-14 16:21Z` | `02037d2` | `ADR-0140` | Deterministic monophonic vocal pitch correction (`mrAutoPitch`, `768` smp APDC): shared allocation-free `PitchDetector::analyzeRaw()` (65 Hz vocal YIN) + period-synchronous dual-tap cubic PSOLA, Key/Scale/12-note mask, Retune, Strength (`0%` = exact latency-aligned dry), Tolerance, Smooth, Voiced Gate, Ref A4, `MrAutoPitchView` (`640×278`, `50%–200%` scalable), 4 presets, and `MrAutoPitchTests.cpp`. Registry `25 -> 26` effects; `799/799` `ctest` & 7/7 CI green. |
| **PR #134 (Pre-P2 B2: `Mr Denoise` + final 2 `"Mr "` display renames)** | MERGED | `2026-12-14 16:44Z` | `0ab82f4` | `ADR-0141` | Stationary spectral denoiser (`mrDenoise`, `1024` smp APDC 4×-overlap sqrt-Hann STFT OLA reusing `spectrum::fft()`): explicit `LEARN NOISE`, versioned `mrDenoise:v1:...` per-instance `pluginState` persistence (`Effects::saveState`/`loadState`, `ProjectPlayer`, bounded printable-ASCII `builtInState()` in `ProjectFile`), capped `0–24 dB` reduction, safe `noiseOnly`/`learn` reset on reopen, `MrDenoiseView` (`580×248`, `50%–200%` scalable), 4 presets, `MrDenoiseTests.cpp` + `ProjectFileTests.cpp`, plus final 2 legacy display renames (`Compressor` → `Mr Compressor`, `Space reverb` → `Mr Space reverb` with immutable IDs & `EffectPresets::legacyFolderFor` fallbacks — `27/27` effects carry `"Mr "` display prefix). Registry `26 -> 27` effects; `802/802` `ctest` & 7/7 CI green. |
| **PR #135 (Pre-P2 C1: `Mr Flanger`)** | MERGED | `2026-12-14 17:04Z` | `b3c4ca7` | `ADR-0142` | Zero-latency stereo modulated comb flanger (`mrFlanger`, `0` smp): 4-point Catmull-Rom cubic fractional delay (`0.3–12 ms`), free Hz or BPM-synced LFO (`1/16..8 bars`), bounded bipolar feedback (`-95%..+95%`) with 15 Hz DC blocker & soft saturation, `0–180°` stereo phase, exact dry identity at `mix = 0%`, `MrFlangerView` (`540×218`, `50%–200%` scalable, animated L/R LFO sweep visualizer), 5 presets, and `MrFlangerTests.cpp`. Registry `27 -> 28` effects; `805/805` `ctest` & 7/7 CI green. |
| **PR #136 (Pre-P2 C2+C3: `Mr Tremolo / AutoPan`)** | MERGED | `2026-12-14 17:23Z` | `1a6fdd9` | `ADR-0143` | Zero-latency unified 2-mode Tremolo & constant-power (`-3 dB` equal-energy) AutoPan modulator (`mrTremolo`, `0` smp) + built-in `Effect::setTransportBeat()` timeline lock across seeks (`ProjectPlayer.cpp`): 4 click-free waveforms (`Sine|Triangle|Soft Square|Saw`), free Hz or BPM sync (`1/32..4 bars`), edge smoothing, `±12 dB` output trim, bit-exact dry identity at `depth = 0%`, `MrTremoloView` (`560×226`, `50%–200%` scalable), 5 presets, and `MrTremoloTests.cpp`. Registry `28 -> 29` effects; `808/808` `ctest` & 7/7 CI green. |
| **PR #137 (Pre-P2 C4: `Mr Amp`)** | MERGED | `2026-12-14 17:41Z` | `3187d14` | `ADR-0144` | 4× oversampled guitar amplifier & original built-in cabinet simulator (`mrAmp`, `16` smp APDC via `Oversampler4`, switchable `1x`/0 smp): Clean/Edge/Driven multi-stage asymmetric tube voicings with inter-stage & post-amp DC blockers, passive-inspired 3-band tone stack + Presence, 4 built-in 6-biquad speaker cabs (`1x12 Open|2x12 Tweed|4x12 Vintage|4x12 Tight`) with click-free Cab Bypass, `MrAmpView` (`620×256`, `50%–200%` scalable), 6 presets, and `MrAmpTests.cpp`. Registry `29 -> 30` effects (Batch C complete); `811/811` `ctest` & 7/7 CI green. |
| **PR #138 (Pre-P2 D1: `Mr Tone Shaper`)** | MERGED | `2026-12-14 17:59Z` | `b57af2a` | `ADR-0145` | Zero-latency minimalist 4-control linear passive tone shaper (`mrToneShaper`, `0` smp, per `Mr Tone Shaper.md`): broad asymmetric passive `Tone` high shelf (`-10..+10`), passive low-mid `Body` contour (`-10..+10`), nominal `20 dB` passive loss cleanly recovered with zero harmonic coloration, `±18 dB` `Output` trim, exact bit-transparent unity at neutral, `MrToneShaperView` (`500×214`, `50%–200%` scalable with host-synced `I/O` switch), 6 presets, and `MrToneShaperTests.cpp`. Registry `30 -> 31` effects; `813/813` `ctest` & 7/7 CI green. |
| **PR #139 (Pre-P2 D2: `Mr PoorMan Tec`)** | MERGED | `2026-12-14 18:16Z` | `e153b7a` | `ADR-0146` | Passive Program Equalizer (`mrPoorManTec`, `0` smp, **no oversampling**, per `Mr-PoorMan-Tec-Design-and-Planning-Prompt.md`): 8 rotaries (`LF Boost/Atten/Freq 20–100 Hz`, `HF Boost/Atten/shared Freq 3–16 kHz`, `TP · Drive CAL..+12 dB`, clean `Output -24..+12 dB`) + 1 large red `BYPASS` button, non-cancelling simultaneous LF shelves, click-free 10 ms dual-bank detent crossfade, calibrated `20 dB` passive recovery line amp, `MrPoorManTecView` (`640×310`, `50%–200%` scalable, zero screens/meters), 10 audition-matrix presets, and `MrPoorManTecTests.cpp`. Registry `31 -> 32` effects; `815/815` `ctest` & 7/7 CI green. |
| **PR #140 (Pre-P2 D3: `Mr Solid-EQ`)** | MERGED | `2026-12-14 18:33Z` | `9db6c51` | `ADR-0147` | 4-band console channel EQ (`mrSolidEq`, dynamic `0`/`16` smp APDC): `Brown`/`Black` proportional-Q curves, `18 dB/oct` HPF + `12 dB/oct` LPF, `±15 dB` LF/LMF/HMF/HF bands (`LF`/`HF` Shelf/Bell toggles, variable Q mids), gain-compensated console `Drive`, clickable original `Mr` logo `1x / 4x OS` toggle (`Oversampler4`), `MrSolidEqView` (`680×308`, `50%–200%` scalable), 6 console presets, and `MrSolidEqTests.cpp`. Registry `32 -> 33` effects; `817/817` `ctest` & 7/7 CI green. |
| **Pre-P2 D4 (`Mr Tape`)** | OPEN / CI | `2026-12-15` | `feat/prep2-mr-tape` | `ADR-0148` | 4× oversampled magnetic tape machine (`mrTape`, `16` smp APDC via `Oversampler4`): `7.5/15/30 IPS` speed curves (`55/85/120 Hz` head bump + HF damping), hysteresis-style saturation, 16-sample dry-aligned parallel `Mix`, deterministic Wow/Flutter, silent-by-default deterministic tape hiss (`noiseOn = 0`), `MrTapeView` (`580×244`, `50%–200%` scalable, animated twin reels), 6 presets, and `MrTapeTests.cpp`. Registry `33 -> 34` effects (completes Batch D & full Pre-P2 expansion). |

---

## 4. Detailed File-Level Inventory (Added / Modified / Deleted / Refactored)

### 4.1 PR #117 — Audit P0 Remediation (`40ff8ee`, `ADR-0121`, 25 files: `+377 / -50`)

- **DELETED (1 file):**
  - `git_filter_repo-2.47.0-py3-none-any.whl` (`76,282 B`) — stray Python wheel accidentally committed to repo root in PR #115.
- **MODIFIED (24 files):**
  - `.gitignore` — added `*.whl`.
  - `docs/DECISIONS.md` — added `ADR-0121`.
  - `packaging/windows/MusicStudio.iss` — added `PrivilegesRequiredOverridesAllowed=dialog`.
  - `resources/chains/signal_chains.json` — added `"drumBus"` chain (`studioEq` + `compressor`, routed to `"drums"`, `trimTargetDb: -18.0`).
  - `src/app/Export.cpp` — changed `engine::ProjectPlayer player;` → `std::make_unique<engine::ProjectPlayer>()` (eliminates 290 KB stack allocation on 1 MB Windows worker thread).
  - `src/app/Main.cpp` — gated `--crash-test` in Release builds behind `MS_ALLOW_CRASH_TEST=1` (unless `MS_ENABLE_CRASH_TEST` is defined).
  - `src/app/StudioChains.cpp` — replaced ungated first-30s RMS loop with `model::chains::activeTrimGain(...)`.
  - `src/app/views/ExportDialog.h`, `src/app/views/ExportDialog.cpp` — added `tailLengthBox` (`1, 2, 4, 6, 8, 12 s`), persisted via `exportTailSeconds`, disabled when `Cut` is selected.
  - `src/dsp/include/ms/dsp/Interpolation.h`, `src/dsp/src/Interpolation.cpp` — added optional `double rateRatio = 1.0` to `readAt()`, bit-transparent whole-sample fast path when not downsampling, and ratio-adaptive sinc cutoff for `rateRatio > 1.12`.
  - `src/dsp/src/Biquad.h`, `src/dsp/src/StudioEq.cpp` — sanitized non-finite inputs and reset biquad state on non-finite outputs (fixing `a += w * (fa - a)` NaN leak).
  - `src/engine-juce/include/ms/engine/ProjectPlayer.h` — moved `captured` (`8192`) and `looperEvents` (`1024`) from inline `std::array` to heap `std::vector` (`sizeof(ProjectPlayer): 297,000 B → 141,400 B`).
  - `src/engine-juce/src/plugins/JucePluginHost.cpp`, `src/engine-juce/src/plugins/ClapPluginHost.cpp` — clamped/zeroed non-finite plugin output samples (`±16.0f`).
  - `src/engine-juce/src/project/ProjectPlayer.cpp` — added per-insert & final-output sanitization, synchronous `prefetchOnce()` warm-up in `setProject()`, fixed one-shot final-sample drop (`i0 >= srcFrames`), passed `rateRatio` to `dsp::readAt()`.
  - `src/model/include/ms/model/SignalChains.h`, `src/model/src/SignalChains.cpp` — added `activeTrimGain()` (full-file 100 ms `-50 dBFS` gate + `-3 dBFS` peak ceiling) and strengthened `untouched()` with `!m.mono && m.channelControlsAtRest()`.
  - `tests/app/SignalChainFileTests.cpp`, `tests/dsp/InterpolationTests.cpp`, `tests/dsp/StudioEqTests.cpp`, `tests/engine/ProjectPlayerTests.cpp`, `tests/model/SignalChainsTests.cpp` — added 6 new unit tests covering all P0 fixes.

### 4.2 PR #116 — Speaker Output Guard (`ed6e703`, `ADR-0122`, 15 files: `+444 / -17`)

- **ADDED (3 files):**
  - `src/dsp/include/ms/dsp/OutputGuard.h` (`53` lines) — `dsp::OutputGuard` (`ceiling = 1.0f`, `runawayLevel = 15.848932f`, `fadeOut = 2 ms`, `hold = 0.5 s`, `fadeIn = 50 ms`).
  - `src/dsp/src/OutputGuard.cpp` (`104` lines) — IEEE-754 bit-level `notFinite()`, zero-alloc two-pass guard, atomic `tripCount` & `muted`.
  - `tests/dsp/OutputGuardTests.cpp` (`166` lines) — 4 test cases (0 dBFS bit-transparency, hot clamp, NaN/Inf/+60 dBFS trip/fade/hold/recovery/retrip, odd channel layouts).
- **MODIFIED (12 files):**
  - `docs/DECISIONS.md` — resolved rebase conflict and renumbered to `ADR-0122`.
  - `src/dsp/CMakeLists.txt`, `tests/CMakeLists.txt` — registered `OutputGuard.cpp` and `OutputGuardTests.cpp`.
  - `src/engine-api/include/ms/engine/AudioEngine.h`, `src/engine-juce/include/ms/engine/JuceAudioEngine.h` — exposed `outputGuardTrips()`.
  - `src/engine-juce/include/ms/engine/EngineProcessor.h`, `src/engine-juce/src/EngineProcessor.cpp` — runs `guard.process()` at step 5 before output meters; `outputGuardTrips()` returns `guard.trips() + player.outputFaults()`.
  - `src/engine-juce/include/ms/engine/ProjectPlayer.h`, `src/engine-juce/src/project/ProjectPlayer.cpp` — added atomic `outputFaults()` episode counter, aligned clamp ceiling to `15.8489f` (`<= OutputGuard::runawayLevel`) to prevent double-counting.
  - `src/app/views/TransportBar.h`, `src/app/views/TransportBar.cpp` — red `"Guard"` status mark (30 s hold) + trip count/timestamp tooltip beside CPU meter.
  - `tests/engine/EngineProcessorTests.cpp` — added `The output guard keeps broken audio from the speakers (ADR-0122)`.

### 4.3 PR #118 — `MrToneEq` (`d4539b7`, `ADR-0123`, 20 files: 6 added, 14 modified)

- **ADDED (6 new files, untracked in `qa-2026-12-10/repo`):**
  - `src/dsp/src/Oversampler4.h` (`84` lines) — **refactored/extracted** `detail::Oversampler4` (65-tap linear-phase Blackman-windowed sinc, 4× up/down, 16-sample latency) out of `Effects.cpp` into a reusable shared DSP header.
  - `src/dsp/include/ms/dsp/MrToneEq.h` (`25` lines) — public namespace `ms::dsp::mrToneEq` (6 stable param indices: `lowGain`, `lowFreq`, `highFreq`, `highGain`, `input`, `output`; `shelfMagnitudeDb()`, `specs()`, `create()`).
  - `src/dsp/src/MrToneEq.cpp` (`310` lines) — stereo transformer-balanced active Baxandall EQ running 4× oversampled (`Input transformer → Glide IN drive → 1st-order Baxandall low/high shelves → Output transformer w/ bounded asymmetry & 5 Hz DC block → inverse IN compensation → 4× downsample → clean OUT trim`).
  - `src/app/views/MrToneEqView.h` (`73` lines) & `src/app/views/MrToneEqView.cpp` (`452` lines) — horizontal rack custom editor (`640 × 180` logical base), `POWER` bypass pill, `Presets` button, 6 `ui::Knob` controls, aspect-locked `50%–200%` bottom-right corner resize handle, live zoom badge, quick-scale context menu, `docs/DESIGN.md` tokens across all themes.
  - `tests/dsp/MrToneEqTests.cpp` (`246` lines) — 5 Catch2 test cases (`2,113` assertions, all passing: catalogue/presets, 0 dB flatness & 16-sample latency, `±16 dB` Baxandall symmetry & uncramped highs, gain-compensated `IN` drive vs clean `OUT`, extreme drive & NaN safety).
- **MODIFIED (14 tracked files):**
  - `docs/DECISIONS.md` — added `ADR-0123`.
  - `src/dsp/CMakeLists.txt` — added `src/MrToneEq.cpp` to `ms_dsp`.
  - `src/dsp/include/ms/dsp/Effects.h` — added `EffectType::mrToneEq` (`"mrToneEq"`, `"MrTone EQ"`).
  - `src/dsp/src/Effects.cpp` — removed inline `Oversampler4` (now `#include "Oversampler4.h"`), wired `EffectType::mrToneEq` into `toString`, `effectTypeFromString`, `paramSpecs`, `createEffect`.
  - `src/dsp/src/BuiltInPresets.cpp` — added 6 built-in presets (`Master air & weight`, `Warm mix bus`, `Vocal silk & body`, `Bass transformer weight`, `Drum bus punch & iron`, `Transformer colour only`).
  - `src/model/include/ms/model/Project.h` — added `float windowScale = 0.0f;` (`0.5..2.0`, `0 = default`) to `model::Effect`.
  - `src/app/ProjectFile.cpp` — serialized/deserialized optional `windowScale` in `.mssong` JSON (omitted when default for backward compatibility, clamped on load).
  - `src/app/SetupSettings.h` — added `setup::key::mrToneDefaultScale` for user-preferred default editor zoom.
  - `src/app/CMakeLists.txt` — added `views/MrToneEqView.cpp` to `MusicStudio`.
  - `src/app/views/EffectEditor.h`, `src/app/views/EffectEditor.cpp` — wired `MrToneEqView` custom editor creation, per-instance `windowScale` sizing/persistence, and resize callback.
  - `tests/CMakeLists.txt` — added `dsp/MrToneEqTests.cpp` to `ms_dsp_tests`.
  - `tests/app/ProjectFileTests.cpp` — added `Effect windowScale round-trips, omits default, and clamps out-of-range values (ADR-0123)`.
  - `tests/model/RoutingTests.cpp` — added `Duplicating an effect preserves its editor windowScale (ADR-0123)`.

### 4.4 PR #119 — Audit P1-A: Sidechain PDC & De-Clicking (`4a3dafe`, `ADR-0126`, 8 files modified)

- **MODIFIED (8 files):**
  - `src/model/include/ms/model/Routing.h`, `src/model/src/Routing.cpp` — added `DelayCompensation::sidechainDelay` and optional `effectLatencies` parameter to `routing::delayCompensation()`; computes per-slot `upstreamAt(c, slotIdx)`, aligns slower keys by raising `arrival[c]`, computes `sidechainDelay[c][k]` for faster keys, and fixes Master (`c == 0`) sidechain eligibility.
  - `src/engine-juce/include/ms/engine/ProjectPlayer.h`, `src/engine-juce/src/project/ProjectPlayer.cpp` — added `sidechainScratch`, `bypassScratch`, `smoothedPreFader`, `loopXfade`, `EffectSlot::{modelIndex, bypassed, sidechainDelay, sidechainLine}`, `ChannelState::{inputDelay, inputLine}`, and `EffectRuntime::{bypassed, bypassMix, bypassPrimed}`; wired `inputLine` between direct-source rendering and bus summing, `sidechainLine` for both built-in and hosted plugin sidechains, ~5 ms bypass crossfade, ~5 ms pre-fader send mute ramp, and ~3 ms equal-sum transport loop-wrap crossfade.
  - `tests/model/RoutingTests.cpp` — added `Sidechain delay compensation aligns faster and slower keys (ADR-0126)` (4 sections: upstream target latency, slower key, Master sidechain, bypassed slot).
  - `tests/engine/ProjectPlayerTests.cpp` — added `Sidechain delay compensation aligns a keyed compressor behind linear-phase inserts (ADR-0126)` (both directions) and `Bypass toggling, pre-fader mute, and transport loop wraps are click-free (ADR-0126)` (3 sections).
  - `docs/DECISIONS.md` — added `ADR-0126`.
  - `docs/HANDOFF.md` — updated through PR `#119`.

### 4.5 PR #120 — Audit P1-B: DSP Quality Polish & Remaining Parameter Smoothing (`552e166`, `ADR-0127`, 10 files modified)

- **MODIFIED (10 files):**
  - `src/dsp/src/Effects.cpp` — extended `Glide` to `Compressor::mix`, `Limiter::{ceiling, gain}`, `Reverb::{mix, width}`, `Delay::{mix, feedback}`, `Chorus::mix`, `Filter::mix`, `Phaser::{mix, feedback}`, `PitchShift::mix`, `TransientShaper::{output, mix}`, and `SoftClipper::ceiling`; added `Oversampler4` 4× oversampling (`16` smp APDC, `"oversample"` param defaulting ON) to `Saturator`; added O(1) running moving-average lookahead attack ramp (`1.5 ms`, zero extra latency, drift-corrected sum) to `Limiter`.
  - `src/dsp/src/Space.cpp` — extended `Glide` to `Space::{mix, width}` and `Echo::{mix, width, feedback, drive}`; scaled `Space` Spring chirp allpass buffers/taps by `sampleRate / 48000.0`; scaled `Echo` Lo-fi hold stride by `lround(sampleRate / 12000.0)`; added 5 Hz 1-pole DC blocker inside `Echo`'s feedback loop.
  - `src/dsp/src/LinearPhase.h`, `src/dsp/src/StudioEq.cpp` — split `LinearPhaseFir` into pure `computePartitions()` + fast `installPartitions()` and added shared background `FirWorker` with lock-free atomic `AsyncFirJob` handshake so live linear-phase EQ edits run off the audio thread (`0.96 ms → 0.05 ms`).
  - `src/engine-juce/src/project/ProjectPlayer.cpp` — added 32-sample sub-block slicing when active automation lanes are present (`!snap->automation.empty()`).
  - `tests/dsp/DspTests.cpp`, `tests/dsp/SpaceTests.cpp`, `tests/dsp/StudioEqTests.cpp` — added 5 new Catch2 test cases (`Saturator 4× OS`, `Limiter smooth lookahead ramp`, `Compressor mix glide`, `Space/Echo glide + DC block + 96/192 kHz`, and `[threads]` off-audio-thread linear-phase FIR redesign).
  - `docs/DECISIONS.md` — added `ADR-0127`.
  - `docs/HANDOFF.md` — updated through PR `#120` with full measured real-stem progression.

### 4.6 PR #121 — Audit P1-C: Mixing, Session Portability, COW State & CI Gate (`15b67d1`, `ADR-0128`, 11 files: 1 added, 10 modified)

- **ADDED (1 file):**
  - `tests/engine/AudioFidelityRegressionTests.cpp` — automated CI Audio-Fidelity Regression Gate registered under `ms_engine_tests` (runs on Linux, Windows, macOS, and ASan+UBSan CI): 4-stem unity null `< -120 dBFS` (Cubic & Sinc), parallel Linear-Phase (`4,352` smp `< -120 dBFS`) & 4× OS (`16` smp `< -96 dBFS`) PDC null, all 4 pan-law curves, and non-destructive VCA scaling/stacking/mute/send preservation.
- **MODIFIED (10 files):**
  - `src/model/include/ms/model/Project.h`, `src/model/src/Project.cpp` — added `model::SharedBlob` (COW `std::shared_ptr<const std::string>`) for `Instrument::pluginState` and `Effect::pluginState`, `enum class PanLaw` (`linear0dB`, `constantPower3dB`, `compensated4_5dB`, `equalGain6dB`) + `panLawGains()`, and `model::Vca` + `Project::{panLaw, vcas, addVca, findVca, removeVca, vcaGainForChannel, vcaMutesChannel}`.
  - `src/engine-juce/src/project/ProjectPlayer.cpp` — applied `snap->panLaw` to channels `c >= 1` and rack instruments (keeping Master `c == 0` on `linear0dB` balance), applied `vcaGain` + VCA mute to post-fader mix & post-fader sends without mutating member faders/automation/pre-fader sends, and updated `capturePluginStates()` for `SharedBlob`.
  - `src/app/ProjectFile.cpp`, `src/app/ProjectPackages.cpp` — serialized/deserialized `"panLaw"` and `"vcas"`, relativized folder-local media paths on `saveProject()` and resolved them on `loadProject()`, and stopped `unzipProject()` from hardcoding local absolute paths into unpacked `.mssong` files.
  - `tests/CMakeLists.txt`, `tests/app/ProjectFileTests.cpp`, `tests/app/ProjectPackagesTests.cpp` — registered `AudioFidelityRegressionTests.cpp` and added PanLaw/VCA JSON round-trip, `SharedBlob` COW detachment, portable folder relocation, and portable unzip tests.
  - `docs/DECISIONS.md` — added `ADR-0128`.
  - `docs/HANDOFF.md` — updated through PR `#121` with full Audit Phase P1 completion scorecard.

### 4.7 PR #122 — Milestone 3: Clip & Waveform Polish (`36d9171`, `ADR-0129`, 16 files modified)

- **MODIFIED (16 files):**
  - `src/engine-juce/include/ms/engine/ProjectPlayer.h`, `src/engine-juce/src/project/ProjectPlayer.cpp`, `src/engine-juce/src/project/DiskAudio.cpp` — replaced 8-byte mono `peaks` with compact 3-byte `AudioAsset::PeakStats` per channel (`channelPeaks[0/1]`: `lo`, `hi`, `rms` + `> 0 dBFS` overload flag) across both RAM and disk-streamed decode (`-25%` peak RAM on stereo stems).
  - `src/model/include/ms/model/Palette.h`, `src/model/src/Palette.cpp`, `src/app/Theme.h`, `src/app/Theme.cpp` — added `model::palette::textOn()` and `ui::textOnColour()` (`>= 4.58:1` WCAG 2.2 AA ink across all clip colours and looks).
  - `src/app/views/ViewUtils.h`, `src/app/views/ViewUtils.cpp`, `src/app/views/AudioEditorView.cpp` — added `WaveformOptions` and upgraded `drawWaveform()` with `g.getClipBounds()` viewport culling, 3-tier zoom precision (peaks+RMS → exact samples → smooth sample polyline + dots), stereo L/R split (`>= 42 px`), live gain/fade/crossfade envelope shaping, `danger` overload caps, theme-aware contrast, and dashed loop seams.
  - `src/app/views/ArrangementView.cpp` — added horizontal on-clip gain line (`gainLineY`, `drawGainLine`, hit-test & double-click reset), hover-revealed fade handles (`hoverClipId`, `hoverFade`, `hoverGain`) + right-click `showFadeMenu()`, floating drag readout pills (`drawDragReadout`), equal-power overlap X-crossfade overlays (`drawTrackCrossfades`), WCAG adaptive clip header ink, and `accent` selection outlines.
  - `tests/model/PaletteTests.cpp`, `tests/engine/ProjectPlayerTests.cpp` — added WCAG 4.5:1 full-palette ink test and RAM + disk-streamed asymmetric stereo `PeakStats` test.
  - `docs/DECISIONS.md`, `docs/DESIGN.md`, `docs/HANDOFF.md` — added `ADR-0129`, closed `DESIGN.md` Known Gap #1, and documented Milestone 3.

### 4.8 PR #123 — Milestone 4: Guitar Fretboard (`e0b1b75`, `ADR-0130`, 16 files: 5 added, 11 modified)

- **ADDED (5 files):**
  - `src/model/include/ms/model/Fretboard.h`, `src/model/src/Fretboard.cpp` — pure C++20 fretboard theory engine (10 built-in tunings, capo `0..12`, key-aware note/degree spelling, `findPositions`, `bestPosition`, `assignPositions`, 4-finger playable `chordVoicings` solver, and `strumNotes` generator).
  - `src/app/views/FretboardView.h`, `src/app/views/FretboardView.cpp` — interactive 24-fret neck dock view (`Guitar`) with tuning/capo/label/scale/write/step/strum controls, Chord Lane sync + manual chord lookup + voicing chips, live 30 Hz playback note display, click-to-play & drag-to-strum audition, right-click custom chord grip builder, and 1-undo-step pattern writing.
  - `tests/model/FretboardTests.cpp` — 4 Catch2 suites validating all 10 tunings, capo/spelling, distinct-string assignment, open/barre/capo/ukulele/ChordSymbol voicings, and down/up/block strum stagger.
- **MODIFIED (11 files):**
  - `src/model/CMakeLists.txt`, `src/app/CMakeLists.txt`, `tests/CMakeLists.txt` — registered `Fretboard.cpp`, `FretboardView.cpp`, and `FretboardTests.cpp`.
  - `src/app/ui/Widgets.h`, `src/app/ui/Widgets.cpp` — added `ui::icons::fretboard()`.
  - `src/app/views/ViewUtils.h` — widened `dockTabsWidthFull` (`730 → 795`), `dockTabsWidthCompact` (`430 → 468`), `dockTabsCompactBelow` (`1200 → 1280`) for 11 dock tabs.
  - `src/app/MainComponent.h`, `src/app/MainComponent.cpp` — wired `Dock::fretboard` (`Guitar`), `View > Guitar fretboard`, guide routing, and `102-guitar-fretboard-{studio-night,paper-atelier}.png` headless screenshot scenes.
  - `docs/DECISIONS.md`, `docs/DESIGN.md`, `docs/HANDOFF.md` — added `ADR-0130`, documented Guitar fretboard design spec, and updated handoff runbook.

### 4.9 PR #124 — Milestone 5A: Parametric Rhythm & Groove Pattern Engine (`c2935c5`, `ADR-0131`, 7 files: 3 added, 4 modified)

- **ADDED (3 files):**
  - `src/model/include/ms/model/RhythmEngine.h`, `src/model/src/RhythmEngine.cpp` — pure C++20 parametric rhythm engine: Bjorklund `euclidean()`, 8 production styles, deterministic SplitMix64 humanization, turnaround fills, `extractBassSlots()` & `extractCompSlots()`, locked-voice `applyToProject()`, and isolated `makeAuditionCopy()`.
  - `tests/model/RhythmEngineTests.cpp` — 4 Catch2 suites covering Euclidean patterns, all 8 styles determinism/density/turnaround fills, bass & comping slot bounds, locked-voice application, and audition isolation.
- **MODIFIED (4 files):**
  - `src/model/CMakeLists.txt`, `tests/CMakeLists.txt` — registered `RhythmEngine.cpp` and `RhythmEngineTests.cpp`.
  - `docs/DECISIONS.md`, `docs/HANDOFF.md` — added `ADR-0131` and updated handoff runbook.

### 4.10 PR #125 — Milestone 5B: Harmonic & Multi-Part Song Starter (`ae2a734`, `ADR-0132`, 7 files: 3 added, 4 modified)

- **ADDED (3 files):**
  - `src/model/include/ms/model/SongStarter.h`, `src/model/src/SongStarter.cpp` — pure C++20 `ms::model::starter` engine: style-matched major/minor chord progressions across all 8 styles, pocket-locked bassline, Keys/Guitar-strum/Pad comping, optional in-key melodic motif, per-part locks (`Chords`/`Drums`/`Bass`/`Comp`/`Melody`), locked-chord regeneration (`generateForProject`), role-tagged instrument reuse, single-edit `applyToProject()`, and isolated `makeAuditionCopy()`.
  - `tests/model/SongStarterTests.cpp` — 4 Catch2 suites (`8,977` assertions) verifying determinism & musical bounds across all 8 styles × 4 modes, Keys/Guitar/Pad comp modes & 1/2/4/8-bar spans, per-part locks + locked-chord regeneration + instrument reuse, and isolated audition copies.
- **MODIFIED (4 files):**
  - `src/model/CMakeLists.txt`, `tests/CMakeLists.txt` — registered `SongStarter.cpp` and `SongStarterTests.cpp`.
  - `docs/DECISIONS.md`, `docs/HANDOFF.md` — added `ADR-0132` and updated handoff runbook.

### 4.11 PR #126 — Milestone 5C: Interactive Starter & Rhythm Panel UI (`7eb062d`, `ADR-0133`, 11 files: 2 added, 9 modified)

- **ADDED (2 files):**
  - `src/app/views/RhythmStarterView.h`, `src/app/views/RhythmStarterView.cpp` — self-contained `Starter` dock tab driving `ms::model::rhythm` & `ms::model::starter` with Style/Key/Mode/BPM/Bars/Comp selectors, 6 rotary feel knobs, 5 `warning`-tinted per-part lock toggles, multi-lane visual `PreviewCanvas` (degree-coloured chord cards, velocity drum step grid, Bass/Comp/Melody piano-roll lanes), isolated Listen/Stop audition, and 1-undo-step `Apply to song` + `autoChainNewChannels()`.
- **MODIFIED (9 files):**
  - `src/app/ui/Widgets.h`, `src/app/ui/Widgets.cpp` — added `ui::icons::starter()`.
  - `src/app/views/ViewUtils.h` — widened `dockTabsWidthFull` (`795 → 865`), `dockTabsWidthCompact` (`468 → 510`), `dockTabsCompactBelow` (`1280 → 1360`) for 12 dock tabs.
  - `src/app/CMakeLists.txt` — registered `views/RhythmStarterView.cpp`.
  - `src/app/MainComponent.h`, `src/app/MainComponent.cpp` — wired `Dock::starter` (`Starter`, `dockCount = 12`), `View > Song starter & rhythm`, guide aliases, and `103-rhythm-starter-{studio-night,paper-atelier}.png` headless screenshot scenes.
  - `docs/DECISIONS.md`, `docs/DESIGN.md`, `docs/HANDOFF.md` — added `ADR-0133`, documented Starter panel design spec, and updated handoff runbook.

### 4.12 Milestone 5D — Variation, Arrangement Builder & Section Transitions (`ADR-0134`, 8 files modified)

- **MODIFIED (8 files):**
  - `src/model/include/ms/model/SongStarter.h`, `src/model/src/SongStarter.cpp` — added `ArrangementForm` (`popStandard`, `clubBuild`, `compactSketch`), `SectionPlan`, `arrangementFormName()`, `arrangementTemplate()`, `arrangementTotalBars()`, `ArrangementOptions`, `ArrangementResult`, and `buildArrangement()` (per-section energy/density ramps, hats-only Intro/Bridge/Outro drop-outs, contrasting Pre-Chorus/Bridge/Breakdown chord progressions, bar-end transition drum fills, dedicated part tracks, Chord Lane harmonic arc, and named section markers in one edit).
  - `src/app/views/RhythmStarterView.h`, `src/app/views/RhythmStarterView.cpp` — added `ARRANGEMENT FORM` selector and top-bar `Build arrangement` button (1-undo-step + `autoChainNewChannels()` + Song-mode switch).
  - `tests/model/SongStarterTests.cpp` — added 2 Catch2 suites validating all 3 arrangement forms, exact cumulative bar markers, drop-out discipline, `includeMelody=false`, `startBeat` offsets, and locked-chord preservation.
  - `docs/DECISIONS.md`, `docs/DESIGN.md`, `docs/HANDOFF.md` — added `ADR-0134`, updated Starter design spec, and updated handoff runbook.

---

## 5. Verification & Test Scorecard

### 5.1 Real-Stem Audio Fidelity Progression (`D:\Users\daniel\OneDrive\Personal\0_Singles\213_Door Half-Open\Stems` — Strictly Read-Only)
| Metric | Baseline (`b487466`) | After PR `#120` (`552e166`) | After PR 2C (`ADR-0128`) | Status |
|---|---:|---:|---:|---|
| 9-Stem 32-bit Float Unity Null (Max) | `-42.60 dBFS` | `-126.99 dBFS` | **`-126.99 dBFS`** (`LastSmpDiff -155.51`) | **PASS** |
| 48→48 kHz `Resampling::sinc` Unity Null | `-50.72 dBFS` | `-240.00 dBFS` | **`-240.00 dBFS`** (bit-exact) | **PASS** |
| Parallel Linear-Phase EQ PDC (`4,352` smp) | `-144.49 dBFS` | `-144.49 dBFS` | **`-144.49 dBFS`** | **PASS** |
| Sidechain PDC (`LinPhase EQ → SC Comp`) | `-4,374 smp` (`-91.1 ms`) | `-11 smp` (`-0.23 ms`) | **`-11 smp` (`-0.23 ms`)** | **PASS** |
| FX Bypass / Pre-Fader Mute / Loop-Wrap Clicks | `-2.57` / `-12.08` / `-25.01 dBFS` | `-40.17` / `-51.30` / `-54.18 dBFS` | **`-40.17` / `-51.30` / `-54.18 dBFS`** | **PASS** |
| Zipper — `SpaceReverb::mix` / `Compressor::mix` | `+8.09` / `+3.67 dB` | `-0.23` / `-0.06 dB` | **`-0.23` / `-0.06 dB`** | **PASS (P1.3)** |
| `Saturator` 12 dB Aliasing (`18 kHz` / `2 kHz`) | `-12.07` / `-21.13 dBFS` | `-88.15` / `-87.68 dBFS` | **`-88.15` / `-87.68 dBFS`** | **PASS (P1.4)** |
| `StudioEQ` Linear-Phase Redesign Spike (`256` buf) | `0.96 ms` | `0.05 ms` | **`0.05 ms`** (`19.2×` faster) | **PASS (P1.4)** |
| `Limiter` Lookahead Pre-Burst Step (`DspTests`) | `-11 dBFS` (`~0.28`) | `< -42 dBFS` (`-0.96 dBTP`) | **`< -42 dBFS` (`< 0.008`, `-0.96 dBTP`)** | **PASS (P1.4)** |
| Selectable Pan Laws (9-stem center delta) | `0 dB` only | `0 dB` only | **`-3.01` / `-4.52` / `-6.02 dB`** (exact) | **PASS (P1.5)** |
| Non-Destructive VCA (`0.5` on all 9 stems) | N/A | N/A | **`-6.02 dB`** (exact, faders untouched) | **PASS (P1.5)** |
| `FET +24 dB, compress=OFF, col=1` | `+18.73 dBFS`, DC `+1.45e-2` | `-3.42 dBFS`, DC `6.22e-5` | **`-3.42 dBFS`, DC `6.22e-5`** | **PASS** |
| `NaN` Injection (`1 NaN → StudioEQ`) | `502 / 512` NaNs | `0 / 512` NaNs | **`0 / 512` NaNs** | **PASS** |
| 9-Stem Memory (`inRAM` / `streamedFromDisk`) | ~`508 MB` RAM | `1.89 MB` / `482.92 MB` | **`1.89 MB` / `482.92 MB`** (`0` leaked `.f32`) | **PASS** |
| RT Playback (`buf=256` / `512`) | `0` xruns | `0` xruns | **`0` xruns (`21.98%` avg / `30.05%` peak @ 256 buf)** | **PASS** |

### 4.13 Pre-P2 Third-Party Plugins Manager (`ADR-0149`, `feat/prep2-third-party-plugins`)

- **ADDED (7 files):**
  - `src/engine-juce/include/ms/engine/PluginPolicy.h`, `src/engine-juce/src/plugins/PluginPolicy.cpp` — durable `<appData>/Music Studio/plugin-policy.json` store with independent `hidden`/`disabled`/`quarantined` flags, quarantine reason & timestamp metadata, virtual collections, atomic writes, `.corrupt.bak` recovery, and immutable `PluginLoadPolicy` snapshot.
  - `src/engine-juce/include/ms/engine/PluginLoadMarker.h`, `src/engine-juce/src/plugins/PluginLoadMarker.cpp` — durable `<appData>/Music Studio/plugin-load-active.json` RAII guard around live `load`/`restoreState`/`prepare`/`editor` stages.
  - `src/app/views/ThirdPartyPluginsPage.h`, `src/app/views/ThirdPartyPluginsPage.cpp` — dedicated `Setup > Third-party plugins` UI with 4 sub-views (**Plugins**, **Scan & Paths**, **Collections**, **Quarantine**), responsive across `900×640` and `760×520` in all looks.
  - `tests/engine/PluginManagerTests.cpp` — Catch2 suites covering `TP03`–`TP08` (`ProbeOutcome`, `.aaxplugin` detected-only, offline/truncated discovery, independent flags & collections, `PluginLoadMarker`, `ProjectPlayer` Safe Recovery & state preservation).
- **MODIFIED (24 files):**
  - `src/engine-api/include/ms/engine/AudioEngine.h`, `JucePluginHost.cpp`, `ClapPluginHost.cpp` — populated `PluginInfo::stableId` and `category`.
  - `PluginCatalog.h/.cpp` — typed `ProbeOutcome`, `PlatformFormatCapability`, `.aaxplugin` detected-only (never probed), `discoverPluginFiles()`, and non-destructive `reconcilePresence()`.
  - `ProjectPlayer.h/.cpp`, `TrackFreeze.h/.cpp`, `Export.h/.cpp`, `ExportDialog.cpp` — unified `PluginLoadPolicy` gate across live playback, offline export, and track freeze; pre-export skipped-plugin confirmation warning.
  - `Studio.h/.cpp`, `SetupSettings.h`, `BrowserLibrary.cpp`, `MainComponent.h/.cpp` — startup crash marker auto-quarantine, Safe Song Recovery mode (`File > Open without third-party plugins...` + top banner), isolated single-plugin retest, per-folder scan, cache reset, atomic `browser.json` save, `Setup > Third-party plugins...` menu item, and headless screenshot `31b-setup-third-party-plugins.png`.
  - `SetupWindow.h/.cpp`, `BrowserPanel.h/.cpp`, `PluginPicker.cpp`, `EffectPicker.h/.cpp`, `InstrumentPicker.cpp`, `MidiImportDialog.cpp`, `ViewUtils.h/.cpp`, `FloatingStrip.cpp`, `MixerView.cpp`, `RoutingView.cpp`, `AssistantPanel.cpp` — rail navigation, `Files` page summary + shortcut, compact `Browser > Plugins` collection filter + `Manage...` shortcut, and unified policy filtering across all 8 insertion surfaces.
  - `docs/DECISIONS.md`, `docs/HANDOFF.md` — recorded `ADR-0149` and updated runbook.

### 4.14 Pre-P2 Plugin Removal Addendum (`ADR-0149`) & Mr Vocal PitchTune Stages A–C (`ADR-0150`, PR `#144`)

- **ADDED (8 files):**
  - `src/engine-juce/include/ms/engine/PluginRemoval.h`, `src/engine-juce/src/plugins/PluginRemoval.cpp` — safe third-party Uninstall guidance, Recycle Bin / Trash standalone deletion, catalog-entry removal, shared-suite detection, built-in protection, and removal history (`R1`–`R8`).
  - `src/dsp/include/ms/dsp/VocalPitchEditor.h`, `src/dsp/src/VocalPitchEditor.cpp` — pure C++20 offline monophonic vocal analyzer, single-pass pitch+timing PSOLA renderer, cepstral STFT formant warper, per-note gain & independent sibilance/breath trims, and Krumhansl-Schmuckler key suggestion.
  - `src/app/views/VocalPitchEditorView.h`, `src/app/views/VocalPitchEditorView.cpp` — expandable resizable native Note Editor (`1080×660`) with rebuildable analysis cache, timing edge handles, per-note/vocal-polish inspector, Audio-to-MIDI menu, non-destructive key suggestion, and `Original | Edited | Edited + Live` hybrid audition bar.
  - `tests/dsp/VocalPitchEditorTests.cpp`, `tests/app/VocalPitchTuneTests.cpp` — automated `VP01`, `VP06`–`VP08`, `VP11`–`VP20` verification suites.
- **MODIFIED:** `Scales.h/.cpp`, `Project.h/.cpp`, `Files.cpp`, `PitchDetector.h/.cpp`, `MrAutoPitch.h/.cpp`, `Effects.cpp`, `BuiltInPresets.cpp`, `ProjectPlayer.h/.cpp`, `ProjectFile.cpp`, `MidiExport.h/.cpp`, `Studio.h/.cpp`, `EffectPresets.cpp`, `EffectPresetView.h/.cpp`, `MrAutoPitchView.h/.cpp`, `ArrangementView.cpp`, `AudioEditorView.cpp`, `MainComponent.cpp`, `ThirdPartyPluginsPage.h/.cpp`, `PluginCatalog.h/.cpp`, `PluginPolicy.h/.cpp`, `ViewUtils.h/.cpp`, `ExportDialog.h/.cpp`, `tests/dsp/MrAutoPitchTests.cpp`, `tests/engine/PluginManagerTests.cpp`, `docs/DECISIONS.md`, `docs/HANDOFF.md`.

### 4.15 Pre-P2 Factory Preset Banks for All 14 Remaining Built-in Effects (`ADR-0151`, `feat/14-factory-preset-banks`)

- **ADDED (1 file):**
  - `tests/dsp/FactoryPresetBanksTests.cpp` — comprehensive Catch2 suite verifying all 3 batches (`380` new presets across 14 effects) + full `34/34` built-in effect coverage (`526` total factory presets: `503` shared + `23` `Mr Studio EQ`), global ID uniqueness (`526/526`), exact group counts, raw parameter bounds/toggles before clamping, empty pairing/routing, safety invariants, `A -> B -> A` recall, and bit-exact `44.1 kHz` / `48 kHz` DSP equivalence vs manual settings.
- **MODIFIED (6 files):**
  - `src/dsp/src/BuiltInPresets.cpp` — compiled in all `380` new factory presets across Batch 1 (`limiter` 40, `compressor` 40, `eq` 40, `deEsser` 20, `reverb` 40, `delay` 30, `gate` 20), Batch 2 (`saturator` 30, `softClipper` 20, `transientShaper` 20, `chorus` 25, `pitchShift` 20), and Batch 3 (`phaser` 20, `filter` 15), wired into `builtInPresets(EffectType)`.
  - `tests/dsp/DynamicsTests.cpp` — updated obsolete empty-bank assertion on `EffectType::reverb` (`empty()` → `size() == 40`).
  - `tests/app/EffectPresetsTests.cpp` — added user-preset separation test across all 14 newly populated built-in effects.
  - `tests/CMakeLists.txt` — registered `dsp/FactoryPresetBanksTests.cpp` in `ms_dsp_tests`.
  - `src/app/MainComponent.cpp` — added headless screenshot scenes `108-factory-presets-limiter` and `109-factory-presets-reverb` verifying `EffectPresetView` rendering.
  - `docs/DECISIONS.md`, `docs/HANDOFF.md` — recorded `ADR-0151` and updated verification summary.

### 5.2 Automated Test Suites Verified
- **On `origin/main` (`a84a2b8`, PR `#141 · D4 Mr Tape`):** `819 / 819` local `ctest` passed + 7/7 GitHub CI jobs green (`34/34` `"Mr "` built-ins complete).
- **On `feat/prep2-third-party-plugins` (`ADR-0149`):** `MusicStudio` Release built cleanly and full Windows Release `ctest` **`100%` passed (`824 / 824`, `0` failed in `12.72 s`)**.
- **On `origin/main` (`2dd4d3d`, PR `#144 · ADR-0149 Addendum + ADR-0150 Mr Vocal PitchTune Stages A–C`):** `MusicStudio` Release built cleanly, `839 / 839` local `ctest` passed, 7/7 GitHub CI jobs green, and read-only real vocal stem benchmark (`0 Lead Vocals.wav`) verified `5.65%` Live CPU (`768 smp` APDC), `18.8×` RT analysis (`D major` detected at `89.9%` confidence), and `149.0×` RT Stage C render.
- **On `feat/14-factory-preset-banks` (`ADR-0151 · 14 Missing Factory Preset Banks`):** `MusicStudio` Release built cleanly, **`843 / 843` local `ctest` passed** (`834 passed`, `9 optional skipped`, `0` failed in `13.46 s`), `ms_dsp_tests "[presets],[factoryBanks],[dynamics]"` passed **`620,065` assertions in `17` test cases**, and live browser screenshots `108-factory-presets-limiter.png` / `109-factory-presets-reverb.png` verified clean rendering.

### 4.16 Batch A · F01 Vocal Rider (`ADR-0152`, `feat/f01-vocal-rider`)

- **ADDED (11 files):**
  - `src/dsp/include/ms/dsp/VocalRider.h`, `src/dsp/src/VocalRider.cpp` — pure C++20 offline region/phrase vocal rider (`analyzeOffline`, `buildCurve`, `evaluateCurveDb`, `renderPreview`) + zero-latency real-time sidechain built-in effect (`EffectType::mrVocalRider`, `"Mr Vocal Rider"`, `±3 dB` default bounds, pause hold, breath guard, Written Curve vs Real-Time double-application protection).
  - `src/model/include/ms/model/VocalRiderModel.h`, `src/model/src/VocalRiderModel.cpp` — lead-free backing bus discovery (`eligibleBackingBuses`, `isBackingBusLeadFree`), automation overlap detection (`hasExistingAutomationInRange`), and phrase-level non-destructive commit (`commitRiderCurve`).
  - `src/app/VocalRiderOffline.h`, `src/app/VocalRiderOffline.cpp` — offline private-player vocal/backing region renderer & tempo-map curve converters (compiled into `ms_export`).
  - `src/app/views/MrVocalRiderView.h`, `src/app/views/MrVocalRiderView.cpp` — scalable `720×448` (`50%–200%`) native UI with Backing Bus selector, cancellable background `Analyze`, clickable per-phrase `P1 ON/OFF` acceptance pills, reversible `Preview`, conflict-safe `Apply` (`Rider Gain` or `Channel Volume`), 7 controls, Breath Guard, RT Sidechain selector, and live bipolar Ride Meter.
  - `tests/dsp/VocalRiderTests.cpp`, `tests/model/VocalRiderModelTests.cpp`, `tests/app/VocalRiderEndToEndTests.cpp` — deterministic unit, model, and end-to-end audio parity/round-trip suites.
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/dsp/include/ms/dsp/Effects.h`, `src/dsp/src/Effects.cpp`, `src/dsp/src/BuiltInPresets.cpp` (`+6` presets → `532` total across `35/35` effects), `src/model/CMakeLists.txt`, `src/engine-juce/include/ms/engine/ProjectPlayer.h`, `src/engine-juce/src/project/ProjectPlayer.cpp` (`VocalRiderPreview`), `src/app/CMakeLists.txt`, `src/app/SetupSettings.h`, `src/app/Studio.h/.cpp`, `src/app/views/EffectEditor.cpp`, `src/app/views/MixerView.cpp` (`Vocal Rider...` menu entry), `src/app/MainComponent.cpp` (`110-vocal-rider-*` screenshots), `tests/CMakeLists.txt`, `tests/dsp/FactoryPresetBanksTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md`, `docs/HANDOFF.md`.
- **Verified (`feat/f01-vocal-rider` → `main` `9f5e373`, PR `#146`):** `MusicStudio` Release built cleanly, `849 / 849` local `ctest` passed, pre-merge CI `49458012275` (7/7 PASS), post-merge `main` CI `49459388497` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `110-vocal-rider-*` verified.

### 4.17 Batch A · F02 Spectral Repair (`ADR-0153`, `feat/f02-spectral-repair`)

- **ADDED (3 files):**
  - `src/dsp/include/ms/dsp/SpectralRepair.h`, `src/dsp/src/SpectralRepair.cpp` — pure C++20 zoomable log-frequency spectrogram grid generator & reflection-padded 4× sqrt-Hann COLA STFT spectral repair engine (`Attenuate`, `Isolate`, `Removed-Sound`, distinct `Repair by Interpolation`, `Rect` + `Freehand` polygon selections, cosine time/frequency feathering, zero stereo skew, empty/stale rejection, cancellation).
  - `tests/dsp/SpectralRepairTests.cpp` — deterministic multi-rate (`44.1/48/96 kHz`) acceptance suite for whistle attenuation, fundamental preservation, outside invariance, removed-sound complementarity, Isolate, Interpolation Repair, Freehand polygon, first/last sample boundaries, and stale/empty/cancel rejections.
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/app/CMakeLists.txt`, `src/app/AudioEdit.h/.cpp` (`applySpectralRepair`, `editAudioClipSpectral`, `spectralOperationLabel`), `src/app/Studio.h/.cpp` (`Studio::applySpectralRepair`), `src/app/views/AudioEditorView.h/.cpp` (`Spectral` spectrogram mode, frequency axis + Shift+wheel zoom, Rect/Freehand tools, Preview/Removed/Apply/Clear), `src/app/MainComponent.cpp` (`111-spectral-repair-*` screenshots), `tests/CMakeLists.txt`, `tests/app/AudioEditTests.cpp` (copy-on-write + repeated Undo/Redo), `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md`, `docs/HANDOFF.md`.
- **Verified (`feat/f02-spectral-repair` → `main` `943f9a3`, PR `#147`):** `MusicStudio` Release built cleanly, `852 / 852` local `ctest` passed, pre-merge CI `49462573842` (7/7 PASS), post-merge `main` CI `49463635092` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `111-spectral-repair-*` verified.

### 4.18 Batch A · F03 Harmony Builder (`ADR-0154`, `feat/f03-harmony-builder`)

- **ADDED (8 files):**
  - `src/model/include/ms/model/VocalHarmony.h`, `src/model/src/VocalHarmony.cpp` — pure C++20 key- & chord-aware 1..4-voice harmony planner reusing `ms::model::scale` & `ms::model::harmony`, splitting held notes across `Project::chords` boundaries (`E4` over `C → Am` → `G4 → A4`), reporting explicit fallback banners when key or chords are missing (never inventing C major), skipping ambiguous pitch/sibilants/silence, supporting chorus-only ranges and deterministic micro-timing.
  - `src/app/VocalHarmonyService.h`, `src/app/VocalHarmonyService.cpp` — reusable service sharing `ms::dsp::analyzeVocalMono()` & `ms::dsp::renderVocalPitchEdits()` (no second pitch corrector), generating editable MIDI guide tracks (Step 1) and repeatable 32-bit float backing vocal tracks + mixer channels (Step 2) while leaving original lead & PitchTune edits untouched.
  - `src/app/views/VocalHarmonyView.h`, `src/app/views/VocalHarmonyView.cpp` — resizable `940×590` companion window with live Song Info key sync, fallback banner, chord-lane + 4-voice preview canvas, and 4 independent voice control rows.
  - `tests/model/VocalHarmonyTests.cpp`, `tests/app/VocalHarmonyServiceTests.cpp` — deterministic unit and end-to-end MIDI/audio/repeatability suites.
- **MODIFIED:** `src/model/CMakeLists.txt`, `src/app/CMakeLists.txt`, `src/app/Studio.h`, `src/app/MainComponent.cpp` (hook wiring + `112-harmony-builder-*` screenshots), `src/app/views/VocalPitchEditorView.h/.cpp` (`Harmony Builder...` button), `src/app/views/AudioEditorView.cpp` (`Clip > Harmony Builder...`), `src/app/views/ArrangementView.cpp` (audio clip menu `Harmony Builder...`), `tests/CMakeLists.txt`, `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md`, `docs/HANDOFF.md`.
- **Verified (`feat/f03-harmony-builder` → `main` `f2c0936`, PR `#148`):** `MusicStudio` Release built cleanly, `857 / 857` local `ctest` passed, pre-merge CI `49466092158` (7/7 PASS), post-merge `main` CI `49468031420` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `112-harmony-builder-*` verified.

### 4.19 Batch A · F04 Room Tail Reduction — Mr DeReverb (`ADR-0155`, `feat/f04-room-tail-reduction`)

- **ADDED (3 files):**
  - `src/dsp/include/ms/dsp/DeReverb.h`, `src/dsp/src/DeReverb.cpp` — pure C++20 post-syllable per-band RT60 decay estimator & conservative 4× sqrt-Hann COLA STFT room-tail reducer (never uses stationary noise profiling; leaves dry/uncertain material untouched by default; protects direct attacks, soft consonants, and held vowels; exact `processed + removed == dry` delta synthesis; clean clipped/boundary handling).
  - `tests/dsp/DeReverbTests.cpp` — deterministic multi-rate (`44.1 / 48 / 96 kHz`) acceptance suite (`369,651` assertions).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/app/AudioEdit.h/.cpp` (`applyDeReverb`, `editAudioClipDeReverb`, `deReverbOperationLabel`), `src/app/Studio.h/.cpp` (`Studio::applyDeReverb`), `src/app/views/AudioEditorView.h/.cpp` (`DeReverb` panel toggle, `Process > Mr DeReverb...`, decay estimate badge, Reduction/Dry Blend/Estimate/Preview/Removed/Apply), `src/app/MainComponent.cpp` (`113-dereverb-*` screenshots), `tests/CMakeLists.txt`, `tests/app/AudioEditTests.cpp` (copy-on-write + repeated Undo/Redo), `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md`, `docs/HANDOFF.md`.
- **Verified (`feat/f04-room-tail-reduction` → `main` `187082c`, PR `#149`):** `MusicStudio` Release built cleanly, `861 / 861` local `ctest` passed, pre-merge CI `49469728523` (7/7 PASS), post-merge `main` CI `49470861523` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `113-dereverb-*` verified.

### 4.20 Batch A · F05 Mouth Click and Plosive Repair (`ADR-0156`, `feat/f05-mouth-click-plosive`)

- **ADDED (3 files):**
  - `src/dsp/include/ms/dsp/MouthRepair.h`, `src/dsp/src/MouthRepair.cpp` — pure C++20 separate mouth-click & P/B plosive detector (preserving breaths, `'T'` sounds, and pick attacks by default) + localized Hermite click interpolation & zero-phase LF plosive repair engine (leaving rejected events & outside samples bit-identical, exact `dry - processed` removed audition, cooperative cancellation).
  - `tests/dsp/MouthRepairTests.cpp` — deterministic FP/FN acceptance suite (`3,609` assertions: `0` FN, `0` FP across clicks, P/B plosives, T bursts, breaths, guitar pick attacks, and clean vowels; rejected events untouched; `< 1e-6` removed delta).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/app/AudioEdit.h/.cpp` (`applyMouthRepair`, `editAudioClipMouthRepair`, `mouthRepairOperationLabel`), `src/app/Studio.h/.cpp` (`Studio::applyMouthRepair` with 1-step Undo across the accepted group), `src/app/views/AudioEditorView.h/.cpp` (`Mouth` review bar, separate cyan `CLK` & amber `PLO` waveform markers, `Scan`/`Prev`/`Next`/`Skip`/`Accept`/`Preview`/`Removed`/`Apply One`/`Apply (N)`), `src/app/MainComponent.cpp` (`114-mouth-repair-*` screenshots), `tests/CMakeLists.txt`, `tests/app/AudioEditTests.cpp` (reviewed group commit + 1-step Undo), `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md`, `docs/HANDOFF.md`.
- **Verified (`feat/f05-mouth-click-plosive` → `main` `ff22253`, PR `#150`):** `MusicStudio` Release built cleanly, `864 / 864` local `ctest` passed, pre-merge CI `49472490148` (7/7 PASS), post-merge `main` CI `49473781916` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `114-mouth-repair-*` verified.

### 4.21 Batch A · F06 Adaptive Resonance Control (`ADR-0157`, `feat/f06-adaptive-resonance`)

- **MODIFIED:**
  - `src/dsp/include/ms/dsp/Effects.h` (`maxParams` `96 → 112`).
  - `src/dsp/include/ms/dsp/StudioEq.h`, `src/dsp/src/StudioEq.cpp` — appended 9 backward-compatible parameters (`89..97`: `resEnabled`, `resLowHz`, `resHighHz`, `resSens`, `resMaxCut`, `resAttack`, `resRelease`, `resTransient`, `resListen`; inactive by default for legacy sessions), implemented zero-allocation real-time `AdaptiveResonanceStage` (`1024`-pt / `256`-hop `4×` sqrt-Hann COLA, exact `1024`-sample APDC when enabled, `0` when bypassed, narrow-peak prominence vs local spectral baseline, instant broadband flux transient protection, strict `-resMaxCutDb` reduction cap, removed-signal audition, lock-free 64-point live curve telemetry).
  - `src/app/views/StudioEqView.h/.cpp` — header `Resonance` toggle, collapsible Resonance Control Bar (`Low`, `High`, `Sens`, `Cap`, `Atk`, `Rel`, `Trans`, `Listen Removed`), frequency-limit shade & live adaptive attenuation curve on EQ plot.
  - `src/app/MainComponent.cpp` (`115-adaptive-resonance-*` screenshots).
  - `tests/dsp/StudioEqTests.cpp` (legacy compatibility, exact APDC enable/bypass impulse alignment, removed-signal complement, sweeping peak vs fixed notch, cap enforcement, consonant/pick/vibrato survival).
  - `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md`, `docs/HANDOFF.md`.
- **Verified (`feat/f06-adaptive-resonance` → `main` `fed1db7`, PR `#151`):** `MusicStudio` Release & all test targets built cleanly, **`866 / 866` local `ctest` passed**, pre-merge CI `49476234198` (7/7 PASS), post-merge `main` CI `49477630060` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `115-adaptive-resonance-*` visually verified.

### 4.22 Batch B · F08 Find Similar Sounds (`ADR-0158`, `feat/f08-find-similar-sounds`)

- **MODIFIED:**
  - `src/model/include/ms/model/SampleLibrary.h`, `src/model/src/SampleLibrary.cpp` — extended `Features` with five gain-invariant spectral band ratios (`lowRatio`, `lowMidRatio`, `midRatio`, `highMidRatio`, `highRatio`) and `crestDb`; persisted `std::optional<Features>` on `Entry`; added gain- and filename-invariant `similarityScore()` (5-band Hellinger + log brightness/attack/decay/duration + click/crest/burst/onset/pitch) and deterministic `findSimilar()`.
  - `src/app/SampleLibraryFile.h`, `src/app/SampleLibraryFile.cpp` — persisted `features` in `sample-library.json` (version 2, backward-compatible with version 1 caches) with `size`/`modified` invalidation; added low-priority cancellable background `SimilarityJob` isolated from the audio thread.
  - `src/app/Studio.h`, `src/app/Studio.cpp` — wired `findSimilarSamples`, `cancelSimilarSearch`, `clearSimilarSearch`, `pollSimilarSearch`, and `setSimilarResultsInMemory` while leaving `browserLibrary()` stars and tags untouched.
  - `src/app/views/BrowserPanel.h`, `src/app/views/BrowserPanel.cpp` — added `"Find similar sounds..."` context command on local audio files, Similar Sounds header bar (`Similar to: <name>`, `Cancel`/`Close`, category filter `ComboBox`), ranked `%` match badges, click-to-audition, drag-to-project, and tag/star preservation across all looks.
  - `src/app/MainComponent.cpp` (`116-find-similar-sounds-*` screenshots).
  - `tests/CMakeLists.txt`, `tests/model/SampleLibraryTests.cpp`, `tests/app/SampleLibraryFileTests.cpp` (gain-scaled snares with randomized filenames, category filter, 1,000-entry deterministic ranking, concurrent audio block rendering during background indexing, cache persistence/invalidation, missing target/candidate handling, cooperative cancellation, stars & tags preservation).
  - `README.md`, `Test Scripts Music Studio DAW.md` (`FS-01..FS-02`), `docs/DECISIONS.md` (`ADR-0158`), `docs/HANDOFF.md`.
- **Verified (`feat/f08-find-similar-sounds` → `main` `e9a24e1`, PR `#152`):** `MusicStudio` Release & all test targets built cleanly, **`868 / 868` local `ctest` passed**, pre-merge CI `49480551817` (7/7 PASS), post-merge `main` CI `49481578555` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `116-find-similar-sounds-*` visually verified.

### 4.23 Batch B · F07 Cabinet IR A/B in Mr Amp (`ADR-0159`, `feat/f07-cabinet-ir-ab`)

- **MODIFIED:**
  - `src/model/include/ms/model/Project.h`, `src/model/src/Files.cpp`, `src/app/ProjectFile.cpp` — added optional `irPathA` / `irPathB` WAV paths to `model::Effect`, serialized in `.mssong` JSON (omitted when empty), and visited in `model::files::forEachPath()` for automatic relative-path persistence, `.mszip` `Samples/` packaging, and missing-media relink detection.
  - `src/dsp/include/ms/dsp/MrAmp.h`, `src/dsp/src/MrAmp.cpp` — appended 4 backward-compatible parameters (`cabMode`, `irBlend`, `irAlign`, `irTrimDb`; legacy default `cabMode = 0` Built-in); added off-audio-thread `prepareUserIrPair()` (16-tap Blackman-windowed-sinc sample-rate compensation, `±512`-sample cross-correlation alignment, zero-latency `256`-tap FIR + `512`-pt FFT overlap-save up to `4096` samples); lock-free atomic bank publish; built-in cabinet auto-bypassed in User IR mode to prevent double cabinet processing.
  - `src/engine-juce/src/project/ProjectPlayer.cpp` — off-audio-thread WAV IR loading/resampling/alignment on `setProject()` and `prepare()`, clean `loadProblems` reporting on missing IRs without crashing playback, and automatic relink recovery.
  - `src/app/views/MrAmpView.h`, `src/app/views/MrAmpView.cpp` — expanded scalable `640×342` front panel with `BUILT-IN` / `USER IR` mode toggle, Slot A & B WAV loader/relink/clear controls, `ALIGN: ON/OFF` + shift readout, `A/B BLEND` slider, and `IR TRIM` while keeping all 4 original built-in cabinet models.
  - `src/app/MainComponent.cpp` (`117-cabinet-ir-ab-*` screenshots).
  - `tests/dsp/MrAmpTests.cpp`, `tests/app/ProjectPackagesTests.cpp`, `tests/engine/ProjectPlayerTests.cpp` (unit impulse unity & zero double cab, multi-partition tap `700` accuracy, identical pair `< 0.05 dB` blend stability, `+27 smp` shifted pair auto-alignment vs `> 12 dB` comb notch, `44.1 → 48/96 kHz` SR compensation, `+6 dB` IR trim & Cab Bypass, all 4 built-in cabs & presets, `.mszip` packaging, missing IR safe fallback + relink).
  - `README.md`, `Test Scripts Music Studio DAW.md` (`IR-01..IR-02`), `docs/DECISIONS.md` (`ADR-0159`), `docs/HANDOFF.md`.
- **Verified (`feat/f07-cabinet-ir-ab` → `main` `d907e36`, PR `#153`):** `MusicStudio` Release & all test targets built cleanly, **`871 / 871` local `ctest` passed**, pre-merge CI `49484097019` (7/7 PASS), post-merge `main` CI `49485661556` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `117-cabinet-ir-ab-*` visually verified.

### 4.24 Batch B · F10 DAWproject Exchange (`ADR-0160`, `feat/f10-dawproject-exchange`)

- **ADDED (3 files):**
  - `src/app/DawProjectExchange.h`, `src/app/DawProjectExchange.cpp` — standards-compliant `.dawproject` v1.0 ZIP/XML exporter & importer (`metadata.xml`, `project.xml`, `audio/`), mapping tracks, audio clips/positions/offsets/fades/gain/media, MIDI clips & notes, tempo map changes, channel volume/pan/mute/solo, optional muted 24-bit WAV rendered fallback stems for unsupported inserts/devices, explicit `CompatibilityReport`, strict pre-extraction path-traversal/size/entry validation, non-extraction/non-execution of any non-audio/script archive entries, and cooperative cancellation.
  - `tests/app/DawProjectExchangeTests.cpp` — deterministic round-trip & security suite (`78` assertions in 2 test cases covering tempo map, 2 MIDI parts, audio fades/gain/media, channel levels/pan, unsupported `Mr Studio EQ` listing, rendered fallback stem, path traversal, malformed XML, size/entry limits, script non-extraction, missing media, and cancellation).
- **MODIFIED:** `src/app/CMakeLists.txt` (`ms_export`), `src/app/MainComponent.h/.cpp` (`File > Export DAWproject (.dawproject)...`, `File > Import DAWproject (.dawproject)...`, `DawProjectReportView` with explicit `Replace current song` vs `Cancel` confirmation, and `118-dawproject-exchange-*` screenshots), `tests/CMakeLists.txt` (`ms_export_tests`), `README.md`, `Test Scripts Music Studio DAW.md` (`DP-01..DP-02`), `docs/DECISIONS.md` (`ADR-0160`), `docs/HANDOFF.md`.
- **Verified (`feat/f10-dawproject-exchange` → `main` `e4913e6`, PR `#154`):** `MusicStudio` Release & all test targets built cleanly with zero new warnings, **`873 / 873` local `ctest` passed**, pre-merge CI `49488100875` (7/7 PASS), post-merge `main` CI `49488809152` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `118-dawproject-exchange-*` visually verified.

### 4.25 Batch B · F09 Create a Playable Instrument (`ADR-0161`, `feat/f09-playable-instrument`)

- **ADDED (5 files):**
  - `src/app/PlayableInstrument.h`, `src/app/PlayableInstrument.cpp` — automatic instrument sampling (`sampledKeysFor`, `estimateCapture`, `checkCapturePermitted` blocking disabled/quarantined plugins, isolated-player `captureInstrument` with progress & cooperative cancellation cleaning up partial captures without altering existing song instruments) and portable `.msinstrument` ZIP save/load (`savePackage`/`loadPackage` with path-traversal & size validation, self-contained independent of source plugins).
  - `src/app/views/PlayableInstrumentView.h`, `src/app/views/PlayableInstrumentView.cpp` — 2D key/velocity zone map + release-trigger strip, zone inspector (root/key range/velocity range/round-robin group/release trigger/gain), live auto-sample size estimate + progress/cancel bar, and portable `.msinstrument` save/load buttons.
  - `tests/app/PlayableInstrumentTests.cpp` — deterministic acceptance suite (`4159` assertions in 2 test cases covering soft/hard velocity layers, 2 round-robin takes alternating `RR1->RR2->RR1`, key/velocity boundaries, CC 64 sustain hold + pedal-lift release trigger, direct note-off release trigger, portable `.msinstrument` reload after deleting original WAVs, capture size estimation, disabled/quarantined refusal, cooperative cancellation leaving existing instruments intact, and full built-in synth capture + portable reload).
- **MODIFIED:** `src/model/include/ms/model/Project.h` (`model::SamplerZone`, `SamplerSettings::zones`), `src/model/src/Files.cpp` (collect zone paths), `src/app/ProjectFile.cpp` (`"zones"` JSON round-trip), `src/engine-juce/src/project/SamplerInstrument.h/.cpp` (48-voice allocation-free multi-zone engine with velocity layers, per-key round-robin alternation, CC 64 sustain, and release-trigger playback, 100% backward-compatible single-sample mode), `src/engine-juce/src/project/ProjectPlayer.cpp` (off-audio-thread zone loading & `samplerKeyOf` invalidation), `src/app/views/PatternView.h/.cpp` (`Create Playable Instrument / Mapping Editor...` rack context menu item), `src/app/MainComponent.h/.cpp` (`openPlayableInstrument`, `119-playable-instrument-*` screenshots), `src/app/CMakeLists.txt`, `tests/CMakeLists.txt`, `README.md`, `Test Scripts Music Studio DAW.md` (`PI-01..PI-02`), `docs/DECISIONS.md` (`ADR-0161`), `docs/HANDOFF.md`.
- **Verified (`feat/f09-playable-instrument` → `main` `c28197a`, PR `#155`):** `MusicStudio` Release & all test targets built cleanly, **`875 / 875` local `ctest` passed**, pre-merge CI `49491961077` (7/7 PASS), post-merge `main` CI `49493993544` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `119-playable-instrument-*` visually verified.

### 4.26 Batch C · F11 Single-Cycle Scope (`ADR-0162`, `feat/f11-single-cycle-scope`)

- **ADDED (3 files):**
  - `src/dsp/include/ms/dsp/SingleCycleScope.h`, `src/dsp/src/SingleCycleScope.cpp` — pure C++20 UI-thread pitch-locked single-cycle oscilloscope analysis (`O(N log N)` FFT-accelerated YIN CMNDF with parabolic period refinement across `27.5 Hz..2000 Hz`, fundamental-phase rising zero-crossing anchor for horizontal phase stability, optional `4x` cycle averaging, paired Before/After phase alignment, explicit `Silent` / `Locked` / `Unlocked (noise / polyphonic)` states).
  - `tests/dsp/SingleCycleScopeTests.cpp` — deterministic acceptance suite (`58` assertions in 2 test cases covering 110 Hz, 440 Hz, and driven 82.41 Hz bass across 44.1/48/96 kHz with sliding-frame stability, silence, white noise, polyphonic triad unlock, 4x averaging noise reduction, and Before/After overlay alignment).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/engine-juce/include/ms/engine/ProjectPlayer.h` & `src/engine-juce/src/project/ProjectPlayer.cpp` (constructor-allocated lock-free `spectrumPreRing` + `readPreSpectrum` read-only pre-FX tap keeping `sizeof(ProjectPlayer) < 150000` and zero audio-thread allocations/locks), `src/app/views/FrequencyView.h/.cpp` (`Scope`, `Avg 4x`, `Before / After` toggles, live pitch/lock badge, quarter-cycle phase grid, dashed Before vs solid After overlay, off-audio-thread drawing), `src/app/MainComponent.cpp` (`120-single-cycle-scope-*` screenshots), `tests/CMakeLists.txt`, `tests/app/FrequencyAnalysisTests.cpp` (`11` assertions verifying bit-identical `0.0` delta open vs closed and pre/post saturator capture), `README.md`, `Test Scripts Music Studio DAW.md` (`SC-01..SC-02`), `docs/DECISIONS.md` (`ADR-0162`), `docs/HANDOFF.md`.
- **Verified (`feat/f11-single-cycle-scope` → `main` `890c265`, PR `#156`):** `MusicStudio` Release & all test targets built cleanly, **`878 / 878` local `ctest` passed**, pre-merge CI `49500009471` (7/7 PASS), post-merge `main` CI `49501535171` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `120-single-cycle-scope-*` visually verified.

### 4.27 Batch C · F12 Spectral Delay (`ADR-0163`, `feat/f12-spectral-delay`)

- **ADDED (5 files):**
  - `src/dsp/include/ms/dsp/MrSpectralDelay.h`, `src/dsp/src/MrSpectralDelay.cpp` — zero-latency phase-matched Linkwitz-Riley 24 dB/oct 3-region spectral delay (`lowMidHz` 60–1200 Hz, `midHighHz` 1000–12000 Hz) with independent per-region stereo cubic-interpolated delay lines (`1..2000 ms` or 9 tempo-synced beat divisions `1/16..1/1`), bounded feedback (`<= 90%`) with `tanh` safety, per-region dB gain, smooth `Glide`, `Mix`, and `Natural Decay` / `Clear on Stop` tail policies; zero audio-thread allocations/locks and `0` samples APDC.
  - `src/app/views/MrSpectralDelayView.h`, `src/app/views/MrSpectralDelayView.cpp` — interactive 3-region spectral delay canvas with draggable crossover dividers, tap-decay echo ladders, Tempo Sync toggle, Tail Policy selector, per-band controls, Presets & Bypass.
  - `tests/dsp/MrSpectralDelayTests.cpp` — deterministic acceptance suite (`148885` assertions in 2 test cases covering simultaneous 100 Hz + 6000 Hz bursts arriving at distinct first-repeat times `220 ms` vs `70 ms`, exact `0`-sample APDC dry impulse, `44.1 / 48 / 96 kHz` live 64-sample vs offline 1024-sample bit-identical parity, `120->160 BPM` tempo change, bounded feedback decay, instant silence on `reset()`, `Natural Decay` vs `Clear on Stop` seek tail policy, and existing `delay`/`echoDelay` preservation).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/dsp/include/ms/dsp/Effects.h`, `src/dsp/src/Effects.cpp`, `src/dsp/src/BuiltInPresets.cpp` (6 original factory presets; `36/36` built-in effects, `538` total factory presets), `src/app/CMakeLists.txt`, `src/app/views/EffectEditor.cpp`, `src/app/MainComponent.cpp` (`121-spectral-delay-*` screenshots), `tests/CMakeLists.txt`, `tests/dsp/FactoryPresetBanksTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md` (`SD-01..SD-02`), `docs/DECISIONS.md` (`ADR-0163`), `docs/HANDOFF.md`.
- **Verified (`feat/f12-spectral-delay` → `main` `646a12e`, PR `#157`):** `MusicStudio` Release & all test targets built cleanly, **`880 / 880` local `ctest` passed**, pre-merge CI `49503743773` (7/7 PASS), post-merge `main` CI `49505645271` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `121-spectral-delay-*` visually verified.

### 4.28 Batch C · F13 Live Granular Texture (`ADR-0164`, `feat/f13-live-granular`)

- **ADDED (5 files):**
  - `src/dsp/include/ms/dsp/MrGranular.h`, `src/dsp/src/MrGranular.cpp` — bounded-memory `2.0 s` circular ring (`<= 192,000` frames) and fixed `16`-voice Hann-windowed granular texture cloud (`hold`, `grainMs`, `density`, `pitch`, `position`, `spread`, `mix`, deterministic `seed`), zero audio-thread allocations/locks, lock-free `saveState()`/`loadState()` persistence (`MSGRAN1|...` chronologically linearized PCM with cross-rate resampling on reopen), and explicit `captureMissing` reporting when Hold is active with an empty buffer.
  - `src/app/views/MrGranularView.h`, `src/app/views/MrGranularView.cpp` — 64-bin live/frozen capture waveform + grain scan window display, `HOLD (Freeze)` button persisting captured audio to `Effect::pluginState`, explicit missing-capture banner, `Seed` + `New Seed` button, Presets & Bypass.
  - `tests/dsp/MrGranularTests.cpp` — deterministic acceptance suite (`1,443,890` assertions in 2 test cases covering freezing a held vowel, muting live input, persisting via `saveState()`/`loadState()`, verifying bit-identical `0.0` delta across repeated exports with identical capture + seed, distinct scatter on different seeds, cross-rate 48→96 kHz reopen, 10 s buffer wrap at parameter extremes with voice count `<= 16`, transport restart reset, and explicit `captureMissing` state).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/dsp/include/ms/dsp/Effects.h`, `src/dsp/src/Effects.cpp`, `src/dsp/src/BuiltInPresets.cpp` (6 original factory presets; `37/37` built-in effects, `544` total factory presets), `src/app/CMakeLists.txt`, `src/app/views/EffectEditor.cpp`, `src/app/MainComponent.cpp` (`122-live-granular-*` screenshots), `tests/CMakeLists.txt`, `tests/dsp/FactoryPresetBanksTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md` (`GR-01..GR-02`), `docs/DECISIONS.md` (`ADR-0164`), `docs/HANDOFF.md`.
- **Verified (`feat/f13-live-granular` → `main` `9f58054`, PR `#158`):** `MusicStudio` Release & all test targets built cleanly, **`882 / 882` local `ctest` passed** (`ms_dsp_tests "[f13]"`: `1,443,890` assertions in 2 cases), pre-merge CI `49508079206` (7/7 PASS), post-merge `main` CI `49510042845` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `122-live-granular-*` visually verified.

### 4.29 Batch C · F14 Modeled Plucked Strings (`ADR-0165`, `feat/f14-modeled-plucked-strings`)

- **ADDED (5 files):**
  - `src/dsp/include/ms/dsp/PluckedString.h`, `src/dsp/src/PluckedString.cpp` — 16-voice digital-waveguide / Karplus-Strong plucked-string physical synthesizer (`pluckPos`, `damping`, `velocityBright`, `tuningCents`, `releaseMs`, `bodyAmount`, 5 presets: `steel`, `nylon`, `muted`, `bass`, `harp`) with physical triangular bridge-to-neck displacement blended with velocity-shaped pick transient excitation, exact loop lowpass phase delay + frequency-exact 1st-order Thiran allpass fractional delay, frequency-scaled T60 damping, 2-mode acoustic body resonance (`112 Hz` / `228 Hz`), CC 64 sustain pedal, note-off release damping, click-free voice stealing, and smooth 6 ms body-filter panic fade on `CC 120` / `allSoundOff()`; zero audio-thread allocations/locks.
  - `src/app/views/PluckedStringEditor.h`, `src/app/views/PluckedStringEditor.cpp` — interactive 6-string bridge-to-neck pluck-position canvas, 5-preset selector strip, 6 physical parameter sliders, `Audition Chord` (6-note E-major strum), and `Open Fretboard` bridge button.
  - `tests/dsp/PluckedStringTests.cpp` — deterministic physical-modeling acceptance suite (`136,458` assertions in 2 test cases covering 9 guitar & bass notes across `E1..E5` measuring max pitch error **`0.131 cents`** vs `< 5 cents` target, pluck-position brightness delta, 6-voice E-major open chord decay **`-33.09 dB`** over `2.5 s` with **`0.33%`** single-thread CPU, CC 64 sustain hold + pedal lift, note-off release damping, `allSoundOff()` MIDI panic `< 1e-4`, and 16-voice click-free stealing across `44.1 / 48 / 96 kHz`).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/model/include/ms/model/Project.h`, `src/model/src/Project.cpp`, `src/model/src/Rack.cpp`, `src/model/src/Roles.cpp`, `src/app/ProjectFile.cpp` (`InstrumentKind::plucked` / `"plucked"` + `model::PluckedSettings` `.mssong` persistence), `src/engine-juce/src/project/BuiltInInstruments.h/.cpp`, `src/engine-juce/src/project/ProjectPlayer.cpp` (`PluckedInstrument` + live lock-free `setPluckedSettings()`), `src/app/CMakeLists.txt`, `src/app/views/InstrumentPicker.cpp`, `src/app/views/PatternView.h/.cpp`, `src/app/views/FretboardView.h/.cpp` (`Plucked Strings` toolbar button & auto-targeting), `src/app/MainComponent.h/.cpp` (`openPluckedStringEditor`, `123-plucked-strings-*` screenshots), `tests/CMakeLists.txt`, `tests/engine/StudioSynthTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md` (`PS-01..PS-02`), `docs/DECISIONS.md` (`ADR-0165`), `docs/HANDOFF.md`.
- **Verified (`feat/f14-modeled-plucked-strings` → `main` `8970260`, PR `#159`):** `MusicStudio` Release & all test targets built cleanly, **`886 / 886` local `ctest` passed** (`ms_dsp_tests "[f14]"`: `136,458` assertions, max tuning error `0.131 cents`, 6-voice chord `-33.09 dB` 2.5 s decay, `0.33%` single-thread CPU; `ms_engine_tests "[f14]"` PASS), pre-merge CI `49514178380` (7/7 PASS), post-merge `main` CI `49516641028` PASS (including `Publish latest build` & `Install latest build on macOS`), and live screenshots `123-plucked-strings-*` visually verified. *(Note: automated tuning, decay, and CPU measurements pass; human listening against an acoustic guitar reference remains a manual verification step.)*

### 4.30 Co-Producer · Google Gemini 4 Neon Provider (`ADR-0166`, `feat/co-producer-gemini-4-neon`)

- **ADDED (3 files):**
  - `src/assistant/include/ms/assistant/GeminiClient.h`, `src/assistant/src/GeminiClient.cpp` — native C++20 `ms::assistant::ModelClient` for Google Gemini (`gemini-4-neon`, `gemini-4-carbon`, `gemini-4-hydrogen`) over HTTPS SSE (`POST .../models/{model}:streamGenerateContent?alt=sse`, zero new dependencies). Sends the user's API key only in the `x-goog-api-key` header, enforces `https://` (`ADR-0114`), sanitizes model path characters, sends JSON Schema Draft 2020-12 tool declarations via `parametersJsonSchema`, configures `generationConfig.thinkingConfig.thinkingLevel` (`LOW`/`MEDIUM`/`HIGH`/`XHIGH`), preserves `thoughtSignature` verbatim in `Block::raw`, reports `promptFeedback.blockReason`, and guards `b.raw` replay by Gemini wire shape.
  - `tests/assistant/GeminiClientTests.cpp` — deterministic offline suite covering `streamUrl()`, model path sanitization, `parametersJsonSchema` + `thinkingLevel` + verbatim `thoughtSignature` replay, chunked SSE streaming & hidden thoughts, `promptFeedback.blockReason`, HTTP error & finish-reason handling, missing-key / `http://` refusal, and bidirectional Claude <-> Gemini mid-chat wire-block safety.
- **MODIFIED:** `src/assistant/CMakeLists.txt`, `src/assistant/include/ms/assistant/Conversation.h`, `src/assistant/src/Conversation.cpp` (optional `toolName` on `Block::makeToolResult`), `src/assistant/src/AnthropicClient.cpp` (guard `b.raw` replay to Anthropic-shaped wire blocks and omit foreign opaque blocks when switching mid-chat from Gemini to Claude), `src/app/views/AssistantPanel.h/.cpp` (`Provider::gemini`, encrypted `geminiApiKey` via `secrets::write` + `GEMINI_API_KEY` env fallback, Gemini model & thinking selectors, updated welcome/privacy copy), `src/app/views/SetupWindow.cpp` (Gemini status & GPU messaging), `tests/CMakeLists.txt`, `README.md`, `docs/LOCAL-MODELS.md`, `Test Scripts Music Studio DAW.md` (`CP-01..CP-02`), `docs/DECISIONS.md` (`ADR-0166`), `docs/HANDOFF.md`.
- **Verified (`feat/co-producer-gemini-4-neon` → `main` `133a879`, PR `#160`):** `MusicStudio` Release & `ms_assistant_tests` built cleanly (`ms_assistant_tests`: **`1,054` assertions in `56` test cases PASS**, `[gemini]`: **`57` assertions in `8` test cases PASS**), pre-merge CI `49525560180` (7/7 PASS), post-merge `main` CI `49526403823` PASS (including `Publish latest build` & `Install latest build on macOS`). *(Live Google AI Studio network calls require a user `GEMINI_API_KEY` and remain a manual runtime check.)*
- **Also landed (`28e9305`, PR `#143`):** Rebased and merged Mr Limiter 40-preset regression suites (`tests/dsp/DynamicsTests.cpp`, `tests/app/EffectPresetsTests.cpp`, `tests/app/ProjectFileTests.cpp`, `tests/app/ExportTests.cpp`; pre-merge CI `49524145423` 7/7 PASS, post-merge `main` CI `49524981931` PASS).

### 4.31 UI Bug Fix · Bounded Scrollable Add Effect Picker (`ADR-0167`, `fix/effect-picker-scroll-and-bounds`)

- **ROOT CAUSES REPRODUCED (Baseline at `1280 x 720` & `232 x 360` with 10 eligible test plugins):**
  1. `EffectPicker` statically sized itself to all rows × `40` px (`320 x 1820`, `CallOutBox` `360 x 1860`) with no scrolling, leaving only `16` of `44` drawn rows visible at `1280 x 720` (clipping `28` rows including `Mr Granular`, all shown plugins, and `Plugin file...`) and overflowing `FloatingStrip` (`232 x 360`) both horizontally (`+128` px) and vertically (`+1,500` px).
  2. `maxPluginRows = 6` hard-truncated all eligible third-party plugins from the 7th match onward (`4` of `10` eligible plugins completely absent).
- **ADDED (1 file):**
  - `tests/app/EffectPickerTests.cpp` (`ms_effect_picker_tests`) — `1,346` assertions in `5` test cases covering `1280 x 720` docked mixer & `232 x 360` / `232 x 260` floating strip bounds, `0/1/6/7/10/50/100/500/1000` eligible plugins + `PluginPolicy` restriction enforcement, scroll + click & `End`+`Enter` exact single insertion on target channel, scroll-bottom -> filter-to-1 -> clear -> zero-match safety, `720p`/`1080p`/`4K` × `100%`–`200%` all-edge clamping, duplicate display names, long names, rapid reopen, `Escape` & host close.
- **MODIFIED:** `src/app/views/EffectPicker.h`, `src/app/views/EffectPicker.cpp` (host-bounded `computePopupLayout` + live `ComponentListener` resize/scale recalculation + compact repositioned fallback, `juce::ListBox` / `ListBoxModel` with auto vertical scrollbar and pinned **Search effects** / **Plugin file...**, removed `maxPluginRows = 6`, unique `stableKey` per item, **"No effects found"** empty state, strict selection-vs-activation & single-fire async callback guard), `src/app/CMakeLists.txt` (`ms_effect_picker` static lib linked by both `MusicStudio` and `ms_effect_picker_tests`), `tests/CMakeLists.txt`, `src/app/MainComponent.cpp` (`124-add-effect-picker-*` headless screenshots), `resources/guides/mastering.json`, `README.md`, `Test Scripts Music Studio DAW.md` (`EP-01..EP-02`), `docs/DECISIONS.md` (`ADR-0167`), `docs/HANDOFF.md`.
- **Verified (`fix/effect-picker-scroll-and-bounds`):** `ms_effect_picker_tests` (**`1,346` assertions in `5` test cases PASS**), full `ctest` suite, WCAG 2.2 AA contrast, agent pack scripts (`22/22`), `--render` demo smoke, and before/after + `124-add-effect-picker-*` visual screenshots verified in both Studio Night and Paper Atelier. *(Physical multi-monitor live drag/trackpad hardware checks on macOS/4K monitors remain manual hardware verification steps.)*

### 4.32 Co-Producer · Reliable AI Connections, Named Profiles & Manual Model IDs (`ADR-0168`, `feat/co-producer-ai-connections`)

- **ROOT CAUSES REPRODUCED (Baseline failures confirmed in `ms_assistant_tests "[connections]"` before fixes):**
  1. Hardcoded 3-model whitelists in `AssistantPanel.cpp` rejected custom/newer Claude & Gemini model IDs on load and save.
  2. `GeminiClient` rejected leading `models/` prefixes and always emitted `thinkingConfig`; `AnthropicClient` always emitted `output_config.effort` and server-fallback beta headers.
  3. `LocalModelClient` accepted HTTP 200 HTML portals/malformed JSON as empty success and doubled pasted `/chat/completions` or `/models` suffixes.
  4. `SettingsDialog::checkOnOpen()` silently replaced the user's chosen model with `models[0]` without request-generation guards, and `offerInstalledModels()` silently overwrote settings and auto-replayed failed song edits.
  5. Flat single-slot v1 settings ignored `secrets::save()` failure returns, hid `Remove key` for local/custom servers, conflated configured/reachable/verified states, and duplicated unsynchronized entry points between Co-Producer Settings and `Setup > Local AI`.
- **ADDED (7 files):**
  - `src/assistant/include/ms/assistant/AiConnections.h`, `src/assistant/src/AiConnections.cpp` — unified provider/protocol/credential/verification engine, paginated catalog discovery, isolated synthetic `ping_tool` probe (`testModelAndTools`), origin-change protection, and strictly allowlisted `formatSafeDiagnostics`.
  - `src/app/AssistantConnectionsStore.h`, `src/app/AssistantConnectionsStore.cpp` (`ms_assistant_store`) — schema v2 named profile store with idempotent v1→v2 migration, DPAPI/`0600` secret isolation, env-key precedence (never written to disk), duplicate-without-secrets, persistence error rollback, and live cross-window listener sync.
  - `src/app/views/AiConnectionsDialog.h`, `src/app/views/AiConnectionsDialog.cpp` (`ms_ai_connections_ui`) — single shared resizable/scrollable connection editor with profile management, 6 provider tabs, searchable 1,000+-model browser + always-editable manual model ID field, separate `Refresh models` / `Test connection` / `Test model & tools` / `Stop`, expandable error details, and `Copy diagnostics`.
  - `tests/app/AiConnectionsTests.cpp` (`ms_ai_connections_tests`) — First Acceptance Scenario (loopback `/models 404` + manual `studio/voice:v2` restart survival + profile isolation) + `CP-01` through `CP-10` automated regression tests.
- **MODIFIED:** `src/assistant/CMakeLists.txt`, `src/assistant/include/ms/assistant/{AnthropicClient,GeminiClient,LocalModelClient}.h`, `src/assistant/src/{AnthropicClient,GeminiClient,LocalModelClient}.cpp`, `src/app/CMakeLists.txt`, `src/app/views/AssistantPanel.h/.cpp` (removed legacy `SettingsDialog`, added header profile/model/status switcher pill, frozen per-turn clients, wire-history reset on profile switch, non-destructive `offerModelRecovery`), `src/app/views/SetupWindow.cpp` (`Setup > Co-Producer` live-synced page with Ollama GPU check), `src/app/MainComponent.cpp` (`Co-Producer...` Setup menu item + `125-ai-connections-*` screenshots), `tests/CMakeLists.txt`, `tests/assistant/{GeminiClientTests,LocalModelTests}.cpp`, `docs/LOCAL-MODELS.md`, `README.md`, `Test Scripts Music Studio DAW.md` (`CP-01..CP-10`), `docs/DECISIONS.md` (`ADR-0168`), `docs/HANDOFF.md`.
- **Verified (`feat/co-producer-ai-connections`):** `ms_assistant_tests` + `ms_ai_connections_tests` (mock/offline end-to-end tests passing), full `ctest` suite, WCAG contrast, agent pack validation, `--render` demo smoke, and secret-free screenshots (`27`, `28`, `125-ai-connections-*`). *(Live Anthropic/Gemini/Ollama API checks require user credentials/local daemon and are tracked separately from mock CI verification.)*

### 4.33 Production Fixes · Automatic Build Identification (FIX-01, `ADR-0169`) & Verified Song Info Exports (FIX-02, `ADR-0170`)

- **ROOT CAUSES REPRODUCED:**
  - **FIX-01:** Static `Mr Music Studio (Ver 0.1.0)` duplicated in `Main.cpp` & `MainComponent.cpp`; `MS_BUILD_ID` evaluated only at CMake configure time (stale across incremental commits); `Help → About` lacked build number/attempt/type and a copy button; CI packaging had no cross-platform build metadata consistency gate; no reviewable semantic version proposal workflow existed.
  - **FIX-02:** `Export.cpp` wrote WAV comments to non-standard `CMNT` (`riffInfoComment`) instead of `ICMT` (`riffInfoComment2`); JUCE wrote WAV RIFF `LIST/INFO` *before* `data`, causing Windows Explorer **Properties → Details** to display completely blank tags; `songTags()` dropped a real song titled `"None"` via `isNobody()`; `lameTagArguments()` mutated quotes `"` to `'` and stripped trailing `\`; `ExportDialog.cpp` claimed `"Tagged with the song info"` without reading the file back and `MasterView.cpp` reported no metadata status; existing files were not protected before tag verification.
- **ADDED (6 files):**
  - `cmake/GenerateBuildId.cmake` — build-time Git revision & CI build metadata generator (refreshes automatically on incremental builds; safe without `.git`).
  - `src/app/BuildInfo.h`, `src/app/BuildInfo.cpp` (`ms_build_info`) — shared title, About, log, CLI `--version`, and safe `copyableBuildInfo()` formatters.
  - `tests/app/BuildInfoTests.cpp` (`ms_build_info_tests`) — 36 assertions in 4 test cases.
  - `scripts/propose-release.mjs`, `scripts/tests/propose-release.test.mjs`, `.github/workflows/release-proposal.yml` — reviewable release version proposal tooling & manual workflow (10/10 fixture tests).
- **MODIFIED:** `src/app/CMakeLists.txt`, `src/app/AppLog.h/.cpp`, `src/app/Main.cpp` (shared title + optional `.mssong` arg for `--render`), `src/app/MainComponent.cpp` (shared title + About **Copy build info** button), `packaging/windows/MusicStudio.iss`, `.github/workflows/ci.yml` (CI build numbers/attempts/commit checks, cross-platform `build-meta.json` consistency gate, Linux `lame` + `ffmpeg` install for real MP3 & `ffprobe` CI tests), `src/app/Export.h/.cpp` (`ICMT`, streaming `relocateWavInfoAfterData`, literal title/author preservation, Windows `CommandLineToArgvW` LAME quoting, independent WAV/FLAC/Ogg/MP3 binary container readers, two-stage pre/post-overwrite verification, per-file `FileMetadataReport`), `src/app/views/ExportDialog.h/.cpp` (**Edit Song Info...**, blank-field prompt, truthful per-file verification, expandable **Metadata details**, **Save unverified copy...**), `src/app/views/MasterView.cpp`, `tests/CMakeLists.txt`, `tests/app/ExportTests.cpp`, `resources/guides/mastering.json`, `docs/BUILDING.md`, `README.md`, `Test Scripts Music Studio DAW.md` (`VER-01..02`, `EXP-META-01..02`), `docs/DECISIONS.md` (`ADR-0169`, `ADR-0170`), `docs/HANDOFF.md`.
- **Verified (`fix/build-identity-and-export-metadata`):** `ms_build_info_tests` (36/36), `ms_export_tests` (21,656 assertions across 46 local test cases; LAME MP3 & `ffprobe` tests verified live in Linux CI), `scripts/tests/propose-release.test.mjs` (10/10, total `32/32` scripts tests), Combined Acceptance Test across packaged `Build 901` (attempt 1) and `Build 902` (attempt 2), incremental HEAD refresh verified, and live Windows Explorer `Shell.Application` **Properties → Details** confirmed `Title`, `Contributing artists`, `Authors`, `Year`, and `Comments` on renamed WAVs.

### 4.34 Phase 3 · `P3-F01` Retrospective Record (`ADR-0171`, `feat/p3-f01-retrospective-record`)

- **ADDED (5 files):**
  - `src/dsp/include/ms/dsp/InputHistoryLog.h`, `src/dsp/src/InputHistoryLog.cpp` — pure C++20 wait-free SPSC physical-input ring buffer with bounded RAM estimation, per-block timeline/epoch metadata, sequence-number & device-frame gap detection, and gap-safe `extractRange()`.
  - `src/app/views/RetrospectiveRecordDialog.h`, `src/app/views/RetrospectiveRecordDialog.cpp` — opt-in physical input selector, duration & RAM estimate, gap-highlighted waveform range picker, in-memory Preview (zero disk writes), Original vs Playhead placement, and explicit Recover/Cancel.
  - `resources/guides/recording.json` — read-only in-app Help guide documenting Retrospective Record defaults, limits, gap flags, and recovery without starting capture.
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/model/include/ms/model/Takes.h`, `src/model/src/Takes.cpp` (`addTakePreservingComp`), `src/engine-juce/include/ms/engine/ProjectPlayer.h`, `src/engine-juce/src/project/ProjectPlayer.cpp` (`currentBpm()`, `transportEpoch()`), `src/engine-juce/include/ms/engine/EngineProcessor.h`, `src/engine-juce/src/EngineProcessor.cpp`, `src/engine-juce/include/ms/engine/JuceAudioEngine.h`, `src/app/SetupSettings.h`, `src/app/Studio.h`, `src/app/Studio.cpp`, `src/app/StudioWorkflows.cpp`, `src/app/MainComponent.cpp`, `src/app/CMakeLists.txt`, `src/app/views/TransportBar.h/.cpp` (persistent `MIC Xs` capture indicator & Record Options submenu), `tests/dsp/AudioLogTests.cpp`, `tests/engine/EngineProcessorTests.cpp`, `tests/model/RecordingTests.cpp`, `tests/app/GuideLibraryTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md` (`ADR-0171`), `docs/HANDOFF.md`.
- **Verified (`feat/p3-f01-retrospective-record` → `main` `d4c2815`, PR `#164`):** Pre-merge CI `49563018158` **7/7 PASS** (including `TSan` `[p3-f01][threads]`, `ASan+UBSan`, Linux, macOS, Windows).

### 4.35 Phase 3 · `P3-D02` Comp Assistant + `P3-F02` Punch Assistant (`ADR-0172`, `feat/p3-d02-p3-f02-comp-and-punch-assistants`)

- **ADDED (3 files):**
  - `src/dsp/include/ms/dsp/CompAnalysis.h`, `src/dsp/src/CompAnalysis.cpp` — pure C++20 snapshot phrase detector & take scorer (clipping, noise floor/SNR, onset timing, join continuity, octave-safe slide/spoken-aware pitch stability, tie retention, up to 2 concrete reasons, and narrowed all-clipped punch span).
  - `tests/dsp/CompAnalysisTests.cpp` — 72 assertions across 44.1/48/96 kHz.
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/model/include/ms/model/Project.h` (`CompLock`, `CompVersion`, `TakeGroup::{lockedRanges, excludedTakes, alternateComps}`), `src/model/include/ms/model/Takes.h`, `src/model/src/Takes.cpp` (`toggleCompLock`, `isRangeLocked`, `setTakeExcluded`, `saveAlternateComp`, `activateAlternateComp`, `applyCompChoice`, `validatePunchRange`), `src/app/ProjectFile.cpp`, `src/app/Studio.h`, `src/app/Studio.cpp` (`PunchSession` reusing `toggleRecord()` & single latency compensation), `src/app/views/TakesView.h/.cpp` (unified Comp + Punch Assistant workflow with editable phrase strip, shared locks, Audition A/B, Lock/Exclude/Use/Punch, draggable handles, Compare/Retry/Keep/Cancel), `resources/guides/recording.json`, `tests/CMakeLists.txt`, `tests/model/RecordingTests.cpp`, `tests/app/ProjectFileTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md` (`ADR-0172`), `docs/HANDOFF.md`.
- **Verified (`feat/p3-d02-p3-f02-comp-and-punch-assistants` → `main` `dfec392`, PR `#165`):** Pre-merge CI `49572308822` **7/7 PASS** (Linux GCC, macOS Apple Silicon, Windows MSVC, ASan+UBSan, TSan, Choose systems, GitGuardian).

### 4.36 Phase 3 · `P3-E03` Phase Align (`ADR-0173`, `feat/p3-e03-phase-align`) & `P3-D01` Vocal Align (Deferred)

- **ADDED (5 files):**
  - `src/dsp/include/ms/dsp/PhaseAlign.h`, `src/dsp/src/PhaseAlign.cpp` — shared `findPositiveCorrelationLag(...)` (reused by `MrAmp.cpp`) + `analyzePhaseAlign(...)` signed-lag normalized cross-correlation with polarity detection, competing-peak ambiguity rejection, and zero automatic change on silence/unrelated/ambiguous audio.
  - `src/app/views/PhaseAlignDialog.h`, `src/app/views/PhaseAlignDialog.cpp` — Reference A / Target B selectors, representative window controls, explicit sign legend, before/after correlation readout & bar, independent manual Shift & 180-deg Polarity controls, RMS-level-matched Mono A/B & Stereo A/B audition, one-undo Apply, and Reset.
  - `tests/dsp/PhaseAlignTests.cpp` — positive/negative/zero offsets × normal/inverted polarity across 44.1/48/96 kHz, silence/unrelated/periodic rejection, and `MrAmp` shared-helper parity.
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/dsp/src/MrAmp.cpp` (delegates `measureAlignmentLag` to `findPositiveCorrelationLag`), `src/model/include/ms/model/Editing.h`, `src/model/src/Editing.cpp` (`shiftTrackAudioSeconds`, `applyPhaseAlignCorrection`), `src/app/Studio.h`, `src/app/StudioWorkflows.cpp` (`capturePhaseAlignBaseline`, `applyPhaseAlign`, `resetPhaseAlign`), `src/app/CMakeLists.txt`, `src/app/views/MixerView.cpp` (`Phase Align (two mics)...`), `src/app/MainComponent.cpp` (`Edit > Phase Align (two mics)...`), `resources/guides/recording.json`, `tests/CMakeLists.txt`, `tests/app/ExportTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md` (`ADR-0173`), `docs/HANDOFF.md`.
- **Verified (`feat/p3-e03-phase-align` → `main` `41eff70`, PR `#166`):** Pre-merge CI `49579464530` **7/7 PASS**; Post-merge `main` CI `49581054608` **8/8 PASS** (incl. `Publish latest build` & `Install latest build on macOS`).

### 4.37 Phase 3 · `P3-D01` Vocal Align (`ADR-0174`, `feat/p3-d01-vocal-align`)

- **ADDED (5 files):**
  - `src/dsp/include/ms/dsp/VocalAlign.h`, `src/dsp/src/VocalAlign.cpp` — pure C++20 multi-band phrase/consonant matcher, breath detector & `1:1` protection, missing/uncertain word guard, strictly monotonic stretch-bounded time map (`buildMonotonicTimeMap`), and pitch-preserving dual-grain PSOLA time-warp renderer (`renderVocalAlign`).
  - `src/app/views/VocalAlignDialog.h`, `src/app/views/VocalAlignDialog.cpp` — fixed Lead + multi-select Doubles checklist, Takes-range-aware beat selection, interactive manual anchor lane, breath protection toggle, `0–100%` Align Strength, in-memory A/B Preview, and 1-undo-step non-destructive Apply.
  - `tests/dsp/VocalAlignTests.cpp` — `30 / 70 / 120 ms` timing errors + omitted word + breath across `44.1 / 48 / 96 kHz` (`<= 10 ms` median residual, pitch preservation, non-crossing anchors, strength `0%` identity, cancellation).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/app/Studio.h`, `src/app/StudioWorkflows.cpp` (`applyVocalAlign`), `src/app/CMakeLists.txt`, `src/app/views/TakesView.h/.cpp` (`Vocal Align...` reusing active Takes range), `src/app/MainComponent.cpp` (`Edit > Vocal Align (lead to doubles)...`), `resources/guides/recording.json`, `tests/CMakeLists.txt`, `tests/app/ExportTests.cpp`, `README.md`, `Test Scripts Music Studio DAW.md`, `docs/DECISIONS.md` (`ADR-0174`), `docs/HANDOFF.md`.
- **Verified (`feat/p3-d01-vocal-align` → `main` `c75ec42`, PR `#167`):** Pre-merge CI `49593209572` **7/7 PASS** (completing 100% of Phase 3 · Recording & Alignment).

### 4.38 Phase P2-1 · Isolated Control Room / Monitor Bus (`ADR-0175`, `feat/p2-1-control-room`)

- **ADDED (5 files):**
  - `src/dsp/include/ms/dsp/ControlRoom.h`, `src/dsp/src/ControlRoom.cpp` — wait-free, real-time safe live monitor bus with Monitor Level, Dim (`-20 dB`), Mute, Mono, Swap L/R, Invert-L side check, Speaker A/B/C output-pair switching with calibrated trims, 3-band Monitor Room-EQ, and pre-Room-EQ Performer Cue Mix.
  - `src/app/views/ControlRoomDialog.h`, `src/app/views/ControlRoomDialog.cpp` — dedicated Control Room controller window.
  - `tests/dsp/ControlRoomTests.cpp` — DSP functional + TSan concurrent thread stress tests.
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/engine-juce/include/ms/engine/EngineProcessor.h`, `src/engine-juce/src/EngineProcessor.cpp`, `src/app/SetupSettings.h`, `src/app/Studio.h`, `src/app/Studio.cpp`, `src/app/StudioWorkflows.cpp`, `src/app/CMakeLists.txt`, `src/app/views/MixerView.h/.cpp` (`Monitor` button), `src/app/MainComponent.cpp` (`View > Control Room / Monitor Bus...`), `tests/CMakeLists.txt`, `README.md`, `docs/DECISIONS.md` (`ADR-0175`), `docs/HANDOFF.md`.
- **Verified (`feat/p2-1-control-room` → `main` `b85ea6d`, PR `#168`):** Pre-merge CI `49596938948` **7/7 PASS** (incl. TSan concurrent stress & ASan+UBSan).

### 4.39 Phase P2-2 · Non-Destructive Per-Item (Clip) FX Chains (`ADR-0176`, `feat/p2-2-per-clip-fx`)

- **MODIFIED:** `src/model/include/ms/model/Project.h`, `src/model/src/Project.cpp` (`Clip::effects`, `Clip::fxTailSeconds`, `addClipEffect`, `removeClipEffect`, extended `findEffect`), `src/app/ProjectFile.cpp`, `src/engine-juce/include/ms/engine/ProjectPlayer.h`, `src/engine-juce/src/project/ProjectPlayer.cpp` (preallocated `clipFxScratch`, automatic pre-read clip PDC, and `[endBeat, tailEndBeat)` reverb/delay tail rendering), `src/app/views/ArrangementView.cpp` (`Clip FX` submenu), `tests/app/ExportTests.cpp` (`[p2-2][clipfx][export]`), `README.md`, `docs/DECISIONS.md` (`ADR-0176`), `docs/HANDOFF.md`.
- **Verified (`feat/p2-2-per-clip-fx` → `main` `f54a9bb`, PR `#169`):** Pre-merge CI `49602094268` **7/7 PASS**.

### 4.40 Phase P2-3 · Sample-Accurate Hardware MIDI Timestamps & Articulation PDC Lookahead (`ADR-0177`, `feat/p2-3-midi-timestamps-and-articulation-pdc`)

- **MODIFIED:** `src/engine-juce/include/ms/engine/MidiInputQueue.h`, `src/engine-juce/include/ms/engine/EngineProcessor.h/.cpp` (hardware MIDI timestamp preservation & intra-block sample offset stamping), `src/model/include/ms/model/Articulations.h/.cpp` (`maxNegativeLookaheadMs`, `requiredPreRollMs`, `render(..., lookaheadMs)`), `src/engine-juce/src/project/ProjectPlayer.cpp` (bar-1 articulation negative-delay PDC lookahead integration), `tests/engine/MidiInputQueueTests.cpp`, `tests/engine/EngineProcessorTests.cpp`, `tests/engine/ProjectPlayerTests.cpp`, `tests/model/ArticulationsTests.cpp`, `docs/DECISIONS.md` (`ADR-0177`), `docs/HANDOFF.md`.
- **Verified (`feat/p2-3-midi-timestamps-and-articulation-pdc` → `main` `ec02055`, PR `#170`):** Local `947/947` CTest PASS; pre-merge CI `49607927831` **7/7 PASS**.

### 4.41 Phase P2-4 · Phase-Locked Polyphonic Time-Stretch & Asynchronous Tempo Refit (`ADR-0178`, `feat/p2-4-poly-timestretch-and-async-refit`)

- **ADDED:** `src/dsp/include/ms/dsp/PolyTimeStretch.h`, `src/dsp/src/PolyTimeStretch.cpp` (Laroche & Dolson identity phase-locked polyphonic phase vocoder with transient onset phase-reset, stereo phase coherence, and cooperative cancellation), `tests/dsp/PolyTimeStretchTests.cpp` (`[dsp][stretch][p2-4]`).
- **MODIFIED:** `src/dsp/CMakeLists.txt`, `src/app/AudioEdit.h/.cpp` (wired `timeStretched` to `dsp::polyStretch::stretch`, added `tempoStretchTargetFile` and cooperative `cancel` on `fitClipTempo`), `src/app/Studio.h/.cpp` (added `Studio::TempoRefitJob` async background worker with monotonic generation guard, fast-path cached refits, and `isTempoRefitRunning()` / `waitForTempoRefit()`), `tests/CMakeLists.txt`, `docs/DECISIONS.md` (`ADR-0178`), `docs/HANDOFF.md`.
- **Verified (`feat/p2-4-poly-timestretch-and-async-refit` → `main` `d9d1c3c`, PR `#171`):** Pre-merge CI `49613454565` **7/7 PASS**.

### 4.42 Phase P2-5 · Out-of-Process Plugin Hosting Sandbox (`ADR-0179`, `feat/p2-5-plugin-sandbox`)

- **ADDED (3 files):**
  - `src/engine-juce/include/ms/engine/PluginSandbox.h`, `src/engine-juce/src/plugins/PluginSandbox.cpp` — `SandboxedHostedPlugin` (`HostedPlugin` subclass), `loadPluginFileSandboxed(...)`, and `runPluginHostWorker(...)` implementing cross-platform `juce::ChildProcess` + `juce::NamedPipe` length-prefixed binary IPC (`Init`, `Prepare`, `Release`, `Process`, `SaveState`, `LoadState`, `GetParam`, `Shutdown`) for audio, sidechain, MIDI, `HostTransport`, wait-free parameter staging, and state blobs, with real-time crash isolation, bounded block watchdog timeout, clean silence fallback, `hasCrashed()`, `lastProcessCpuMicros()`, and single-shot `onCrash` callback.
  - `tests/engine/PluginSandboxTests.cpp` (`[p2-5][plugins][sandbox]`) — out-of-process `MSTestSine.clap` synthesis, param get/set, state save/load, CPU telemetry, `--crash-after-blocks 2` mid-stream crash isolation, `--hang-on-process` watchdog termination, `PluginPolicy` persistence, and `ProjectPlayer` sandbox integration.
- **MODIFIED:** `src/engine-juce/CMakeLists.txt`, `src/engine-juce/include/ms/engine/PluginPolicy.h`, `src/engine-juce/src/plugins/PluginPolicy.cpp` (`sandboxThirdParty` persistence, `QuarantineReason::sandboxCrash`, `PluginLoadPolicy::sandboxThirdParty` / `sandboxHelperExe` / `onSandboxCrash`), `src/engine-juce/src/project/ProjectPlayer.cpp` (sandboxed third-party instrument & effect loading with clean fallback), `src/app/Main.cpp` (`--plugin-host-worker` entry point), `tests/engine/ProbeHelper.cpp` (`--plugin-host-worker`, `--crash-after-blocks`, `--hang-on-process`), `src/app/Studio.h/.cpp` (`isSandboxThirdParty`, `setSandboxThirdParty`, auto-quarantine on sandbox crash), `src/app/views/ThirdPartyPluginsPage.h/.cpp` (`"Isolate third-party plugins in sandbox process (crash protection)"` checkbox), `tests/CMakeLists.txt`, `docs/DECISIONS.md` (`ADR-0179`), `docs/HANDOFF.md`.
- **Verified (`feat/p2-5-plugin-sandbox` → `main` `d3566f1`, PR `#174`):** Pre-merge CI `49620759801` **7/7 PASS**.

### 4.43 Phase P2-6 · Code-Signed & Notarized Release Pipeline (`ADR-0180`, `feat/p2-6-code-signing-pipeline`)

- **ADDED:** `packaging/macos/entitlements.plist` — minimal macOS Hardened Runtime entitlements for DAW audio input (`com.apple.security.device.audio-input`) and third-party VST3/AU/CLAP/LV2 plugin hosting (`com.apple.security.cs.disable-library-validation`), linted on every macOS CI build via `plutil -lint`.
- **MODIFIED:** `.github/workflows/ci.yml` (secret-gated Windows Authenticode signing via `signtool.exe` + SHA-256 + RFC 3161 `http://timestamp.digicert.com` + `signtool verify /pa /v` + `finally {}` zero-wipe/delete for both `Music Studio.exe` and `MusicStudio-Windows-Setup.exe`; secret-gated macOS Developer ID Hardened Runtime signing, `xcrun notarytool submit --wait`, `xcrun stapler staple`, `spctl --assess --type execute -vv`, ephemeral keychain `EXIT` trap cleanup, and clean ad-hoc fallback when secrets are absent), `docs/BUILDING.md` (secrets table, fallback rules, security hygiene, and local dry-run instructions), `docs/DECISIONS.md` (`ADR-0180`), `docs/HANDOFF.md`.
- **Verified (`feat/p2-6-code-signing-pipeline` → `main` `008e5d3`, PR `#172`):** Pre-merge CI `49616791833` **7/7 PASS**.

### 4.44 Backlog · BL-1 Send-Level Automation (`ADR-0181`, `feat/bl-1-send-automation`)

- **MODIFIED:** `src/model/include/ms/model/Project.h`, `src/model/src/Project.cpp`, `src/model/src/AutomationClips.cpp`, `src/model/src/Routing.cpp` (`AutomationTarget::sendLevel`, `sendTarget` on `AutomationLane`/`AutomationClip`, validation, dB trim, pruning, and channel move/remove/retarget remapping), `src/app/ProjectFile.cpp` (`"sendLevel"` & `sendTarget` JSON round-trip), `src/engine-juce/include/ms/engine/ProjectPlayer.h`, `src/engine-juce/src/project/ProjectPlayer.cpp` (32-sample sub-block send evaluation, per-sample smoothed send gains, pre/post-fader + PDC-aligned send automation), `src/app/Studio.h/.cpp`, `src/app/StudioWorkflows.cpp`, `src/app/views/AutomationUi.h/.cpp`, `src/app/views/ArrangementView.h/.cpp`, `src/app/views/MixerView.cpp`, `src/app/views/RoutingView.cpp`, `src/assistant/src/SongTools.cpp`, `tests/model/AutomationTests.cpp`, `tests/app/ProjectFileTests.cpp`, `tests/app/ExportTests.cpp` (`[bl-1]`), `docs/DECISIONS.md` (`ADR-0181`), `docs/HANDOFF.md`.
- **Verified (`feat/bl-1-send-automation` → `main` `25e6108`, PR `#173`):** Pre-merge CI `49620698412` **7/7 PASS**.

### 4.45 BL-2 · Command Palette (`Ctrl+K`) & Keyboard Shortcut Editor (`ADR-0182`, `feat/bl-2-command-palette-shortcuts`)

- **ADDED (4 files):** `src/app/views/CommandPaletteDialog.h/.cpp` (searchable `Ctrl+K` / `Cmd+K` modal overlay with category pills, fuzzy title match highlighting, and live shortcut badges), `src/app/views/ShortcutsPage.h/.cpp` (`Setup > Shortcuts` editor with filter/scope boxes, live `"Rebind..."` key capture, live conflict warning banner, per-action `"Reset"`, and `"Reset All to Defaults"`).
- **MODIFIED:** `src/app/KeyMap.h/.cpp` (customizable override layer with `detectConflict`, `setOverride`, `clearOverride`, `resetAllOverrides`, JSON `shortcuts.json` persistence, `Action::commandPalette` on `Ctrl+K`/`Cmd+K`, and fuzzy palette search/ranking engine), `src/app/SetupSettings.h/.cpp` (`shortcutsOverridesFile()`), `src/app/views/SetupWindow.h/.cpp` (`Page::shortcuts` rail entry and `shortcutsChanged` hook), `src/app/views/TransportBar.h` (`refreshShortcuts()`), `src/app/MainComponent.h/.cpp` (`Ctrl+K` wiring, `View`/`Help > Command Palette...`, `Setup > Shortcuts...`, full command catalog dispatch), `src/app/CMakeLists.txt`, `tests/app/KeyMapTests.cpp` (`[bl-2][keys]`), `docs/DECISIONS.md` (`ADR-0182`), `docs/HANDOFF.md`.
- **Verified (`feat/bl-2-command-palette-shortcuts` → `main` `323ad8b`, PR `#175`):** Pre-merge CI `49620825102` **7/7 PASS**.

### 4.46 Backlog · BL-3 Mix Snapshots (`ADR-0183`, `feat/bl-3-mix-snapshots`)

- **MODIFIED:** `src/model/include/ms/model/Project.h`, `src/model/src/Project.cpp`, `src/model/src/Routing.cpp` (`MixSnapshotSend`, `MixSnapshotChannel`, `MixSnapshot`, `Project::mixSnapshots`, `captureMixSnapshot`, `applyMixSnapshot`, channel move/remove remapping), `src/app/ProjectFile.cpp` (`mixSnapshots` JSON persistence with backward-compatible empty omission), `src/app/Studio.h`, `src/app/StudioWorkflows.cpp` (1-undo-step `captureMixSnapshot`, `recallMixSnapshot`, `renameMixSnapshot`, `deleteMixSnapshot`), `src/app/views/MixerView.h/.cpp` (Mixer header **Snapshots** button & A/B recall/capture/rename/delete menu), `tests/model/ProjectTests.cpp`, `tests/app/ProjectFileTests.cpp`, `tests/app/ExportTests.cpp` (`[bl-3]`), `docs/DECISIONS.md` (`ADR-0183`), `docs/HANDOFF.md`.
- **Verified (`feat/bl-3-mix-snapshots` → `main` `5520b72`, PR `#177`):** Local `965/965` CTest PASS; pre-merge CI `49628365517` **7/7 PASS**.

### 4.47 BL-4 · Interactive Song Map (`ADR-0184`, `feat/bl-4-interactive-song-map`)

- **MODIFIED:** `src/model/include/ms/model/Arrangements.h`, `src/model/src/Arrangements.cpp` (`SongSection`, `songSections`, atomic `duplicateSection` & `moveSection` across clips, chords, lyrics, tempo points, key changes, markers, and automation), `src/app/Studio.h`, `src/app/Studio.cpp` (1-undo-step `moveSongSection` and `duplicateSongSection`), `src/app/views/ArrangementView.h`, `src/app/views/ArrangementView.cpp` (`ArrangementView::SongMapStrip` above the ruler with click-to-jump, horizontal drag-to-reorder boundary indicator, and right-click duplicate/move/loop menu), `tests/model/ArrangementsTests.cpp` (`[bl-4][arrangements]`), `docs/DECISIONS.md` (`ADR-0184`), `docs/HANDOFF.md`.
- **Verified (`feat/bl-4-interactive-song-map` → `main` `5e49f0c`, PR `#176`):** Local `953/953` CTest PASS; pre-merge CI `49623966816` **7/7 PASS**.

---

## 6. Developer Continuation Runbook (Exact Next Steps)

### Step 1 — Phase 3, Phase P2 (`P2-1`..`P2-6`) & Backlog (`BL-1`..`BL-4`) 100% Complete!
1. **Completed Waves on `main` (`5520b72`):**
   - **Milestones 1–5** (including `5A`–`5D`), **Pre-P2** (`37/37` `"Mr "` built-ins, Third-Party Plugins Manager), **Batches A–C** (`F01`–`F14`), **Production Fixes (`FIX-01`, `FIX-02`)**, **Phase 3 · Recording & Alignment** (`P3-F01`, `P3-D02`, `P3-F02`, `P3-E03`, `P3-D01`), **Phase P2 · Next-Gen DAW Architecture** (`P2-1` Control Room, `P2-2` Per-Item Clip FX, `P2-3` Sample-Accurate MIDI & Articulation PDC, `P2-4` Polyphonic Time-Stretch & Async Tempo Refit, `P2-5` Out-of-Process Plugin Sandbox, `P2-6` Secret-Gated Code-Signed & Notarized Release Pipeline), and **Backlog** (`BL-1` Send-Level Automation, `BL-2` Command Palette & Shortcut Editor, `BL-3` Mix Snapshots, `BL-4` Interactive Song Map) are all **100% merged and verified with 7/7 CI green**.
2. **Next Actionable Steps:**
   1. **Reviewable SemVer `v0.2.0` Release Approval & Tag:** Run `node scripts/propose-release.mjs --json` (`0.1.0 -> 0.2.0`, `bump: "minor"`). Upon maintainer approval of the `v0.2.0` release proposal (and triage of pre-Conventional-Commit history), apply the `VERSION 0.2.0` bump in `CMakeLists.txt` and push annotated tag `v0.2.0` to trigger the CI `publish-version` job (`ADR-0110`, `ADR-0169`).
   2. **Optional `P2-6` Code-Signing & Notarization Secrets Activation:** Populate the eight optional GitHub Actions repository secrets (`WINDOWS_CERT_PFX_BASE64`, `WINDOWS_CERT_PASSWORD`, and the six Apple Developer ID / notarization secrets documented in `docs/BUILDING.md`) to activate production Windows Authenticode and macOS notarized downloads automatically (`ADR-0180`).
   3. **Future Architectural Enhancement:** Out-of-process native plugin GUI embedding (`createEditor()` for sandboxed third-party plugins, explicitly deferred from `ADR-0179`).
- **Closed Superseded PRs:**
  - **PR #54** (`claude/qa-stems-session`) closed as superseded (mixer expanded to 125+1 via `ADR-0069`, true-peak limiter and disk streaming already landed on `main`; remote branch deleted).

---

## 7. Build, Test & Environment Quick Reference

- **Windows (Visual Studio 2022 / Ninja + MSVC):**
  ```powershell
  # Build with tests (no ASIO SDK required for local/CI dev):
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMS_WITH_ASIO=OFF -DMS_LTO=OFF -DMS_BUILD_TESTS=ON
  cmake --build build --parallel
  ctest --test-dir build --output-on-failure
  ```
- **Linux Sanitizers (matches CI `.github/workflows/ci.yml:305-384`):**
  ```bash
  # ASan + UBSan:
  cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer" \
    -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
  cmake --build build-asan --parallel --target ms_core_tests ms_model_tests ms_dsp_tests ms_engine_tests
  # TSan:
  ./build-tsan/tests/ms_dsp_tests "[threads]" && ./build-tsan/tests/ms_engine_tests "[rtsafety]"
  ```
- **Optional Runtime Dependencies (tests skip gracefully when absent):**
  - `LAME` (for MP3 export test in `ExportTests.cpp:553`)
  - `FFmpeg` + `MS_QA_VIDEO` fixtures (for video QA tests in `QaScriptTests.cpp:1904`)
- **Reference Real-Stem QA Dataset (STRICTLY READ-ONLY — never write caches or bounces inside):**
  - `D:\Users\daniel\OneDrive\Personal\0_Singles\213_Door Half-Open\Stems` (9 multitrack 48 kHz / 16-bit stereo WAVs, 106 BPM, Key D, 146.52 s). Direct all temporary bounces/builds to `%TEMP%`.
