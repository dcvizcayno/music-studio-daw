# Mr. Soother (native:mr_soother) - Independent QA Report

- Effect: Mr. Soother, adaptive resonance control (`EffectType::mrSoother`, id `native:mr_soother`)
- Branch: `feat/mr-soother` (base `main` at `11bb8c3`, work tree uncommitted at time of QA)
- Method: clean-room, strictly read-only on `src/**`, `tests/**`, `resources/**`, `docs/**`, `README.md`. Only this report was written inside the repository; screenshots, logs and scripts live in an external run directory outside the repository (run id `r-20261216-2045-mr-soother`, sub-folder `qa-shots/` and `qa/`).
- Binary under test: `build/src/app/MusicStudio_artefacts/Release/Music Studio.exe` (Release, linked after the last source and resource change; see section 3).

## VERDICT: PASS_WITH_CONDITIONS

| Item | Result |
|---|---|
| Open Critical defects | 0 |
| Open High defects | 0 |
| Open Medium defects | 0 |
| S3 / S4 advisories | 2 S3, 4 S4 (section 8) |
| Full ctest (Release) | 1167 tests, 0 failed, 6 environment skips |
| Focused `[soother]` | 43 test cases (39 DSP, 3 song file, 1 engine), 0 failed |
| Mr. Soother PNGs visually inspected | 15 of 15 fresh captures |
| Factory preset parity (JSON vs C++) | 44 of 44, 0 mismatches (1672 parameter values compared) |
| Human ear audition of the 44 factory recipes | PENDING (user-side listening required) |

Conditions to close before the effect is called finished: (1) human listening pass on real material (section 7); (2) the two S3 advisories are acknowledged by the owner (section 8). Neither blocks a merge for code quality.

## 1. Static clean-room, token and hygiene audit

Scope: 33 files (26 modified versus `main`, 7 untracked). Added lines of modified files come from `git diff main -U0`; new files are scanned in full.

| Check | Result |
|---|---|
| `git diff --check` | clean (exit 0) |
| `git diff main -- src/app/Theme.cpp src/dsp/src/StudioEq.cpp src/dsp/src/MrDenoise.cpp` | empty, all three files 100% untouched |
| Hex colour literals (`0x` + 6 or 8 digits, `#RGB`, `#RRGGBB`) in `src/app/views/MrSootherView.h/.cpp` | 0 (3423 lines scanned) |
| `juce::Colours::*` in `MrSootherView.h/.cpp` | 0 |
| Raw `juce::Colour (` constructors in `MrSootherView.*` | 2, both are the default transparent `juce::Colour()` initialisers (`fill`, `stroke`); 123 lines use `colour::` theme tokens |
| Hex literals or `Colours::` in the 100 added lines of `src/app/MainComponent.cpp` | 0 |
| Non-ASCII in added lines of `MrSoother.h/.cpp`, `MrSootherView.h/.cpp`, `Effects.cpp`, `BuiltInPresets.cpp`, `SongTools.cpp`, `MainComponent.cpp`, `tests/dsp/MrSootherTests.cpp` | 0 characters in every file (the malformed-state test builds its bytes with escape sequences, so the source itself stays ASCII) |
| Non-ASCII in `resources/presets/mr_soother_presets.json`, `resources/guides/mr-soother.json` | 0 raw bytes |
| Non-ASCII anywhere else in added lines (README, docs, chains, CMake, tests) | 0 |
| Third-party company, brand or plugin names in added lines and new files (about 150-term list: equaliser, dynamics, resonance-control, DAW, hardware and platform vendors) | 0 hits across all 33 files |
| The 3 reference HTML files inside the worktree | none (searched the whole tree, excluding the build folder) |
| Private local paths (drive-letter user, project or temp paths, app-data folders, download folders) in added lines, new files and this report | 0 hits |
| CR, tabs, trailing whitespace in the 7 untracked files | 0 / 0 / 0 |

This report was scanned with the same brand and path lists before hand-off: 0 brand names, 0 private paths. Paths in this report are repository-relative; QA artefacts outside the repository are named only by sub-folder.

Honest scope note on the brand list: it is a deny-list of well-known names, not a legal clearance. The clean-room statement rests on the list plus the fact that none of the sources, presets or guide text mention any other product.

## 2. Data, presets, chains and guide

