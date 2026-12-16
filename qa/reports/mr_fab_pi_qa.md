# Mr. Fab-pi (native:mr_fab_pi) - Independent QA Report

- Effect: Mr. Fab-pi, 24-band mastering and spectral equalizer (`EffectType::mrFabPi`)
- Branch: feat/native-mr-fab-pi-mastering-eq (base main at f687530, work tree uncommitted at time of QA)
- Method: clean-room, strictly read-only on `src/**`, `tests/**`, `resources/**`, `docs/**`, `README.md`. Only this report and QA screenshots (written outside the repository) were created.
- Run id: r-20261216-1746-mr-fab-pi (screenshots under its `qa-shots/` folder, outside the repository)

## VERDICT: PASS_WITH_CONDITIONS

| Item | Result |
|---|---|
| Open Critical defects | 0 |
| Open High defects | 0 |
| Open Medium defects | 1 (M1, release binary freshness; rebuild only, no code change) |
| S3 / S4 advisories | 4 S3, 3 S4 (section 7) |
| Full ctest (Release) | 1124 tests, 0 failed, 6 environment skips |
| Mr. Fab-pi PNGs visually inspected | 13 of 13 fresh captures |
| Human ear audition of the 24 factory presets | PENDING (user-side listening required) |

Conditions to close before ship: (1) relink `Music Studio.exe` after the last source change (M1); (2) human listening pass (section 6).

## 1. Static clean-room, token and hygiene audit

Scope: 34 files (26 modified vs main, 8 untracked). Added lines of modified files come from `git diff main -U0`, new files are scanned in full.

| Check | Result |
|---|---|
| `git diff --check` | clean (exit 0) |
| Hex colour literals (`0x` + 6 or 8 digits, `#RRGGBB`) in `src/app/views/MrFabPiView.h/.cpp` | 0 (3965 added lines scanned) |
| `juce::Colours::*` in `MrFabPiView.h/.cpp` | 0 |
| Raw `juce::Colour (` constructors in `MrFabPiView.*` | 0 (120 lines use `colour::` tokens) |
| Hex literals or `Colours::` in the 85 added lines of `src/app/MainComponent.cpp` | 0 |
| Non-ASCII in added lines of `MrFabPi.h`, `MrFabPi.cpp`, `MrFabPiView.h/.cpp`, `Effects.cpp`, `BuiltInPresets.cpp`, `ProjectFile.cpp`, `SongTools.cpp`, `MainComponent.cpp`, `tests/dsp/MrFabPiTests.cpp` | 0 bytes in every file |
| Non-ASCII in `resources/guides/mr-fab-pi.json`, `resources/presets/mr_fab_pi_presets.json` | 0 bytes |
| Non-ASCII elsewhere | README.md added row: 7 chars (typographic, same style as neighbouring rows); `docs/mockups/mr_fab_pi_ui_workbench.html`: 107 raw bytes (typographic dots, docs-only file, allowed) |
| Third-party company, brand or plugin names in added lines and new files (about 120-term list covering equaliser, dynamics, DAW, hardware-console and platform vendors) | 0 hits |
| Private local paths (drive-letter user, project or temp paths, user-profile folders, app-data folders) in added lines and new files | 0 hits |
| Trailing whitespace / CR in new files | 1 stray CR and 1 trailing space, both on `src/dsp/include/ms/dsp/MrFabPi.h` line 161 (S4-3) |

This report itself was scanned with the same lists before hand-off: 0 brand names, 0 private paths.

## 2. DSP / Audio

| Check | Result |
|---|---|
| `ms_dsp_tests.exe "[fabpi]"` | all passed, 78912 assertions in 44 test cases |
| `ms_songfile_tests.exe "[fabpi]"` | all passed, 33275 assertions in 3 test cases |
| `ms_engine_tests.exe "[fabpi]"` | all passed, 207 assertions in 1 test case |
| Total [fabpi] | 48 test cases, 0 failed (matches the test receipt) |
| Hidden benchmark `[.perf][fabpi-perf]` (48 kHz stereo, block 512, 12 bands, one core) | Zero Latency 3.04 %, Natural Phase 6.67 %, Linear Phase Medium 10.81 %, Natural + 2 Spectral bands 8.59 %; 12 assertions passed |
| Full `ctest --test-dir build -C Release --output-on-failure` | 100 % passed, 0 failed of 1124; skipped (environment): MP3/LAME export, ffprobe tag check, video probe, container variants, frame stream, VID-01/02 (6 total) |

Honest scope note: these are automated measurements (null tests, exactness, latency, block-size independence, PDC, bypass). They are not a substitute for listening (section 6).

## 3. UI, visual, scaling and themes

Fresh capture: `Music Studio.exe --screenshots <folder>` (the option has no scene filter: it renders every view, 364 PNGs, exit code 0, about 59 s). The 13 `mr-fab-pi-*` files were copied to `qa-shots/` and each one was opened and inspected.

