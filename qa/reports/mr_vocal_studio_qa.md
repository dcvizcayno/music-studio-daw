# Mr. Vocal Studio (`EffectType::mrVocalStudio`, `ADR-0194`) - Independent QA Report

- **Effect:** Mr. Vocal Studio, 16-slot reorderable vocal rack, smart analysis, Reference Match, 8-voice harmony expansion, Vocal Moments, and approval-based assistant (`EffectType::mrVocalStudio`, id `native:mr_vocal_studio`, `ADR-0194`)
- **Branch:** `feat/mr-vocal-studio` (base `main` at `b6e4d46`, worktree uncommitted at time of QA)
- **Role & Method:** Independent READ-ONLY QA (`vs-qa`, 5th and final worker). Zero edits to `src/**`, `tests/**`, `resources/**`, `docs/**`, or `README.md`. Only this report (`qa/reports/mr_vocal_studio_qa.md`) was written inside the repository; all screenshots, temporary CLI outputs, and browser check scripts live outside git in external run directory `r-20261216-2315-mr-vocal-studio/qa-shots/`.
- **Binary Under Test:** `build/src/app/MusicStudio_artefacts/Release/Music Studio.exe` (Release, linked `2026-12-16 23:57:06`, verified newer than the latest source edit `src/dsp/src/MrVocalStudioAnalysis.cpp` at `23:44:48`).

## VERDICT: PASS_WITH_CONDITIONS

| Metric | Result |
|---|---|
| Open Critical defects | `0` |
| Open High defects | `0` |
| Open Medium defects | `0` |
| Open Low advisories | `3` (`L-1`, `L-2`, `L-3` in Section 7) |
| Full Release CTest (`ctest --test-dir build -C Release --output-on-failure -j 4`) | **1182 passed, 0 failed, 6 skipped** (optional LAME/FFmpeg/ffprobe) / **1188 total** (`52.99 s`) |
| Focused `[vocalstudio]` DSP + Factory Banks | `63,069` assertions / `15` cases PASS; `[factoryBanks]` `1,137,787` assertions / `11` cases PASS |
| MSVC AddressSanitizer (from `test-receipt.md`) | `63,069` assertions / `15` cases PASS, `0` ASan errors / `0` leaks |
| Performance `[.perf][vocalstudio-perf]` (48 kHz / 128 smp, `2.667 ms` deadline) | `0 / 1500` overruns across all 4 modes (1-rack Mixing `4.76%`, 8-rack Mixing `38.04%`, 1-rack Tracking `4.34%`, 8-rack Tracking `36.07%`) |
| WCAG 2.2 AA Contrast (`node tools/design/contrast.mjs`) | **PASS** (`14/14` Looks + `7` chord degrees) |
| Factory preset parity (JSON vs `BuiltInPresets.cpp`) | **111 / 111** exact match (`977` parameter values compared, `0` mismatches) |
| Native screenshots visually inspected | **20 / 20** (`19` `mr-vocal-studio-*.png` + `91-looks-porcelain.png`, fresh capture of `402` PNGs) |
| External reference HTML studies (headless Edge CDP offline) | **3 / 3 PASS** (`0` console errors, `0` uncaught exceptions, `0` external network requests) |
| Human ear auditioning (`111` factory presets + `12` Vocal Moments) | **PENDING (user-side human listening required)** |
| Remote community sharing (`VS-20`) | **BLOCKED (no configured online service; local portable JSON import/export PASS)** |

**Conditions:** (1) Human listening pass on real vocal and instrument takes covering the `111` factory presets and `12` Vocal Moments (**PENDING**). (2) Remote community sharing for `VS-20` remains **BLOCKED** pending a configured online service (local portable JSON import/export is implemented and verified **PASS**). Neither condition indicates a code, stability, or regression defect.

---

## 1. Static & Clean-Room Hygiene Audit

Scope: `47` modified/untracked files in `git status --short` (excluding `qa/reports/`). Modified files were inspected via `git diff -U0 HEAD`; untracked files were scanned in full.