| Check | Result |
|---|---|
| `resources/presets/mr_soother_presets.json` | valid JSON, format `mr-music-studio-factory-presets`, version 1, effect `mrSoother`, plugin id `native:mr_soother`, display name `Mr. Soother`, top-level `readOnly: true`, 44 entries, every entry `readOnly: true`, 0 duplicate ids, 0 duplicate names |
| JSON vs `BuiltInPresets.cpp` (`BEGIN/END mrSoother` block, 44 rows) | 44 of 44 match 1:1 on id, name, group, description, parameter keys and values (1672 values, tolerance 1e-6); 0 mismatches, 0 missing keys, 0 extra keys |
| Ids and groups | `R01..R11`, `V01..V09`, `D01..D06`, `G01..G05`, `K01..K04`, `B01..B03`, `M01..M05`, `I00`; groups Vocals, Keys, Drums, Guitars, Strings, Keyed, Bass, Mastering, Utility |
| `resources/chains/signal_chains.json` | parses cleanly; exactly two Mr. Soother hooks, both `bypassed: true` and labelled `(optional)`: `mrSootherR01` as `vocals` bus insert 4 (bus now `compressor, mrCompero(b), mrFabPi(b), mrSoother(b)`, insert 1 still active) and `mrSootherM01` as the only `instrumentsAudio` bus insert |
| `leadVocal` chain | back to its original 9 inserts, no Mr. Soother insert (the earlier 10-insert cap failure is resolved) |
| `resources/guides/mr-soother.json` | valid JSON, `id = "mr-soother"`, 8 steps (views; bands, window and tilts; stereo, Link, Focus and listening; quality, phase, tracking and locks; four workflows), pure ASCII, 0 of 30 internal-looking parameter ids (camelCase or `bNN_` keys), preset ids, `native:` ids or effect keys leaked into user text |
| Catalogue wiring | `allEffectTypes` is 46; `SongTools.cpp` compacts the 80 parameters into one `b01_*` block plus a `b02_*..b08_*` summary line |

## 3. DSP / Audio, tests and tooling (independent re-run)

Re-run by QA on the final tree; every number below was produced in this QA session, not copied from the test receipt.

| Check | Result |
|---|---|
| `ctest --test-dir build -C Release --output-on-failure` | 100% passed, 0 failed of 1167; skipped (environment): MP3/LAME export, ffprobe tag check, 3 video probes, VID-01/02 (6 total); real time 165 s |
| `ms_dsp_tests.exe "[soother]"` | all passed, 1,189,703 assertions in 39 test cases |
| `ms_songfile_tests.exe "[soother]"` | all passed, 18,256 assertions in 3 test cases |
| `ms_engine_tests.exe "[soother]"` | all passed, 307 assertions in 1 test case |
| Hidden benchmark `[.perf][soother-perf]` (48 kHz stereo, block 512, one core), 1 instance / 8 instances | Normal Min 2.54 / 20.39 %, High Min 4.78 / 38.30 %, Ultra Min 9.28 / 74.25 %, Normal Linear 1.77 / 14.26 %, Ultra Linear 6.18 / 49.51 %, Low-latency tracking 1.38 / 10.96 %; 78 assertions passed |
| `node tools/design/contrast.mjs` | exit 0, all required pairs meet WCAG 2.2 AA |
| `node scripts/validate.mjs` | PASS (exit 0) |
| `node --test` on the 3 `scripts/tests/*.test.mjs` files | 32 tests, 32 pass, 0 fail |
| `Music Studio.exe --version <file>` via `Start-Process -Wait -PassThru` | exit code 0, output `Mr Music Studio 0.1.0 (Local build, build 11bb8c3)` |
| Binary freshness | `Music Studio.exe` was written after the newest `MrSootherView.cpp`, `MrSoother.cpp`, `MainComponent.cpp`, `SignalChains` and guide edits; the executable contains `b02_*..b08_*` (new `SongTools.cpp` catalogue line), `mrSootherR01`, `mrSootherI00`, `Choose a key` and `Deepest cut` |

Coverage by the 38 DSP cases plus the bank, song, chain, guide and player cases (T01-T08, T10, as listed in the test receipt): identity and bypass nulls, 6.0 dB cut with 0.0 dB an octave away, band separation, Cap hold including downward automation, exact latency table, Minimum vs Linear pre-ringing, 44 presets from randomised states, block-size and sample-rate independence, NaN / infinity / denormal safety, many instances sharing nothing, ASCII bounded state with malformed and fuzzed input, PDC through the project player, audition exclusion in a fresh export player, and a 44-preset song round trip. The test agent reported an MSVC AddressSanitizer pass of the DSP suite (38 cases, 1,133,012 assertions); QA did not repeat the sanitizer build.

Honest scope note: these are automated measurements (null tests, exactness, latency, block-size independence, PDC, bypass, CPU). They are not a substitute for listening (section 7). No real-time allocation hook audit was done (sanitizer only).

## 4. UI, visual, scaling and themes (T09)