| Screenshot | Verified |
|---|---|
| `mr-fab-pi-100-studio-night.png` | v2 unified header: 5-bar waveform glyph, title "Mr. Fab-pi" with subtitle, preset selector with prev/next, Undo/Redo, A, B, A->B (copy), Full Screen, Size 100 %, Help, Active power button; EQ canvas with pre/post analyzer fill and curve; floating band inspector with Shape, Freq, Gain, Q, Slope, Place, Dyn and Trig/Thr/Split/Solo/Spectral/Ext SC/Bypass/Delete; vertical peak meter with -1.5 readout; bottom bar (EQ Sketch, Grab, Piano, mode, Instances, Pre+Post, Clean, output, EQ Match, MIDI Learn, All controls); resize handle. No clipping or overlap. |
| `mr-fab-pi-100-paper-atelier.png` | light look, same layout, ember accent, tokens only, all text legible |
| `mr-fab-pi-100-high-contrast.png` | yellow-on-black, strong outlines, legible |
| `mr-fab-pi-100-linen.png` | light look, forest green accent, legible |
| `mr-fab-pi-100-sea-glass.png` | dark teal look, green accent, legible |
| `mr-fab-pi-75-studio-night.png` | proportional scale, no clipping, text slightly smaller, still readable |
| `mr-fab-pi-50-compact-studio-night.png` / `...-paper-atelier.png` | compact 30 px header (glyph only, title dropped, "?" for Help, "50%" size chip), curve, meter and bottom bar stay inside the frame; inspector hidden by design at compact scale (`map.compact`); labels about 6 to 7 px (S3-3) |
| `mr-fab-pi-piano-studio-night.png` | Piano strip under the canvas with note labels and a highlighted band key; "20k" axis label touches the keyboard end (S4-2) |
| `mr-fab-pi-spectral-studio-night.png` | Linear - High mode chip, band 6 selected with Spectral toggled on, yellow reference line, DYN readout -4.0 dB |
| `mr-fab-pi-instance-list-studio-night.png` | left overlay with Instance List / EQ Match tabs, close button, collision hint line, "(this)" row; "0 bands" shown for this instance (S3-1) |
| `mr-fab-pi-bypassed-studio-night.png` | power button reads "Bypass", curve and bands desaturated, analyzer greyed |
| `mr-fab-pi-help-studio-night.png` | 8-step guide page, scrolled viewport (steps 1 to 6 and the start of 7 visible in the 720 x 640 capture; rest by scrolling), pure text, no raw parameter ids |

Theme coverage (honest note): `src/app/Theme.cpp` defines 10 built-in DAW looks (studio-night, paper-atelier, moss-signal, gallery, afterglow, dusk-rose, sea-glass, ember, linen, high-contrast) plus a custom look. `docs/mockups/mr_fab_pi_ui_workbench.html` previews 14: the 10 built-ins, Porcelain, and 3 soft variants (Paper Atelier Soft, Gallery Soft, Linen Soft), i.e. 4 preview-only looks that do not exist in the app. `MrFabPiView` uses `ui::colour::*` tokens exclusively (0 literals), so all 10 built-in looks and any custom look render from tokens. Rendered and inspected here: 5 looks (studio-night, paper-atelier, high-contrast, linen, sea-glass: 3 dark, 2 light, one high-contrast). The other 5 built-in looks were not rendered by the app capture; they are covered by the token argument and by the contrast gate below.

| Gate | Result |
|---|---|
| `node tools/design/contrast.mjs` | exit 0, "All required pairs meet WCAG 2.2 AA" |
| 50 / 75 / 100 % scaling | no clipping, overlap or blur seen (see S3-3 for text size at 50 %) |

## 4. Integration, data and security

| Check | Result |
|---|---|
| `resources/presets/mr_fab_pi_presets.json` | valid JSON; format `mr-music-studio-factory-presets`, version 1, effect `mrFabPi`, pluginId `native:mr_fab_pi`, 24 entries, every entry `readOnly: true`, 0 duplicate ids or names, 0 non-ASCII bytes |
| JSON vs `src/dsp/src/BuiltInPresets.cpp` (`mrFabPi` block, 24 rows) | scripted 1:1 comparison on id, name, group, description, parameter key set and every value: 0 mismatches (24 of 24). Groups: Default 1, Mastering 6, Vocals 6, Drums 4, Bass 2, Guitars 3, Keys 2 |
| `resources/chains/signal_chains.json` | parses; 2 added `mrFabPi` hooks (vocal chain with `mrFabPiV01CleanPopPresence`, drum bus with `mrFabPiD01DrumBusPunchOpenTop`), both labelled optional and `bypassed: true`; chain tests pass |
| `resources/guides/mr-fab-pi.json` | parses; `id` = `mr-fab-pi`, topic `mixing`, 8 steps (each id/title/body/showMe/check/hint), 0 non-ASCII bytes, no leaked parameter ids, internal keys or code tokens in any user-visible field |
| Song round trip | [songfile][fabpi] passes: 24 presets save and load with all keys; key cap in `ProjectFile.cpp` raised from 224 to 1024; saved state text is printable ASCII |
| Assistant prompt guard | `LocalModelTests` 32K guard passes after the effect catalogue compaction in `SongTools.cpp` |
| Smoke test `Music Studio.exe --version <file>` via `Start-Process -Wait -PassThru` | exit code 0, file content "Mr Music Studio 0.1.0 (Local build, build f687530)" |
| Node tooling | `scripts/validate.mjs` PASS; `node --test` on the 3 explicit files in `scripts/tests/` : 32 of 32 pass |
| Security / robustness | a text scan of `MrFabPi.h/.cpp` and `MrFabPiView.h/.cpp` for URL, socket, process-launch, shell and file-stream APIs finds none; the only environment read is the reduced-motion flag (`MS_REDUCED_MOTION`); invalid state text is refused by `decodeState` (covered by tests); no private data in resources. This is a scan plus test evidence, not a full security review. |