| Check | Result |
|---|---|
| `git status --short` clean-room check | **PASS** - `0` reference HTML files (`Mr-Vocal-Studio-0*.html`), `0` tracked `build/` files, `0` temp junk |
| `git diff --check` | **PASS** (exit `0`) |
| Third-party brand/product/vendor name scan across all `47` added/modified files (deny-list of competitor vocal suite, tuning, resonance-control, and DAW plugin vendors) | **PASS** - `0` competitor brand/product hits (the only `2` literal word matches in added lines are the English color adjective `"Soft slate gallery with cobalt signal"` for the `gallery-soft` Look in `src/app/Theme.cpp` and `docs/DESIGN.md`) |
| Hardcoded hex colours (`#RGB`, `#RRGGBB`, `0xRRGGBB`, `0xAARRGGBB`) and `juce::Colours::` in `src/app/views/MrVocalStudioView.h/.cpp` and added lines of `MainComponent.cpp`, `LooksView.h/.cpp`, `VocalHarmonyView.h/.cpp` | **PASS** - `0` violations |
| Non-ASCII byte scan in `MrVocalStudio*`, `MrVocalStudioView.*`, `MrVocalStudioTests.cpp`, `resources/presets/mr_vocal_studio_presets.json`, `resources/guides/mr-vocal-studio.json`, `docs/DECISIONS.md`, `docs/DESIGN.md`, and newly added text in `README.md` | **PASS** - `0` non-ASCII bytes in all code, test, preset, guide, and `DECISIONS.md`/`DESIGN.md` files (`1` UTF-8 em-dash in newly added line of `docs/HANDOFF.md`, logged as Low `L-1`) |
| Private user paths inside added lines and new tracked files | **PASS** - `0` hits (`4` pre-existing references in untouched historical sections of `docs/HANDOFF.md`) |
| Preset parity (`resources/presets/mr_vocal_studio_presets.json` vs `src/dsp/src/BuiltInPresets.cpp` `// BEGIN mrVocalStudio`..`// END mrVocalStudio`) | **PASS** - **111:111** exact match on `id`, `name`, `group`/`category`, `description`, `readOnly: true`, and all `977` parameter values (`0` mismatches, `111` unique IDs, `111` unique names across `12` groups: Utility 1, Lead Vocals 12, Rap & Hip-Hop 10, R&B & Soul 8, Rock & Alternative 8, Backing Vocals 8, Harmonies & Doubles 14, Ad-libs 10, Creative FX 12, Live & Acoustic 8, Vocal Restoration 8, Instruments 12) |
| Instrument presets `I01..I12` safety check | **PASS** - `0` violations; Tune, formant, harmony, rider, breath, and `followSongKey` are strictly OFF (`0` or absent) across all `12` instrument presets |
| `resources/chains/signal_chains.json` slot caps | **PASS** - `leadVocal` chain has `9` inserts (`<= 9`, no Vocal Studio insert); `vocals` bus has `5` inserts (`<= 10`: `compressor, mrCompero(b), mrFabPi(b), mrSoother(b), mrVocalStudio(b)` with optional bypassed hook) |
| `resources/guides/mr-vocal-studio.json` | **PASS** - valid JSON, `id = "mr-vocal-studio"`, `10` plain-English steps, pure ASCII, `0` leaked internal parameter or preset IDs |

---

## 2. Independent Test Execution, Perf, Contrast, Validation & CLI

Every command below was re-executed independently by `vs-qa` on the final worktree (MSVC ASan result verified from `r-20261216-2315-mr-vocal-studio/test-receipt.md`).