Fresh capture: `Music Studio.exe --screenshots <fresh folder>` (no scene filter: it renders every view, 379 PNGs, exit code 0, about 62 s). The 15 `mr-soother-*` files were copied to `qa-shots/` and each one was opened and inspected.

| Screenshot | Verified |
|---|---|
| `mr-soother-100-studio-night.png` | Spectrum Desk: header with title and subtitle, Presets toggle, preset selector with prev/next, A, B, A->B, Undo, Redo, Active power, Size 100%, Help; Soft/Hard, Mix/Delta/Key/Band, Desk/Monitor, Range 12 dB; plot with sensitivity curve, cut fill, input spectrum, window-edge markers and 3 numbered nodes; L/R and M/S, Link, Focus, Internal/External, Normal/High/Ultra + Lock, Minimum/Linear, Low latency + Lock, latency read-out; band strip 1-8 with "3 of 8 bands", Add band, Disable, Listen, Delete; band inspector; six knobs; "Frequency tilt, range and gain" and "All controls". No clipping or overlap. |
| `mr-soother-drawer-studio-night.png` | Preset Studio collapsible left drawer: "44 of 44", search field, All/Favourites/Yours plus the 9 group chips, factory list (R01..R09 visible, scrollable) with favourite stars, Save As / Rename / Delete, Set default / Restore; the plot narrows instead of being covered; Presets button shows the active state. |
| `mr-soother-monitor-studio-night.png` | Mastering Monitor right panel: stereo level bars L/R with clip ticks, Deepest cut read-out (4.0 dB), VU and peak lines, Reset clip, "No clip" chip, 6 s reduction history strip, and the caption that level meters show output level and the cut is not level. Fits beside the plot. |
| `mr-soother-tilt-studio-night.png` | Frequency tilt, range and gain drawer: Detail, Attack and Release tilts (low and high), Window low / high, Wet trim, Output, Close; the toggle button is highlighted; explanatory line about log-frequency blending. |
| `mr-soother-8-bands-studio-night.png` | 8 nodes overlapping around 1-8 kHz, selected node 5 ringed; chip "8 of 8" and "8 of 8 (full)"; Add band replaced by the full indicator; all 8 band chips lit. Nodes stay distinguishable. |
| `mr-soother-missing-key-studio-night.png` | External selected with no key: warning-tone line "Choose a key"; cut curve is flat at 0 (no reduction), only the sensitivity curve remains. |
| `mr-soother-bypassed-studio-night.png` | Bypassed chip and a red "Bypass" power button, plot overlay "Bypassed: the insert is skipped, the signal passes through delay-aligned", curves dimmed. |
| `mr-soother-help-studio-night.png` | Help guide opened from the editor (8-step "adaptive resonance control" guide); steps 1-6 and the start of 7 are visible in the capture frame; text is legible and uses plain language. |
| `mr-soother-100-paper-atelier.png`, `-linen.png` | light looks: ember and forest-green accents, dark ink text, plot, nodes, tabs and knobs all legible |
| `mr-soother-100-high-contrast.png` | yellow on black, strong outlines, every control and label legible |
| `mr-soother-100-sea-glass.png` | dark teal look, green accent, legible |
| `mr-soother-75-studio-night.png` | proportional scale, subtitle dropped, "Size 75%" chip, no clipping or overlap, text smaller but readable |
| `mr-soother-50-compact-studio-night.png` / `-paper-atelier.png` | compact header (title only, "50%" chip), plot, node strip, six knobs and the tilt button all stay inside the frame; axis labels thin out (100, 390, 1.0k, 2.0k, 10k); labels are about 5 to 6 px (S3-1) |

Themes: five looks rendered at 100% (`studio-night`, `paper-atelier`, `high-contrast`, `sea-glass`, `linen`) plus Studio Night at 75%, 50%, drawer, monitor, tilt, 8 bands, missing key, bypassed and Help. No hard-coded colours; every surface follows the active look.

Honest theme note: `src/app/Theme.cpp` defines 10 built-in DAW looks (plus the "Make Your Own" custom palette) and was preserved untouched, as required by brief Section 6 ("Do not silently add, remove, recolor or select themes during this effect build"). The reference previews show 14 demonstration palettes (section 6). The native effect therefore follows the 10 app looks; it does not add the extra four. This is by design, not a defect.

## 5. Integration, data and security

