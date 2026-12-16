# Mr Music Studio Plug-In UI Coverage Ledger (UI Framework v5)

**Baseline commit:** `main @ 1ecc4e3` (`feat: add Mr. Vocal Studio native modular vocal suite (ADR-0194) (#189)`)
**Architecture record:** `ADR-0195` (`docs/DECISIONS.md`)
**Theme format reference:** `docs/THEME_FORMAT.md`

---

## 1. Inventory Reconciliation (`main @ 1ecc4e3` vs Historical v5 Study)

The historical v5 design study (`07489e4`) inventoried **41 registered effects**, **5 instrument families**, and **4 additional preview designs** (`Mr Britie`, `Mr Machinist`, `Mr Lovendor`, `Mr. Soother`) for a total of 50 gallery cards.

Between `07489e4` and `main @ 1ecc4e3`, six native built-in effects landed on `main` (`ADR-0189` through `ADR-0194`):

- **Registered on `main @ 1ecc4e3` (47 built-in effects total):** All **41** snapshot effects **plus 6 newer native effects**:
  1. `mrBritie` (**Mr Britie**, `ADR-0189`, 34 params) -- graduated from study preview
  2. `mrMachinist` (**Mr Machinist**, `ADR-0190`, 7 params) -- graduated from study preview
  3. `mrBoss` (**Mr Boss**, `ADR-0191`, 6 params) -- added after study snapshot
  4. `mrFabPi` (**Mr. Fab-pi**, `ADR-0192`, 454 params) -- added after study snapshot
  5. `mrSoother` (**Mr. Soother**, `ADR-0193`, 80 params) -- graduated from study preview
  6. `mrVocalStudio` (**Mr. Vocal Studio**, `ADR-0194`, 30 outer params) -- added after study snapshot
- **Registered instrument families (5):** `Studio Synth`, `Plucked Strings`, `Drum voices`, `General MIDI`, `Sampler` (plus the 48 built-in stroke-only instrument icons across 9 family colours).
- **NOT registered on `main @ 1ecc4e3` (1 historical study card):**
  - **Mr Lovendor:** Does **not** exist in `ms::dsp::EffectType` / `allEffectTypes` on `main @ 1ecc4e3`. Per the v5 preservation contract, **no duplicate processor or placeholder effect was created**. Registration, DSP routing (independent DI + ND branches sharing one dry reference plus Master), and sound design remain strictly with the feature owner. When Mr Lovendor lands, it will bind directly to the shared v5 `ThemeManager`, `TablerIcons`, `PillSwitch`, `Segmented`, `Knob`, and `EffectEditor` infrastructure already in place (preserving the red/white functional ND label exception).

---

## 2. Verified Baseline Gaps on `main @ 1ecc4e3` & Fixes Applied

Before modifying any shared UI code, the baseline at `1ecc4e3` was audited. Only verified gaps were changed; existing approved layouts, DSP algorithms, parameter IDs, factory presets (`876` total), automation routing, sidechain pickers, VU/GR ballistics, and scale defaults were preserved unchanged.