| Gate / Suite | Command | Result | Exact Measured Output |
|---|---|---|---|
| App CLI `--version` | `Start-Process 'Music Studio.exe' -ArgumentList '--version', <temp> -Wait -PassThru` | **PASS** | Exit `0`, `Mr Music Studio 0.1.0 (Local build, build b6e4d46)` |
| Full Release CTest | `ctest --test-dir build -C Release --output-on-failure -j 4` | **PASS** | **1182 passed, 0 failed, 6 skipped** (optional LAME/FFmpeg/ffprobe) / **1188 total** (`52.99 s`) |
| DSP `[vocalstudio]` | `build\tests\Release\ms_dsp_tests.exe "[vocalstudio]"` | **PASS** | `63,069` assertions in `15` test cases |
| DSP `[factoryBanks]` | `build\tests\Release\ms_dsp_tests.exe "[factoryBanks]"` | **PASS** | `1,137,787` assertions in `11` test cases (`47` effects, `853` shared, `876` total, `111` Vocal Studio) |
| DSP Performance `[.perf][vocalstudio-perf]` | `build\tests\Release\ms_dsp_tests.exe "[.perf][vocalstudio-perf]" -s` | **PASS** | `4` assertions in `1` test case, `0 / 1500` overruns across all `4` modes (table below) |
| Model `[vocalstudio]` | `build\tests\Release\ms_model_tests.exe "[vocalstudio]"` | **PASS** | `64` assertions in `1` test case (`1-8` voice model, `1-4` voice preserved) |
| SongFile / Guides / Chains `[vocalstudio]` | `build\tests\Release\ms_songfile_tests.exe "[vocalstudio]"` | **PASS** | `12,152` assertions in `3` test cases |
| Export 8-Voice Harmony `[vocalstudio]` | `build\tests\Release\ms_export_tests.exe "[vocalstudio]"` | **PASS** | `74` assertions in `1` test case |
| Engine `[vocalstudio]` | `build\tests\Release\ms_engine_tests.exe "[vocalstudio]"` | **PASS** | `58` assertions in `1` test case (PDC, Tracking/Mixing switch, bypass null, external sidechain to nested `mrSoother`, offline export parity) |
| Assistant & CO-PRODUCER | `build\tests\Release\ms_assistant_tests.exe` | **PASS** | `1,068` assertions in `58` test cases |
| EffectPicker Regression | `build\tests\Release\ms_effect_picker_tests.exe` | **PASS** | `1,346` assertions in `5` test cases (`47` built-in effects) |
| MSVC AddressSanitizer (receipt-verified) | `ms_dsp_tests.exe "[vocalstudio]"` (`/EHsc /fsanitize=address /Zi` in `test-receipt.md`) | **PASS** | `63,069` assertions in `15` test cases, `0` ASan findings / `0` leaks |
| WCAG 2.2 AA Contrast | `node tools/design/contrast.mjs` | **PASS** | Exit `0`, **14/14 Looks + 7 chord degrees PASS** |
| Workspace Schema Validator | `node scripts/validate.mjs` | **PASS** | Exit `0`, `PASS` (`8` roles, `4` skills, `3` contracts) |
| Node Unit Tests | `node --test scripts/tests/*.test.mjs` | **PASS** | Exit `0`, **32 / 32 passed, 0 failed** |

### Independent Real-Time Performance Measurements (`48 kHz` / `128` samples, `2.667 ms` deadline, `1500` blocks)

| Configuration | Avg Block (ms) | Worst Block (ms) | CPU % of Deadline | Overruns |
|---|---|---|---|---|
| 1-rack Mixing | `0.1269 ms` | `0.2743 ms` | `4.76%` | `0 / 1500` |
| 8-rack Mixing | `1.0143 ms` | `1.4727 ms` | `38.04%` | `0 / 1500` |
| 1-rack Tracking | `0.1157 ms` | `0.1925 ms` | `4.34%` | `0 / 1500` |
| 8-rack Tracking | `0.9620 ms` | `1.4468 ms` | `36.07%` | `0 / 1500` |

### Verified Impulse Latency @ `48 kHz` (`VS-12`)

- **Tracking Mode (PitchTune active):** `96` samples (`2.00 ms`, inside `1.5-3.0 ms` target); `trackingActive = true`, `trackingSubstitutionsMask != 0`.
- **Tracking Mode (unity / nested `mrSoother` `lowLatency=1`):** `0` reported / `0` impulse-measured samples (`0.00 ms`).
- **Mixing Mode (nested `mrSoother` spectral active):** `1024` reported / `1024` impulse-measured samples (`21.33 ms`); leaving Tracking restores full Mixing `quality`, `phase`, and `1024`-sample latency.
- **Mixing Mode (PitchTune + Soother + Limiter):** `1856` samples (`38.67 ms`).

---

## 3. Requirements Verification Matrix (`VS-01..VS-20` + Section 4.1)

