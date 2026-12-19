# Mr Music Studio v5.1 — Hover-Wheel Regression & 47-Plugin QA Audit Dossier

**Audit Baseline:** `main @ ee0349943bc6afa3443538ee84da8498d2cf1aae`  
**Published GitHub Latest Release:** `Mr Music Studio Build 520 (ee03499)` (`tag: build-520-ee03499`, published `2026-12-19T06:32:34Z`)  
**Direct Windows Installer (`releases/latest`):** `https://github.com/dcvizcayno/music-studio-daw/releases/latest/download/MusicStudio-Windows-Setup.exe`  
- Verified `HTTP 200`, `36,480,800` bytes  
- SHA-256: `90e0719b84d5a312d25a05ef006330f4a90d65a43d01a40958846d6cfa7b5927`  
**Direct Windows Portable (`releases/latest`):** `https://github.com/dcvizcayno/music-studio-daw/releases/latest/download/MusicStudio-Windows-Portable.zip`  
- `40,606,816` bytes  
- SHA-256: `0e31d3247c7593c4302aff5d1e340ee78de0385f86539791f8f6db2e55fa9a4c`  
**Prepared for External QA / Audit (Claude / ChatGPT / Maintainer Review)**

---

## 1. Chronological Incident, Fix & Publication Timeline