| Check | Result |
|---|---|
| Effect registry | 46 effect types; aliases `mr_soother` and `native:mr_soother` resolve to `mrSoother` |
| Persisted state | `.mstudio` song with all 44 presets round-trips (test); saved state is printable ASCII, bounded (at most 64 KB), and never carries live state |
| Malformed state | garbage, NUL, oversized and 600 fuzzed states are rejected without harm; a state whose tail does not parse leaves the current state untouched (atomic load) |
| External key | block-size independent output (bit-identical at blocks 1, 64, 127, 512), key status decays to "connected silent", disconnected key gives an exact null; missing-key UI state verified in section 4 |
| PDC | latency is reported from the parameters before the first block (fixed N samples per sample rate, 0 in Low-Latency Tracking), so the project player delays other channels exactly |
| Safety of inputs | NaN, infinity and denormal input never reach the output (test) |
| Scope creep | `Theme.cpp`, `StudioEq.cpp` and `MrDenoise.cpp` untouched; the 6 other effect test files received only the 45 to 46 count update |
| Network, secrets, file access | none added by this effect (pure DSP plus native UI) |

## 6. T12 Standalone HTML reference check (read-only, outside the repository)

Tooling: Playwright was not installed. The installed Edge (version 159, headless mode) was driven over its remote-debugging protocol from a Node script. The three reference files were opened read-only by file URL; nothing was copied into the repository.

| Check | Spectrum Desk | Preset Studio | Mastering Monitor |
|---|---|---|---|
| Console errors, warnings and exceptions | 0 | 0 | 0 |
| Palettes in the look selector (distinct palette values when cycled) | 14 (14) | 14 (14) | 14 (14) |
| Presets in the selector / recipe data | 44 / 44 | 44 / 44 | 44 / 44 |
| A / B (store B, step presets, return to A restores A) | works | works | works |
| Missing key (Disconnected) | status "Key missing, no reduction" and "Reduction is idle" | same | same |
| Motion pause toggle | toggles | toggles | toggles |
| Delta listen toggle | pressed | pressed | pressed |
| No horizontal overflow at 390, 768 and 1280 px width | pass | pass | pass |
| Preset library list | not shown | 62 library rows | not shown |

Notes: (1) in headless mode motion starts paused, which matches the reduced-motion default; one click turned it on. (2) This is a structural check of the references, not a pixel comparison with the native editor; the native views were checked against the documented layout in section 4. (3) Palette count 14 vs the native 10 looks is explained in section 4.

## 7. T11 Listening ledger

| Item | Status |
|---|---|
| Human ear audition of all 44 factory recipes (`R01..R11`, `V01..V09`, `D01..D06`, `G01..G05`, `K01..K04`, `B01..B03`, `M01..M05`, `I00`) on real material | PENDING (user-side listening required) |
| Automated DSP measurement of the same recipes (finite audio, cap, latency, nulls) | done, passes; this does not replace ears |
| Suggested human pass | Delta and Band listen on a harsh vocal (R01), an acoustic guitar and upright bass (R04, R11), a kick-keyed synth (R08), the mastering finish (M01), and Clean reference (I00) for transparency; compare at matched loudness |

## 8. Defects and advisories

No Critical, High or Medium defects remain open. Defects found earlier in the swarm (block-size dependence of the external key, zero latency before the first block, low-band heap overflow, key activity never decaying, 10-insert cap on `leadVocal`, non-atomic state load) were fixed before this QA pass and re-verified here through the full suite.

| Id | Severity | Finding | Suggestion |
|---|---|---|---|
| S3-1 | S3 | At 50% scale the node strip, knob captions and axis labels are about 5 to 6 px; legible only on a high-density screen | accept (the scale is opt-in) or raise the minimum compact label height |
| S3-2 | S3 | Cut application at low frequencies keeps the main frame's 46.9 Hz resolution (detection uses the finer analyzer); reported by the build agent and not auditioned | confirm by ear on R04 / R08 / R11 |
| S4-1 | S4 | Help capture shows steps 1 to 6 and the start of step 7; steps 7 and 8 need scrolling, which a still capture cannot show | none |
| S4-2 | S4 | The capture harness shows the preset name "Custom *" (default parameters), not a factory preset; the preset drawer list is verified only for R01..R09 | none |
| S4-3 | S4 | Plot legend and axis text at 100% is small (about 8 px) | none |
| S4-4 | S4 | Native editor follows 10 app looks while the reference previews 14 demonstration palettes (by design, section 4) | none |

## 9. Handoff

- Verdict: PASS_WITH_CONDITIONS (condition: human listening, PENDING).
- `tests/dsp/MrSootherTests.cpp` and the other 6 untracked source and resource files must be added by the commit (untracked at time of QA).
- Highlight screenshots for the conversation (in the external `qa-shots/` folder): `mr-soother-100-studio-night.png`, `mr-soother-drawer-studio-night.png`, `mr-soother-monitor-studio-night.png`, `mr-soother-50-compact-studio-night.png`.