| Req | Feature / Contract | Status | Independent Evidence |
|---|---|---|---|
| **Sec 4.1** | Nested `03b mrSoother` parity vs standalone, external key safety, Tracking `0`-smp & Mixing restore, non-persisted Delta/Key/Band listen, all `44` presets | **PASS** | `ms_dsp_tests [vocalstudio]` (`L447`, `< -100 dBFS` null at `44.1 / 48 / 96 / 192 kHz`), `ms_engine_tests [vocalstudio]` (external sidechain routing), UI verified in `02 Quick Mix` & `03 Signal Rack` (bypassed by default) |
| **VS-01** | Smart Vocal Analyze across clean, harsh/sibilant, noisy, silent takes; non-accumulating gain trim | **PASS** | `ms_dsp_tests [vocalstudio]` (`L696`), UI verified in `01 Vocal Desk` |
| **VS-02** | Vocal register & pitch confidence profiling with manual override | **PASS** | `ms_dsp_tests [vocalstudio]` (`L696`), UI readout `Register: Mid` verified |
| **VS-03** | Sibilant centroid learning (`0-5` narrow cuts + `<= 1` broad fill) | **PASS** | `ms_dsp_tests [vocalstudio]` (`L696`), UI readout `Sibilance: 6800 Hz`, `Auto EQ: 3 cuts` verified |
| **VS-04** | Primary & Creative 6-knob macro banks independent without driving `mrSoother` depth | **PASS** | `ms_dsp_tests [vocalstudio]` (`L780`), UI verified in `vocal-desk` vs `creative-bank` screenshots |
| **VS-05** | Click-free non-persisted Solo restoring prior bypasses; Unlink freeze & jump-free Relink | **PASS** | `ms_dsp_tests [vocalstudio]` (`L780`), UI `S`/`L`/`K` controls verified in `03 Signal Rack` |
| **VS-06** | Moving-ring routing opt-in unchecked by default + bus conflict notice | **PASS** | `ms_dsp_tests [vocalstudio]` (`L696`), UI `Mr. Soother: Opt-in (Off)` verified |
| **VS-07** | Non-accumulating `Analyzer Mix` (`0%..100%`) independent of rack `Mix` & `Match Strength` | **PASS** | `ms_dsp_tests [vocalstudio]` (`L696`), UI `Analyzer Mix 100%` verified |
| **VS-08** | Full-Chain Reference Match candidate render & distance verification (`mrSoother` held unchanged) | **PASS** | `ms_dsp_tests [vocalstudio]` (`L905`), UI `04 Reference Match` verified |
| **VS-09** | Silent/ambiguous `Insufficient evidence`, Cancel & Restore Previous exactness | **PASS** | `ms_dsp_tests [vocalstudio]` (`L905`), UI `Insufficient evidence` badges, `Cancel`, `Restore Prev` verified |
| **VS-10** | Safe input trim, ceiling `<= 0.1 dB`, bounded `+/-6 dB` Level Match & silence refusal | **PASS** | `ms_dsp_tests [vocalstudio]` (`L299`, `L696`), UI `Level Match` & `Safety Ceiling` verified |
| **VS-11** | `16`-slot reorderable rack preserving `childId`, rejecting self-nesting and `>16` slots | **PASS** | `ms_dsp_tests [vocalstudio]` (`L780`), UI `13 / 16 Slots` + `^`/`v` + `+ Add Stage`/`Duplicate`/`Remove` verified |
| **VS-12** | Tracking vs Mixing impulse latency exact agreement, PDC alignment, Mixing restore | **PASS** | `ms_dsp_tests [vocalstudio]` (`L1002`), `ms_engine_tests [vocalstudio]`, UI `Mixing` mode toggle & latency readout verified |
| **VS-13** | Smart Key Finder C major & A minor ranking, relative key, percussion/silence flagging, manual override | **PASS** | `ms_dsp_tests [vocalstudio]` (`L1069`), UI `Smart Key Finder` & `Song Key` verified |
| **VS-14** | 1-8 voice Harmony Builder expansion (`mute`, `solo`, `pan`, `formant`, `timing`, 8 MIDI + 8 WAV), preserving 1-4 voice songs | **PASS** | `ms_model_tests [vocalstudio]` (`64` assertions), `ms_export_tests [vocalstudio]` (`74` assertions) |
| **VS-15** | All `12` Vocal Moments (pre-roll, tails, fades, clamping, dry bypass) | **PASS** (automated) / **PENDING** (human ear) | `ms_dsp_tests [vocalstudio]` (`L1138`), UI `05 Moments` 4x3 grid verified |
| **VS-16** | Vocal Stabilizer broad tonal tilt smoothing distinct from Rider & Soother | **PASS** | `ms_dsp_tests [vocalstudio]` (`L1203`), UI `Stabilizer 22%` verified |
| **VS-17** | Adaptive Breath Control attenuating breaths while protecting voiced vowels | **PASS** | `ms_dsp_tests [vocalstudio]` (`L1247`), UI `Breath Atten +4.0 dB` verified |
| **VS-18** | Custom Assistant Flow validation, serialization, deterministic offline execution | **PASS** | `ms_dsp_tests [vocalstudio]` (`L1289`), `ms_assistant_tests` (`1,068` assertions) |
| **VS-19** | `111` factory presets (`Init` + `V01..V98` + `I01..I12`), `111:111` JSON parity, `10`-slot mixer cap, `12` guides | **PASS** (automated) / **PENDING** (human ear) | `ms_dsp_tests [vocalstudio]` (`L1435`), `[factoryBanks]`, `ms_songfile_tests [vocalstudio]`, independent `111:111` audit script (`0` mismatches) |
| **VS-20** | Singer Profiles, Portable Exchange JSON round-trip, hostile payload & `320`-state fuzz rejection; remote community sharing | **PASS** (local JSON) / **BLOCKED** (remote sharing) | `ms_dsp_tests [vocalstudio]` (`L1325`), UI `Save Copy` / `Export JSON` / `Import JSON` verified; no configured online service for remote sharing |