| Gap Category | Verified Baseline Behavior (`main @ 1ecc4e3`) | v5 Fix Applied (`ADR-0195`) |
| --- | --- | --- |
| **Hardcoded vintage / non-token colours (5 views, 360 hits)** | `MrMuCompView.cpp` (`109` hex/`Colours::` literals), `MrOssView.cpp` (`100`), `MrComperoView.cpp` (`77`), `MrDiodeCrushView.cpp` (`72`), and `StudioEqView.cpp` (`2`: `0xff38bdf8` resonance overlay at lines 850 & 868) used hardcoded colours instead of `ms::ui::colour::*` tokens, breaking light/soft/custom Looks and High Contrast legibility. | Migrated all 5 views to `ms::ui::colour::*` tokens (`0` hardcoded hex or `juce::Colours::` literals across all 47 effect views). Retained warm analog VU/GR meter faces with legible adaptation in High Contrast. |
| **Detached-window & live theme refresh** | `MainComponent::setLook()` only invoked `sendLookAndFeelChange()` on `MainComponent`. Detached `EffectWindow`s, `EffectPresetView`s, `SetupWindow`, and third-party `PluginWindow` frames stayed stale until reopened. Only 6 of 29 custom effect views (`MrBritieView`, `MrMachinistView`, `MrBossView`, `MrFabPiView`, `MrSootherView`, `MrVocalStudioView`) implemented `lookAndFeelChanged()`; the remaining 23 custom effect views, generic `EffectEditor`, and all 5 instrument editors did not. | Central `ThemeManager` broadcasts theme updates on the JUCE message thread to the main window, all open detached `EffectWindow`s, `EffectPresetView`s, `SetupWindow`, and third-party `PluginWindow` host frames (host frame only, never forcing third-party vendor paint, safe close during refresh). Wired `lookAndFeelChanged()` across all custom `Mr*View`s and instrument editors with zero audio-thread work, zero playback interruption, and zero project dirtying. |
| **Standalone Looks popover & grid/ID limits** | `LooksView` opened as a standalone `CallOutBox` popover with a fixed `5x3` (`15`-card) grid and hardcoded `customLookId` last-card assumption. `View -> Look` used `cmdLookBase + index`, which collides as user libraries grow. `SetupWindow` had 6 pages with no `Appearance` page. | Moved Theme Manager into `Setup -> Appearance -> Theme Manager` (`SetupWindow::Page::appearance`, 7th page). Retired standalone popover; routed transport palette, `View -> Look -> Theme Manager...`, `cmdLooksWindow`, and Command Palette search to the same page with draft/preview guards. Replaced `cmdLookBase + index` with immutable Look IDs and upgraded grid to responsive scrollable layout supporting `14 + 250+` Looks. |
| **Shared v5 Tabler outline icons & controls** | No shared semantic Tabler outline icon helper; no dedicated `ui::PillSwitch` (left=off, right=on moving thumb); generic `EffectEditor` lacked v5 preset restore isolation, explicit directional A/B copy (`A -> B` / `B -> A`), identity glyph, and `50%..200%` resize grip; no `setup::reducedMotion` setting. | Added `ms::ui::tabler` (`TablerIcons.h/.cpp`, 24x24 grid, ~1.8 rounded stroke, cached `juce::Path` off audio thread, zero network deps, MIT notice + source revision in `THIRD_PARTY_NOTICES.md`). Added `ui::PillSwitch`, enhanced `ui::Segmented` & `ui::Knob` (ticks, major divisions, zero-anchored bipolar arc, Shift precision, arrow keys, double-click reset), added `setup::reducedMotion`, and upgraded shared `EffectEditor` header + resize grip. |
| **Pilot 4 behavioral audit (`Mr Tape`, `Mr OSS`, `Mr De-esser`, `Mr Studio EQ`)** | `MrTapeView` already drove reels from telemetry (`30 Hz`), `MrOssView` had 100 hardcoded colours, `deEsser` used generic `EffectEditor` without v5 header/A-B/restore/grip, `StudioEqView` had 2 hardcoded hex literals. | Verified `MrTapeView` reel velocities (`1.6 / 3.2 / 6.4 rad/s` at `7.5 / 15 / 30 IPS`, continuous across speed change, stopped on bypass/idle, spins on silent playback, fixed hiss toggle preserved, reduced motion respected); migrated `MrOssView` & `StudioEqView` to 100% tokens; upgraded `deEsser` via shared `EffectEditor`; verified `0.0f` bit-identical offline audio render parity during rapid theme switches across Pilot 4 + `Mr. Soother` + `Mr. Vocal Studio`. |

---

## 3. Complete 47-Effect Coverage Ledger (`ms::dsp::allEffectTypes`)

Every registered built-in effect on `main @ 1ecc4e3` is listed below in canonical `allEffectTypes` order.