## 5. Compliance and clean-room

| Check | Result |
|---|---|
| Third-party names in code, presets, guide, docs, mockup, tests | 0 |
| Preset names are original role-based labels (M/V/D/B/G/K families) | yes |
| Colours only via tokens in the new view and the app hook | yes |
| ASCII-only C++ string literals in added code | yes |
| Private paths in tracked or untracked files (this report included) | 0 |
| README / DESIGN / DECISIONS (ADR-0192) / HANDOFF updated | yes; README counts (45 effects, 721 presets, 24 presets, 8-step guide) match the measured data |

## 6. Listening ledger

| Item | Status |
|---|---|
| Automated DSP, null, latency, PDC, block-size and bypass tests | PASS (section 2) |
| Human ear audition of all 24 factory presets (Init, M01-M06, V01-V06, D01-D04, B01-B02, G01-G03, K01-K02) on real material | PENDING (user-side listening required) |
| Human audition of Zero Latency vs Natural Phase vs Linear Phase character, Clean / Subtle / Warm, and Spectral Dynamics on real material | PENDING (user-side listening required) |

No claim is made here that the presets sound good; only that they load, match their manifest and pass the automated checks.

## 7. Defects and advisories

| Id | Sev | Finding | Suggested action |
|---|---|---|---|
| M1 | Medium | `build/src/app/MusicStudio_artefacts/Release/Music Studio.exe` (built 18:47) is older than `src/assistant/src/SongTools.cpp` (18:54) and `ms_assistant.lib` (18:54). A binary search confirms the exe does not contain the compacted catalogue entry `b02_*..b24_*`, so the app that was smoke-tested and used for the screenshots still carries the full 454-parameter catalogue text. Tests (ctest) were built from the newer library and pass. | Force a relink of the `MusicStudio` target before the final ship build (delete the exe or touch an app source) and re-run `--version`. No source change needed. |
| S3-1 | S3 | Instance List overlay in the capture lists "Mr. Fab-pi 1 (this) - 0 bands" while 6 bands are enabled. Likely because the capture has no live engine telemetry. | Confirm in a running session that the band count updates; otherwise show the saved band count. |
| S3-2 | S3 | Help capture is a fixed 720 x 640 viewport that ends mid step 7; step 8 is only reachable by scrolling. Matches peer help pages. | None, informational. |
| S3-3 | S3 | At 50 % the header title is dropped and labels are about 6 to 7 px; inspector is hidden. Layout is clean, small text is hard to read. | By design for the 50 % to 200 % aspect-locked scaling. |
| S3-4 | S3 | The app screenshot option cannot filter scenes, so every QA run renders 364 PNGs (about 1 minute). | Optional future filter argument. |
| S4-1 | S4 | `src/app/MainComponent.cpp`: the closing brace of the new capture block shares a line with the next comment (`}        // The co-producer: ...`). | Put the comment on its own line. |
| S4-2 | S4 | Piano capture: the right-most "20k" axis label touches the keyboard's last key label. | Nudge the axis label row up by a pixel or two, or shorten the key label. |
| S4-3 | S4 | `src/dsp/include/ms/dsp/MrFabPi.h` line 161: a stray CR control character and one trailing space inside the `decodeState` doc comment (an escaped `r` was turned into a CR, so the comment text reads "...hasReference tells whether" followed by a CR and a truncated identifier). `git diff --check` does not flag untracked files. | Retype the comment line with the full identifier, no control character. |

## 8. Screenshot inventory (outside the repository, QA run folder `qa-shots/`)

Highlights for conversation artifacts: `mr-fab-pi-100-studio-night.png`, `mr-fab-pi-100-paper-atelier.png`, `mr-fab-pi-50-compact-studio-night.png`.

All 13: `mr-fab-pi-100-studio-night`, `-100-paper-atelier`, `-100-high-contrast`, `-100-linen`, `-100-sea-glass`, `-75-studio-night`, `-50-compact-studio-night`, `-50-compact-paper-atelier`, `-piano-studio-night`, `-spectral-studio-night`, `-instance-list-studio-night`, `-bypassed-studio-night`, `-help-studio-night` (all `.png`, prefix `mr-fab-pi`). The full 364-image capture is in `qa-shots/all/`.

## Final verdict: PASS_WITH_CONDITIONS

0 Critical, 0 High. Conditions: relink the app binary (M1) and complete the human listening pass of the 24 factory presets (PENDING).