---

## 4. Fresh Native `--screenshots` Capture & Visual Inspection

Fresh capture executed via `Music Studio.exe --screenshots <external qa-shots/native>`: **402 PNGs**, exit `0`, `69.13 s`. All **20** target captures (`19` `mr-vocal-studio-*.png` + `91-looks-porcelain.png`) were opened and visually inspected:

| Screenshot | Visual Inspection Finding |
|---|---|
| `mr-vocal-studio-vocal-desk-studio-night.png` | **PASS** - Header, 6 workspace tabs, spectrum/pitch curve (`Pitch: D4 (293.7 Hz) \| Song Key: C Major \| 92 BPM \| Latency: 16.0 ms`), action buttons, `Analyzer Mix`/`Stabilizer`/`Breath Atten` sliders, proposal box (`Mr. Soother: Opt-in (Off)`), and Primary 6-knob dock render crisply with zero clipping or overlap. |
| `mr-vocal-studio-quick-mix-studio-night.png` | **PASS** - 4 macro cards (`Dynamics`, `Tone & Mr. Soother` noting `03b Mr. Soother (Bypassed Default)`, `Space`, `SFX & Motion`) with `On`/`Off`, `Solo`, `In Rack` and live readouts cleanly aligned. |
| `mr-vocal-studio-signal-rack-studio-night.png` | **PASS** (`L-2` polish note) - 16-slot rack (`13 / 16 Slots | Latency: 768 smp / 16.0 ms`), stages `01 PitchTune`..`10 Space` (`03b Mr. Soother` Off), `S`/`L`/`K`/`^`/`v`, metering strip, and 6-parameter inspector. Zero clipping/overlap; inspector header displays internal `(fetCompressor)` and `ID: s04_fet` (`L-2`). |
| `mr-vocal-studio-reference-match-studio-night.png` | **PASS** - `What changes` (`Mr. Soother held unchanged by default`, checkboxes) beside `How close (Verified Render)` (`Loudness delta: 9.7 LU`, 5 metric cards with `Further`, `No change`, `Insufficient evidence` badges), `Accept Match`, `Cancel`, `Restore Prev`. |
| `mr-vocal-studio-moments-studio-night.png` | **PASS** - Selected Moment header (`Last Word Echo`, `Pre-roll: 0.00 s \| Tail: 1.60 s \| Fade: 15 ms \| Reversible timeline edit`), `Apply Moment`, phrase bar, and all `12` Moments in a balanced 4x3 grid. |
| `mr-vocal-studio-preset-library-studio-night.png` | **PASS** - `All (111)`, all categories, `Favorites`, `5` Signature Collections, `Save Copy` / `Export JSON` / `Import JSON`, `Showing 111 of 111 factory presets (read-only) \| Singer Profile: Default`, factory list with star toggles. |
| `mr-vocal-studio-creative-bank-studio-night.png` | **PASS** - Creative 6-knob bank (`Tune`, `Width`, `Space`, `Punch`, `Motion`, `Mix`) cleanly replaces Primary bank without layout shift. |
| `mr-vocal-studio-bypassed-studio-night.png` | **PASS** - Header toggles to `Bypass`, spectrum shows clear `BYPASSED (DELAY-ALIGNED DRY)` pill with strong contrast. |
| `mr-vocal-studio-help-studio-night.png` | **PASS** - Built-in `10`-step guide opens in plain English, legible contrast, zero internal parameter IDs. |
| `mr-vocal-studio-75-studio-night.png` | **PASS** - Proportional `75%` scale with corner resize handle; all controls remain aligned and legible, zero clipping. |
| `mr-vocal-studio-50-compact-studio-night.png` | **PASS** (`L-3` note) - Compact `50%` scale stays completely inside bounds with zero clipping or overlap; micro captions shrink to ~5-6 px (`L-3`). |
| `mr-vocal-studio-100-porcelain.png`, `-paper-atelier.png`, `-paper-atelier-soft.png`, `-gallery-soft.png`, `-linen-soft.png`, `-dusk-rose.png`, `-sea-glass.png`, `-high-contrast.png` | **PASS** - All `8` additional Looks (`4` new v4 light/soft Looks + `Paper Atelier`, `Dusk Rose`, `Sea Glass`, `High Contrast`) follow theme tokens cleanly with crisp WCAG 2.2 AA contrast and zero hardcoded colour bleed. |
| `91-looks-porcelain.png` | **PASS** - Looks Picker renders all `14` Looks cleanly in a `5 + 5 + 4` grid (`Porcelain` marked `in use`), `MAKE YOUR OWN` passes all `17` contrast checks, and browser sidebar confirms `BUILT-IN EFFECTS 47`. |