| Build / PR | Commit SHA | Event / Root Cause | CI / Publication Outcome |
|---|---|---|---|
| **Build 514** (PR #201) | `d826a4a` | Wave 6 landed (`Mr Vocal PitchTune v5.1` + DAW-only retirement of built-in `mrVocalStudio`, standalone VST3 untouched). `MrCompressorView.cpp:993` and 12 other built-in editors still had `! hasKeyboardFocus(...)` wheel guards, `setScrollWheelEnabled(false)`, or missing fader `mouseWheelMove`. | Published to `releases/latest` (`build-514-d826a4a`). User reported failure on installed `C:\Program Files\Music Studio\Music Studio.exe` (`Build 514`, SHA-256 `EFB1AA4CA6614E73BFCAB142E15E704195A38F409F111EDA2166A90AE5837A91`). |
| **PR #202** | `949d955` | Removed `! hasKeyboardFocus(...)` wheel guards across 9 editors (`Mr Compressor`, `Mr Reverb`, `Mr Britie`, `Mr Denoise`, `Mr Delay`, `Mr Space Reverb`, `Mr Chorus`, `Mr Transient Shaper`, `Mr De-esser` sliders/fader), re-enabled `setScrollWheelEnabled(true)` on `Mr Saturator` & `Mr Pitch Shifter`, added hover `mouseWheelMove` to `Mr Phaser::MixSlider` & `Mr Vocal Rider` faders. | PR CI passed 7/7. **`main` Build 516 (`runs/50381703427`)** passed `Windows (MSVC)` (`1,361` tests, portable artifact `17265010910`), **but** failed `Linux (GCC)` on pre-existing `1021 - P3-F01: InputHistoryLog` (`42 < 200` blocks), skipping `Publish latest build`. `releases/latest` remained stuck on Build 514. |
| **PR #203** | `93ab8e5` | Applied `Mr-Compressor-Hover-Wheel-Test.patch` (`[compressor-dials]`), proved red-to-green against old guard, added 100% 47-plugin per-control Win32 peer suite (`tests/app/AllPluginsHoverWheelTests.cpp`, `[all-47-controls]`), and fixed 4 additional control-level bugs uncovered by that suite (`Mr De-esser` Lift/Tame `isMouseButtonDown()` drop, `Mr. Soother` zero-delta decrement, `Mr Tuner` faceplate A4 `RefPill` missing wheel handler, `ui::Knob` skewed-slider zero-delta nudge). | PR CI (`runs/50449006725`) passed **7/7** on first run (`Windows (MSVC)` `1,363/1,363` incl. Tests `#1311`, `#1312`, `#1333`). `main` run `50451242422` hit a 0.38 ms timing blip on macOS (`MrSaturatorViewTests:754`, `20.38 ms < 20.0 ms`). |
| **PR #204** | `ee03499` | Fixed the Linux `P3-F01: InputHistoryLog` tight `std::this_thread::yield()` spin-count bailout (`tests/dsp/AudioLogTests.cpp:249-256`) using a bounded 5s `steady_clock` deadline + `100us` backoff after 100 tight concurrent iterations **without weakening any assertion** (`blocksWritten >= 200`, exact frame count, `droppedBlocks == 0`, `!hasGaps()`). Verified 10/10 consecutive local runs. | PR CI (`runs/50451433472`) passed **7/7** on first run. **`main` Build 520 (`runs/50453235385`)** passed **ALL jobs** (`Choose systems`, `TSan`, `ASan + UBSan`, `Linux (GCC)`, `Windows (MSVC)`, `macOS (Apple Silicon)`, **`Publish latest build`**, `Install latest build on macOS`). Published **`build-520-ee03499`** to `releases/latest`. |

---

## 2. Red-to-Green Proof of `Mr-Compressor-Hover-Wheel-Test.patch`

Executed on `tests/app/MrCompressorViewTests.cpp` (`[compressor-dials]`):
1. `git apply --check Mr-Compressor-Hover-Wheel-Test.patch` -> exit `0` on `949d955`.
2. **On fixed `949d955`:** `ms_v51_plugins_ui_tests.exe "[compressor-dials]"` -> **PASS (`456 / 456` assertions, exit `0`)**.
3. **With old `! hasKeyboardFocus (false)` guard temporarily restored in `src/app/views/MrCompressorView.cpp:993`:** `ms_v51_plugins_ui_tests.exe "[compressor-dials]"` -> **FAIL (`41 / 456` assertions failed across all 10 dials: `input`, `sat`, `threshold`, `knee`, `ratio`, `attack`, `release`, `hold`, `makeup`, `mix` + LIMIT-return, exit `42`)**.
4. **After restoring fixed handler (`git checkout -- src/app/views/MrCompressorView.cpp`, empty diff):** `ms_v51_plugins_ui_tests.exe "[compressor-dials]"` -> **PASS (`456 / 456` assertions, exit `0`)**.

---

## 3. Exact Production Code Changes Audited (PR #202 + PR #203 + PR #204)

### PR #202 (`949d955`)
- `src/app/views/MrCompressorView.cpp:993` — Removed `! hasKeyboardFocus (false)` from `DialControl::mouseWheelMove`.
- `src/app/views/MrReverbView.cpp:611` — Removed `! hasKeyboardFocus (false)` from `DialWidget::mouseWheelMove`.
- `src/app/views/MrBritieView.cpp:1030` — Removed `! hasKeyboardFocus (true)` guard from `Dial::mouseWheelMove`.
- `src/app/views/MrDenoiseView.cpp:575` — Removed `! hasKeyboardFocus (false)` from `DialWidget::mouseWheelMove`.
- `src/app/views/EffectEditor.cpp`:
  - `TransientShaperPresenter::KnobInputGuard::mouseWheelMove` — Removed `! e.eventComponent->hasKeyboardFocus (false)`.
  - `SpaceReverbPresenter::DecayScrubPanel::mouseWheelMove` & `SpaceDialControl::mouseWheelMove` — Removed `! hasKeyboardFocus (true)`.
  - `DelayPresenter::DelayDial::mouseWheelMove` — Removed `! hasKeyboardFocus (false)`.
  - `ChorusPresenter::KnobInputGuard::mouseWheelMove` & `BlendFader::mouseWheelMove` — Removed `! hasKeyboardFocus (false)`.
  - `PhaserPresenter::MixSlider` — Added unfocused `mouseWheelMove` with paired automation gestures and undo.
  - `SaturatorPresenter` & `PitchShiftPresenter` — Changed `c->knob.setScrollWheelEnabled (false)` -> `true`.
  - `DeEsserPresenter::TrackSlider::mouseWheelMove` & `DeclickAmountFader::mouseWheelMove` — Removed `! hasKeyboardFocus (false)`.
- `src/app/views/MrVocalRiderView.h/.cpp` — Added `MrVocalRiderView::mouseWheelMove` for `outputFaderRect` and `riderFaderRect` (guarded by `isManualRiderEditable()` so automatic Real-Time Ride stays protected).

### PR #203 (`93ab8e5`)
- `src/app/views/EffectEditor.cpp:24507-24514` (`DeEsserPresenter`) — Removed `if (raw->isMouseButtonDown())` gate on `Lift` and `Tame` knob `onValueChange` (now uses `setParamLive` while dragging and `setParamWithUndo` on wheel/keyboard edits).
- `src/app/views/MrSootherView.cpp:4337-4338` — Added `if (std::fabs (d) < 1.0e-5f) return;` so zero-delta wheel events never decrement dials.
- `src/app/views/MrTunerView.cpp:760-766` — Added unfocused `mouseWheelMove` (`±0.1 Hz`, Shift `±1.0 Hz`) to faceplate `RefPill` (A4 Reference).
- `src/app/ui/Widgets.h:213-218` (`ui::Knob`) — Added zero-delta wheel guard so skewed stepped `juce::Slider`s (`Mr Granular` Grain Size / Density) never nudge on `0.0` delta.
- `tests/app/MrCompressorViewTests.cpp` + `tests/app/AllPluginsHoverWheelTests.cpp` + `tests/CMakeLists.txt` — Full 47-plugin per-control test suite (`[compressor-dials]`, `[hover-wheel]`, `[all-47-controls]`).

### PR #204 (`ee03499`)
- `tests/dsp/AudioLogTests.cpp:249-259` — Replaced fixed `i > 50000` spin-yield cap with bounded 5s `steady_clock` deadline + `100us` backoff after 100 tight concurrent iterations; zero weakened assertions.

---

## 4. 100% Control-Level Verification Matrix — All 47 Active Built-In Plugins (`353 / 353` Controls PASS)

Test harness (`tests/app/AllPluginsHoverWheelTests.cpp`): on Windows, hosts every production editor inside a real Win32 `HWND` peer (`PeerHost`) alongside a focused unrelated `juce::TextEditor`, dispatches **1 real Windows wheel notch (`±60/256 = ±0.234375`)** via `ComponentPeer::handleMouseWheel`, and asserts for every control: first-event target change, exact reversal on `-1` notch, zero-delta safety (`0.0`), zero other parameters changed, and zero keyboard focus transfer.

### 4.1 Mr Compressor (All 10 Dials + LIMIT Ratio + 100%/150% Sequential Check) & Mr Limiter Reference

| Editor | Control | Param ID | Before | First `+1` Notch | `-1` Notch | Other Changes | Focus Preserved | Clicks | Win32 Peer |
|---|---|---|---:|---:|---:|---:|---:|---:|---|
| Mr Limiter *(ref)* | Ceiling | `ceiling` | `-6.0` | `-5.57812` | `-6.0` | `0` | Yes | `0` | PASS |
| Mr Limiter *(ref)* | Input | `gain` | `12.0` | `12.8438` | `12.0` | `0` | Yes | `0` | PASS |
| Mr Limiter *(ref)* | Release | `release` | `250.5` | `300.434` | `250.5` | `0` | Yes | `0` | PASS |
| Mr Compressor | Gain | `input` | `0.0` | `0.5` | `0.0` | `0` | Yes | `0` | PASS |
| Mr Compressor | Saturation | `sat` | `0.5` | `0.51` | `0.5` | `0` | Yes | `0` | PASS |
| Mr Compressor | Threshold | `threshold` | `-30.0` | `-29.5` | `-30.0` | `0` | Yes | `0` | PASS |
| Mr Compressor | Knee | `knee` | `6.0` | `6.5` | `6.0` | `0` | Yes | `0` | PASS |
| Mr Compressor | Ratio (COMP) | `ratio` | `10.5` | `11.0` | `10.5` | `0` | Yes | `0` | PASS |
| Mr Compressor | Ratio (LIMIT) | `ratio` | `10.5` | `10.5` *(blocked)* | `10.5` *(preserved)* | `0` | Yes | `0` | PASS |
| Mr Compressor | Attack | `attack` | `50.05` | `51.05` | `50.05` | `0` | Yes | `0` | PASS |
| Mr Compressor | Release | `release` | `505.0` | `506.0` | `505.0` | `0` | Yes | `0` | PASS |
| Mr Compressor | Sustain | `hold` | `250.0` | `251.0` | `250.0` | `0` | Yes | `0` | PASS |
| Mr Compressor | Makeup | `makeup` | `12.0` | `12.5` | `12.0` | `0` | Yes | `0` | PASS |
| Mr Compressor | Mix | `mix` | `0.5` | `0.51` | `0.5` | `0` | Yes | `0` | PASS |

### 4.2 Complete 47-Plugin Per-Control Coverage Table (`353 / 353` Passed, `0` Failed)

| # | Plugin ID | Controls Verified | Parameter IDs Verified (Unfocused First-Event Hover-Wheel) |
|---:|---|---:|---|
| 1 | `chorus` | 6 | `mix` (Effect fader, Dry fader, Mix knob), `delay`, `depth`, `rate` |
| 2 | `compressor` | 10 | `input`, `sat`, `threshold`, `knee`, `ratio` (+ LIMIT disabled check), `attack`, `release`, `hold`, `makeup`, `mix` |
| 3 | `deEsser` | 11 | `freq`, `threshold`, `range`, `lift`, `tame`, `low`, `mid`, `high`, `amount`, `skew`, `mix` |
| 4 | `delay` | 4 | `mix`, `tone`, `time`, `feedback` |
| 5 | `echoDelay` | 4 | `beatsLeft`, `beatsRight`, `feedback`, `mix` |
| 6 | `eq` | 10 | `midQ` (graph + knob), `lowCut`, `lowGain`, `midFreq`, `midGain`, `highGain`, `highCut`, `mix`, `output` |
| 7 | `fetCompressor` | 8 | `input`, `output`, `attack`, `release`, `ratio`, `keyCut`, `colour`, `mix` |
| 8 | `filter` | 3 | `cutoff`, `resonance`, `mix` |
| 9 | `gate` | 5 | `threshold`, `attack`, `hold`, `release`, `range` |
| 10 | `limiter` | 3 | `ceiling`, `gain`, `release` |
| 11 | `mrAmp` | 7 | `outputDb`, `presence`, `treble`, `mid`, `bass`, `drive`, `inputDb` |
| 12 | `mrAutoPitch` | 10 | `refHz`, `retuneMs`, `strength`, `tolerance`, `sustainRelease`, `smooth`, `vibratoKeep`, `voicingGate`, `formantShift`, `outputDb` |
| 13 | `mrBoss` | 4 | `type`, `drive`, `mix`, `out_db` |
| 14 | `mrBritie` | 22 | `pre_gain`, `pre_output`, `pre_hpf`, `pre_lpf`, `ch_high_gain`, `ch_mid_freq`, `ch_mid_gain`, `ch_low_freq`, `ch_low_gain`, `ch_gain`, `ch_hpf`, `ch_trim`, `comp_thresh`, `comp_recovery`, `comp_ratio`, `lim_thresh`, `lim_recovery`, `dyn_mix`, `dyn_gain`, `sc_low`, `sc_mid`, `sc_high` |
| 15 | `mrCompero` | 14 | `input_gain`, `mix`, `s1_threshold`, `s1_ratio`, `s1_attack`, `s1_release`, `s1_makeup`, `s1_hpf`, `s2_threshold`, `s2_ratio`, `s2_attack`, `s2_release`, `s2_makeup`, `s2_hpf` |
| 16 | `mrDenoise` | 4 | `reductionDb`, `sensitivity`, `smoothing`, `outputDb` |
| 17 | `mrDiodeCrush` | 7 | `ratio`, `threshold`, `attack`, `release`, `sc_filter`, `makeup_gain`, `mix` |
| 18 | `mrDoubler` | 8 | `blend`, `width`, `wetHpf`, `drift`, `detuneR`, `timeR`, `detuneL`, `timeL` |
| 19 | `mrFabPi` | 6 | `b01_slope`, `b01_freq`, `b01_gain`, `b01_q`, `b01_dynRange`, `b01_dynThresh` |
| 20 | `mrFlanger` | 6 | `rate`, `depth`, `delayMs`, `feedback`, `phaseDeg`, `mix` |
| 21 | `mrGlue` | 7 | `threshold`, `ratio`, `attack`, `release`, `scHpf`, `makeup`, `mix` |
| 22 | `mrGranular` | 6 | `grainMs`, `density`, `pitch`, `position`, `spread`, `mix` |
| 23 | `mrLovendor` | 6 | `diLevel`, `diMix`, `ndFrequency`, `ndBoost`, `ndOutput`, `masterVolume` |
| 24 | `mrMachinist` | 6 | `inputDb`, `drive`, `outputDb`, `wowFlutter`, `noise`, `bias` |
| 25 | `mrMuComp` | 7 | `input_gain`, `threshold`, `time_constant`, `sc_filter`, `dc_bias`, `output_gain`, `mix` |
| 26 | `mrMultiComp` | 17 | `output`, `mix`, `b1Thresh`, `b1Ratio`, `b1Attack`, `b1Release`, `b1Makeup`, `b2Thresh`, `b2Ratio`, `b2Attack`, `b2Release`, `b2Makeup`, `b3Thresh`, `b3Ratio`, `b3Attack`, `b3Release`, `b3Makeup` |
| 27 | `mrOss` | 10 | `input_db`, `ratio`, `attack_ms`, `release_ms`, `output_db`, `sc_hpf_hz`, `sc_mid_freq_hz`, `sc_mid_gain_db`, `sc_hf_db`, `mix_pct` |
| 28 | `mrPoorManTec` | 8 | `lfBoost`, `lfAtten`, `lfHz`, `hfBoost`, `hfAtten`, `hfKHz`, `tpDriveDb`, `outputDb` |
| 29 | `mrSolidEq` | 18 | `hpfHz`, `lpfHz`, `driveDb`, `outputDb`, `lfGain`, `lfFreq`, `lmfGain`, `lmfFreq`, `lmfQ`, `hmfGain`, `hmfFreq`, `hmfQ`, `hfGain`, `hfFreq` (+ 4 band node handles) |
| 30 | `mrSoother` | 7 | `depth`, `detail`, `attackMs`, `releaseMs`, `maxCutDb`, `mix`, `outDb` |
| 31 | `mrSpectralDelay` | 19 | `lowMidHz`, `midHighHz`, `lowGain`, `midGain`, `highGain`, `lowMs`, `lowFb`, `midMs`, `midFb`, `highMs`, `highFb`, `outputGainDb`, `glideMs`, `mix` (+ crossover/band handles) |
| 32 | `mrTape` | 6 | `driveDb`, `bumpDb`, `hfRollHz`, `wowFlutter`, `mix`, `outputDb` |
| 33 | `mrToneEq` | 6 | `lowGain`, `lowFreq`, `highFreq`, `highGain`, `input`, `output` |
| 34 | `mrToneShaper` | 3 | `outputDb`, `body`, `tone` |
| 35 | `mrTremolo` | 5 | `outputDb`, `smooth`, `phaseDeg`, `depth`, `syncRate` |
| 36 | `mrTuner` | 1 | `refHz` (faceplate A4 `RefPill`) |
| 37 | `mrUtility` | 5 | `delayMs`, `amount`, `balance`, `width`, `gainDb` |
| 38 | `mrVocalRider` | 9 | `target`, `maxUp`, `maxDown`, `sensitivity`, `musicSense`, `smoothing`, `pauseThresh`, `outputDb`, `rideGain` (+ protected automatic Real-Time Ride check) |
| 39 | `optoLeveler` | 6 | `peakReduction`, `gain`, `emphasis`, `keyCut`, `colour`, `mix` |
| 40 | `phaser` | 5 | `mix` (`MixSlider`), `feedback`, `centre`, `depth`, `rate` |
| 41 | `pitchShift` | 4 | `mix`, `window`, `fine`, `semitones` |
| 42 | `reverb` | 14 | `mix`, `character`, `bright`, `lowCut`, `predelay`, `width`, `damping`, `size`, `attack`, `early`, `earlyWidth`, `diffusion`, `distance`, `rate` |
| 43 | `saturator` | 4 | `mix`, `output`, `tone`, `drive` |
| 44 | `softClipper` | 5 | `drive`, `ceiling`, `softness`, `output`, `mix` |
| 45 | `spaceReverb` | 9 | `mix`, `duck`, `highCut`, `damping`, `lowCut`, `width`, `modulation`, `preDelay`, `decay` |
| 46 | `studioEq` | 4 | `lowCut`, `steep`, `output`, `amount` |
| 47 | `transientShaper` | 4 | `attack`, `sustain`, `output`, `mix` |

---

## 5. Independent Audit Commands (Reproducible by External Auditors)

```powershell
# 1. Verify published GitHub Latest Release matches Build 520 (ee03499) or newer
gh release view --repo dcvizcayno/music-studio-daw --json tagName,name,targetCommitish,publishedAt

# 2. Verify targeted hover-wheel suites + full UI suite
ctest --test-dir build-vs --build-config Release -R "unfocused wheel|Hover mouse wheel|All 47 built-in" --output-on-failure
.\build-vs\tests\Release\ms_v51_plugins_ui_tests.exe "[compressor-dials]"
.\build-vs\tests\Release\ms_v51_plugins_ui_tests.exe "[all-47-controls]"
.\build-vs\tests\Release\ms_v51_plugins_ui_tests.exe "[hover-wheel]"
.\build-vs\tests\Release\ms_v51_plugins_ui_tests.exe

# 3. Dump full 353-row per-control CSV matrix
$env:MS_HOVER_WHEEL_REPORT = "$env:TEMP\hover_wheel_47_matrix.csv"
.\build-vs\tests\Release\ms_v51_plugins_ui_tests.exe "[all-47-controls]"

# 4. Verify InputHistoryLog determinism (10 repeat runs, zero weakened assertions)
1..10 | ForEach-Object { .\build-vs\tests\Release\ms_dsp_tests.exe "[p3-f01]" --reporter compact }
```

---

## 6. Verified Automated Evidence vs. Pending Manual Owner Sign-Off

- **Verified (Automated & Published):**
  - All 47 / 47 active built-in plugins (`353 / 353` individual controls) pass real Win32 `HWND` `ComponentPeer::handleMouseWheel` verification with zero clicks and focus preserved on an unrelated control (`1,621` assertions in `[all-47-controls]`, `456` assertions in `[compressor-dials]`, `4,703,864` assertions across `92` test cases in full `ms_v51_plugins_ui_tests`).
  - All CI checks green on PR #202, PR #203, PR #204, and `main` Build 520 (`runs/50453235385`), including `Publish latest build` (`build-520-ee03499`) and live `HTTP 200` verification of `releases/latest/download/MusicStudio-Windows-Setup.exe`.
  - Standalone `Mr. Vocal Studio` VST3 (`C:\Program Files\Common Files\VST3\Mr. Vocal Studio.vst3`) and existing user session (`PID 34000`, `C:\Program Files\Music Studio`) were left completely untouched.
- **Pending Manual Owner Verification (Desktop Physical Mouse):**
  - Downloading and installing `Build 520 (ee03499)` from `releases/latest/download/MusicStudio-Windows-Setup.exe`, opening **Help > About** to confirm `Build 520`, and spot-checking physical mouse-wheel scrolling on **Mr Limiter** and **Mr Compressor** (including ring edges, blank drawer/list scrolling, and Undo/Redo) in a disposable project.