| # | Registry ID | Display Name | Params | Sidechain | Native Editor Class | Study Ref | Baseline (`1ecc4e3`) | v5 Changes & Verification |
| --- | --- | --- | ---: | :---: | --- | --- | --- | --- |
| 1 | `eq` | Mr EQ | 7 | No | `EffectEditor` | #1 | Token-only; no live detached refresh or v5 header/grip | Gains shared v5 header (identity glyph, preset search/restore, A/B directional copy, `PillSwitch`, `50%..200%` grip) + live detached theme refresh |
| 2 | `studioEq` | Mr Studio EQ | 98 | No | `StudioEqView` | #2 (**Pilot 4**) | 2 hardcoded hex (`0xff38bdf8`); no `lookAndFeelChanged()` | Migrated 2 hex literals to tokens (`0` hardcoded); wired live theme refresh; preserved curve, band handles, Adaptive Resonance (`ADR-0157`) & `0.0f` audio parity |
| 3 | `mrFabPi` | Mr. Fab-pi | 454 | Yes | `MrFabPiView` | Post-study (`ADR-0192`) | Token-only (`0` hardcoded), `lookAndFeelChanged()` present | Verified detached window live refresh across all 14 factory + custom JSON Looks; preserved 24 bands, EQ Match, Full Screen & `50%..200%` scale |
| 4 | `mrToneEq` | Mr Tone EQ | 6 | No | `MrToneEqView` | #3 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved `640x192` scalable layout & knobs |
| 5 | `mrToneShaper` | Mr Tone Shaper | 3 | No | `MrToneShaperView` | #4 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved `500x214` scalable layout & tilt curve |
| 6 | `mrPoorManTec` | Mr PoorMan Tec | 8 | No | `MrPoorManTecView` | #5 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved `640x310` scalable layout, low boost/atten & tube drive |
| 7 | `mrSolidEq` | Mr Solid-EQ | 18 | No | `MrSolidEqView` | #6 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved `680x308` layout, curve switch & oversampling |
| 8 | `filter` | Mr Low-pass filter | 4 | No | `EffectEditor` | #7 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 9 | `compressor` | Mr Compressor | 7 | Yes | `EffectEditor` | #8 | Token-only; generic card + SC picker + GR bar | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh; SC & GR bar preserved |
| 10 | `fetCompressor` | Mr FET | 10 | Yes | `EffectEditor` | #9 | Token-only; generic card + SC picker + GR bar | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh; SC & GR bar preserved |
| 11 | `optoLeveler` | Mr Opto | 7 | Yes | `EffectEditor` | #10 | Token-only; generic card + SC picker + GR bar | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh; SC & GR bar preserved |
| 12 | `mrGlue` | Mr Glue | 7 | Yes | `MrGlueView` | #11 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved `580x244` layout, GR bar & sidechain key |
| 13 | `mrMuComp` | Mr MUComp | 8 | Yes | `MrMuCompView` | #12 | **109 hardcoded hex/`Colours::`**; no `lookAndFeelChanged()` | Migrated all `109 -> 0` hardcoded colours to `ui::colour::*` tokens; preserved warm center VU face (High Contrast legible), stepped times & live refresh |
| 14 | `mrDiodeCrush` | Mr Di-ODECrush | 8 | No | `MrDiodeCrushView` | #13 | **72 hardcoded hex/`Colours::`**; no `lookAndFeelChanged()` | Migrated all `72 -> 0` hardcoded colours to `ui::colour::*` tokens; preserved warm VU face (High Contrast legible), Auto 1/2 recovery & live refresh |
| 15 | `mrCompero` | Mr Compero | 23 | Yes | `MrComperoView` | #14 | **77 hardcoded hex/`Colours::`**; no `lookAndFeelChanged()` | Migrated all `77 -> 0` hardcoded colours to `ui::colour::*` tokens; preserved dual-stage GR VU meters (High Contrast legible), VCA/FET/OPTO blends & live refresh |
| 16 | `mrOss` | Mr OSS | 14 | Yes | `MrOssView` | #15 (**Pilot 4**) | **100 hardcoded hex/`Colours::`**; no `lookAndFeelChanged()` | Migrated all `100 -> 0` hardcoded colours to `ui::colour::*` tokens; preserved Detector section, circuit power separate from host bypass, warm VU face, live refresh & `0.0f` audio parity |
| 17 | `mrBritie` | Mr Britie | 34 | Yes | `MrBritieView` | Preview -> `ADR-0189` | Token-only (`0` hardcoded), `lookAndFeelChanged()` present | Verified detached window live refresh across all 14 factory + custom JSON Looks; preserved twin WET GR meters, 3 stages, `OVER` latch & `<75%` tabbed mode |
| 18 | `mrMultiComp` | Mr MultiComp | 25 | No | `MrMultiCompView` | #16 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved draggable 3-band LR4 crossover bar, band strips, Solo/On & GR meters |
| 19 | `mrVocalRider` | Mr Vocal Rider | 9 | Yes | `MrVocalRiderView` | #17 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved phrase-ride trace, sidechain key & offline analysis |
| 20 | `gate` | Mr Gate | 5 | Yes | `EffectEditor` | #18 | Token-only; generic card + SC picker + GR bar | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 21 | `limiter` | Mr Limiter | 3 | No | `EffectEditor` | #19 | Token-only; generic card + GR bar | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 22 | `deEsser` | Mr De-esser | 5 | No | `EffectEditor` | #20 (**Pilot 4**) | Token-only; generic card + GR bar | Upgraded via shared v5 `EffectEditor` (header, `PillSwitch`, `Segmented` Highs/Whole, preset restore, A/B copy, `50%..200%` grip) + live refresh & `0.0f` audio parity |
| 23 | `mrSoother` | Mr. Soother | 80 | Yes | `MrSootherView` | Preview -> `ADR-0193` | Token-only (`0` hardcoded), `lookAndFeelChanged()` present | Verified detached window live refresh across 14 factory + custom JSON Looks & `0.0f` audio parity; preserved Spectrum Desk, 6 bottom knobs, 8 bands, Preset Studio, Mastering Monitor, Key Listen & locks |
| 24 | `transientShaper` | Mr Transient shaper | 4 | No | `EffectEditor` | #21 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 25 | `softClipper` | Mr Soft clipper | 6 | No | `EffectEditor` | #22 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 26 | `spaceReverb` | Mr Space reverb | 10 | Yes | `EffectEditor` | #23 | Token-only; generic card + SC ducking picker | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh; ducking key preserved |
| 27 | `echoDelay` | Mr Echo delay | 17 | Yes | `EffectEditor` | #24 | Token-only; generic card + SC ducking picker | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh; ducking key preserved |
| 28 | `reverb` | Mr Reverb | 6 | No | `EffectEditor` | #25 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 29 | `delay` | Mr Delay | 7 | No | `EffectEditor` | #26 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 30 | `mrSpectralDelay` | Mr Spectral Delay | 18 | No | `MrSpectralDelayView` | #27 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved 3 draggable crossover lanes & tail policy |
| 31 | `mrGranular` | Mr Granular | 8 | No | `MrGranularView` | #28 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved Capture Hold, source waveform & grain cloud |
| 32 | `chorus` | Mr Chorus | 4 | No | `EffectEditor` | #29 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 33 | `mrDoubler` | Mr Doubler | 9 | No | `MrDoublerView` | #30 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved Stereo Field Visualizer & `MONO CHECK` |
| 34 | `mrFlanger` | Mr Flanger | 8 | No | `MrFlangerView` | #31 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved moving notch display & tempo lock |
| 35 | `mrTremolo` | Mr Tremolo | 9 | No | `MrTremoloView` | #32 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved dual-channel gain envelope |
| 36 | `phaser` | Mr Phaser | 5 | No | `EffectEditor` | #33 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 37 | `saturator` | Mr Saturator | 5 | No | `EffectEditor` | #34 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 38 | `mrTape` | Mr Tape | 8 | No | `MrTapeView` | #35 (**Pilot 4**) | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached refresh; verified `1.6 / 3.2 / 6.4 rad/s` reel spin (`7.5 / 15 / 30 IPS`), continuous across speed switch, stop on bypass/idle, spin on silent playback, fixed hiss toggle, reduced motion & `0.0f` audio parity |
| 39 | `mrMachinist` | Mr Machinist | 7 | No | `MrMachinistView` | Preview -> `ADR-0190` | Token-only (`0` hardcoded), `lookAndFeelChanged()` present | Verified detached window live refresh across 14 factory + custom JSON Looks; preserved `7.5/15 IPS`, VU + reels, `82`-step noise floor & `Mr Tape` separation |
| 40 | `mrBoss` | Mr Boss | 6 | No | `MrBossView` | Post-study (`ADR-0191`) | Token-only (`0` hardcoded), `lookAndFeelChanged()` present | Verified detached window live refresh across 14 factory + custom JSON Looks; preserved 6 `TYPE` pills, `All controls` rack & `4x` OS |
| 41 | `mrAmp` | Mr Amp | 15 | No | `MrAmpView` | #36 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved amp voicing, cabinet curve & dual-WAV User Cabinet IR A/B loader (`ADR-0159`) |
| 42 | `pitchShift` | Mr Pitch shifter | 4 | No | `EffectEditor` | #37 | Token-only; generic card | Gains shared v5 header, `PillSwitch`, A/B directional copy, preset restore isolation, `50%..200%` grip + live refresh |
| 43 | `mrAutoPitch` | Mr Vocal PitchTune | 27 | No | `MrAutoPitchView` | #38 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved Song Info key follow, 12-note mask & pitch meter |
| 44 | `mrVocalStudio` | Mr. Vocal Studio | 30 | Yes | `MrVocalStudioView` | Post-study (`ADR-0194`) | Token-only (`0` hardcoded), `lookAndFeelChanged()` present | Verified detached window live refresh across all 6 workspaces & 14 factory + custom JSON Looks + `0.0f` audio parity; preserved nested `mrSoother`, macros & 111 presets |
| 45 | `mrDenoise` | Mr Denoise | 6 | No | `MrDenoiseView` | #39 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved 32-band spectrum, learned noise floor & `LISTEN: NOISE ONLY` |
| 46 | `mrTuner` | Mr Tuner | 2 | No | `MrTunerView` | #40 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved center note, signed cents, A4 ref & `MUTE` |
| 47 | `mrUtility` | Mr Utility | 7 | No | `MrUtilityView` | #41 | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved phase correlation bar & polarity switches |