---

## 5. Offline Desktop Browser Check (Headless Edge CDP) on External Reference HTML Studies

Executed read-only against the `3` external HTML reference studies using headless Microsoft Edge (`159.0.4402.55`) over Chrome DevTools Protocol (`--disable-background-networking`, `file://` URLs only). None of the HTML files were copied into or committed to the repository.

| Reference HTML Study | Console Errors | Uncaught Exceptions | External Network Requests | 6-Tab Live Switching | Preset Search Filter | A/B Toggle | 14-Look Switcher | Narrow Viewports (`820` / `760` / `640 px`) |
|---|---|---|---|---|---|---|---|---|
| `Mr-Vocal-Studio-01-Vocal-Desk.html` | `0` | `0` | `0` | **PASS** (`6/6` live) | **PASS** (`4345` -> filtered -> `4345`) | **PASS** (`A <-> B`) | **PASS** (`14/14` distinct BGs) | **PASS** (`0 px` overflow) |
| `Mr-Vocal-Studio-02-Signal-Rack.html` | `0` | `0` | `0` | **PASS** (`6/6` live) | **PASS** (`4331 -> 1050 -> 4331`) | **PASS** (`A <-> B`) | **PASS** (`14/14` distinct BGs) | **PASS** (`0 px` overflow) |
| `Mr-Vocal-Studio-03-Preset-Library.html` | `0` | `0` | `0` | **PASS** (`6/6` live) | **PASS** (`4362 -> 1081 -> 4362`) | **PASS** (`A <-> B`) | **PASS** (`14/14` distinct BGs) | **PASS** (`0 px` overflow) |

---

## 6. Open Conditions & Honest Scope Notes

1. **Human Ear Auditioning - `PENDING (user-side human listening required)`:** Automated null tests, frequency/dynamics assertions, preset finiteness checks, and CPU benchmarks verify mathematical correctness and real-time stability, but cannot substitute for human listening evaluation of all `111` factory presets and `12` Vocal Moments on real vocal and instrument stems.
2. **Remote Community Sharing (`VS-20`) - `BLOCKED (no configured online service; local portable JSON import/export PASS)`:** Local Singer Profile and Portable Exchange JSON round-trip, version handling, and hostile payload / fuzz rejection are verified **PASS**; remote community sharing requires an external online backend service not configured in this local build.
3. **MSVC ASan Verification:** Re-verified from `r-20261216-2315-mr-vocal-studio/test-receipt.md` (`63,069` assertions / `15` test cases, `0` findings); QA did not rebuild a separate ASan tree, and instead independently re-ran the full Release CTest suite, all focused test binaries, performance benchmarks, CLI, Node gates, and screenshot captures.

---

## 7. Defect & Advisory Register

- **Critical:** `0`
- **High:** `0`
- **Medium:** `0`
- **Low (`3` non-blocking advisories):**
  - **L-1 (Hygiene):** `docs/HANDOFF.md` contains `1` UTF-8 em-dash (`U+2014`) on the newly added `- **TESTS ...` summary line. All code, tests, presets, guides, `docs/DECISIONS.md`, `docs/DESIGN.md`, and newly added text in `README.md` are `100%` pure ASCII.
  - **L-2 (UI Polish):** In `03 Signal Rack`, the stage inspector header displays the internal effect key and slot id (`04 Mr FET (fetCompressor)` and `ID: s04_fet | Active | Macro Linked`); consider hiding internal keys behind plain display names in a follow-up pass. All parameter sliders, meters, cards, and guides use plain human labels.
  - **L-3 (Compact Scale Readability):** At `50%` scale (`mr-vocal-studio-50-compact-studio-night.png`), layout framing has zero clipping or overlap, but secondary captions shrink to ~5-6 px (consistent with existing `50%` compact views).