**Totals reconciled:** `47` registered built-in effects (`29` custom views + `18` generic `EffectEditor` cards), `876` factory presets (`853` shared + `23` Studio EQ), `0` hardcoded colour literals across all effect views.

---

## 4. Instrument Families & Artwork Coverage (5 Families + 48 Icons)

All **5 built-in instrument families** and the **48 stroke-only instrument icons** (`resources/icons/instruments/*.svg`) across **9 family colour mappings** (`band1..band7`) are preserved intact and follow live Look updates without imposing a global accent on instrument artwork.

| # | Instrument Family | Native Host Surfaces | Baseline (`1ecc4e3`) | v5 Changes & Verification |
| --- | --- | --- | --- | --- |
| 1 | **Studio Synth** | `SynthEditor.h/.cpp` (34 controls; Bass, Keys, Lead, Pad patches) + `InstrumentPicker.cpp` | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached callout refresh; preserved 3-row signal-order layout, oscillator/LFO shapes & envelope curves |
| 2 | **Plucked Strings** | `PluckedStringEditor.h/.cpp` (Steel, Nylon, Muted, Bass, Harp presets) + `InstrumentPicker.cpp` | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached callout refresh; preserved pluck-point & damping interaction |
| 3 | **Drum voices** | `InstrumentPicker.cpp` (Kick, Snare, Clap, Closed hat, Open hat, Tom + Kick/Snare style variations) + `ChannelPanel.cpp` | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` on rack & picker surfaces; preserved direct voice access & style submenus |
| 4 | **General MIDI** | `InstrumentPicker.cpp` (128 GM programs + 13 drum kits via bundled GeneralUser GS SoundFont) + `ChannelPanel.cpp` | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` on shared program/kit browser & rack rows; single shared browser preserved (no per-program plug-in duplication) |
| 5 | **Sampler** | `PlayableInstrumentView.h/.cpp` (sample selection, waveform, multi-zone key/velocity regions, `.msinstrument`) + `ChannelPanel.cpp` | Token-only (`0` hardcoded); no `lookAndFeelChanged()` | Wired live `lookAndFeelChanged()` + detached window refresh; preserved source-file, waveform & region playback behavior |

---

## 5. Third-Party Plug-In Host Frame (`UI-06`) & Historical Unregistered Card

- **Third-party inserts (`VST3` / `AU` / `CLAP` / `LV2`):** When the active Look changes, only the Mr Music Studio host window chrome (`PluginWindow` titlebar, background, and 40 px preset bar) refreshes. Vendor editor components and artwork are never repainted or overridden by the host, and closing a third-party editor mid-refresh tears down subscriptions safely with zero dangling callbacks (`UI-06`).
- **Mr Lovendor (NOT registered on `main @ 1ecc4e3`):**
  - Present in the historical v5 HTML gallery study directly after Mr Machinist, proposing one processor with independent DI and ND branches sharing one dry reference plus Master, a functional red/white ND label exception, post-master VU + L/R peak/clip readout, and 42 candidate presets.
  - Confirmed absent from `ms::dsp::EffectType` and `allEffectTypes` on `main @ 1ecc4e3`.
  - **Action taken:** Intentionally **not** registered or stubbed in this UI framework phase so feature ownership, DSP routing, and preset sound design stay cleanly with the Mr Lovendor feature owner. No duplicate processor exists.
