# Music Studio design system

Music Studio should feel like a well made interactive web product, not a hardware rack on a screen. This file is the single reference for how the app looks. It follows the structure of the public DESIGN.md format (identity, tokens, typography, components, rules) and the principles collected on styles.refero.design: one clear mood per look, one accent colour, editorial type, calm surfaces, generous spacing. No palette, typeface or layout was copied from any product or site.

## 1. Principles

1. **One signal per screen.** Each look has exactly one accent. It marks what is live: play state, the selected tool, the focused control. Everything else is neutral.
2. **Calm surfaces, dense data.** Panels are quiet so that clips, notes and meters can carry colour. Track colours are content, not chrome.
3. **Editorial headings.** Panel headings use a serif display face in sentence case (web looks). Data, numbers and time use monospaced figures.
4. **Tokens only.** UI code never writes a hex value. Every colour comes from `ui::colour::*`, every radius from `ui::size::*`, every font from `ui::font*()` (src/app/Theme.h). A new colour need means a new token in every look.
5. **Accessible by default.** WCAG 2.2 AA contrast for text and controls, checked by `node tools/design/contrast.mjs`. Keyboard paths for every common task. Focus is always visible.
6. **Same layout in every look.** Looks change colour, radius and heading style. They never move, hide or resize controls, so muscle memory survives a theme change.
7. **Motion is feedback.** Hover and press states change in one step; no decorative animation.

## 2. Looks

| Id | Name | Mood | Base | Accent | Radius (panel / small) | Headings |
| --- | --- | --- | --- | --- | --- | --- |
| `studio-night` | Studio Night | Layered graphite, one violet signal | dark `#12151a` | `#8b7cff` | 6 / 4 | caps label |
| `paper-atelier` | Paper Atelier | Warm paper, ink and a single ember | light `#f8f5ef` | `#c4471f` | 10 / 6 | serif |
| `moss-signal` | Moss & Signal | Deep moss with a lime signal | dark `#0f1c15` | `#c5f03a` | 10 / 6 | serif |
| `gallery` | Gallery | White walls, black type, one cobalt accent | light `#ffffff` | `#2b59ff` | 12 / 8 | serif |
| `afterglow` | Afterglow | Deep ink, soft glowing outlines, one cyan signal | dark `#060a14` | `#3ee0ff` | 12 / 8 | caps label |
| `dusk-rose` | Dusk Rose | Plum dusk with a rose signal | dark `#1e1622` | `#ff8fb1` | 8 / 5 | caps label |
| `sea-glass` | Sea Glass | Deep teal water, one sea-glass green | dark `#11201f` | `#5fe3c0` | 8 / 5 | caps label |
| `ember` | Ember | Charcoal and a warm ember orange | dark `#1d1410` | `#ff9a4d` | 8 / 5 | caps label |
| `linen` | Linen | Natural linen with a forest green signal | light `#fbf9f4` | `#2f6f4f` | 8 / 5 | caps label |
| `high-contrast` | High Contrast | Black, white and one yellow signal | dark `#0a0a0a` | `#ffd400` | 8 / 5 | caps label |
| `custom` | the user's name | Your own colours, contrast-checked | worked out | the user's | 8 / 5 | caps label |

Switch looks with the palette button in the transport bar. The choice is saved per user ("Music Studio/app.settings", key `look`) and applies live, without a restart.

Screenshots: docs/screenshots/01 (Studio Night), 06 (Paper Atelier), 07 (Moss & Signal), 08 (Gallery), 65 (Afterglow), 91 (the Looks window in Studio Night and each Review 1 look), 94 (a look made from two colours).

The five Review 1 looks (ADR-0097) were worked out with `model::palette::derive` from a canvas, panel, text and signal colour, then written into `Theme.cpp` as literals so `contrast.mjs` checks them like every other look. High Contrast was then tuned by hand: brighter secondary text (`#d6d6d6`) and stronger lines. Older screenshot scenes render in the first five looks only (`shotLooks()`), so the screenshot set does not double.

**Make your own.** The Looks window (transport look button, or View > Look > Looks, your own look and icons) takes two hex codes (canvas, signal) or five (canvas, panel, control, text, signal). `model::palette::derive` works out every token, using Studio Night's or Paper Atelier's semantic and band colours for dark or light canvases, and moves only what cannot pass: text toward white or black, the signal toward white or black, band colours toward the text. It runs the same 17 required pairs as `contrast.mjs` and shows the result live; Save is disabled until all pass. The look is stored as its name and five codes (key `customLook`) and worked out again at start, so it gains any token added later.

**Instrument icons.** The owner's 48 line icons (`resources/icons/instruments`, colour and metadata stripped, black strokes replaced at draw time) are drawn in their family's colour: vocals `band7`, drums and brass `band6`, guitars `band5`, synths and winds `band4`, bass `band3`, keys `band2`, strings `band1`. The band tokens already keep 3:1 on `panel` in every look, so the icons do too. `model::icons` picks one from a part's name first, then its role; a part with no match keeps its colour dot (track headers) or its kind icon (rack).

Afterglow is the only look with `glow` on: `ui::drawCard` adds a soft shadow in the card's outline colour (35 % alpha, 14 px) behind guide cards and the open guide step. Glow is decoration only; the outline itself carries the state, so nothing depends on seeing the glow.

## 3. Colour tokens

Every look defines all of these (src/app/Theme.cpp, `looks()`).

| Group | Tokens | Use |
| --- | --- | --- |
| Surfaces | `canvas`, `panel`, `raised` | window, panels, popovers |
| Controls | `control`, `controlHover`, `controlDown` | button and field fills by state |
| Lines | `hairline`, `line`, `lineStrong` | dividers, borders, control outlines |
| Text | `text`, `textDim`, `textFaint` | primary, secondary, hints and meta |
| Signal | `accent`, `accentSoft`, `onAccent`, `playhead` | live state, selection, text on accent |
| Status | `record`, `success`, `warning`, `danger`, `mute`, `solo` | transport and channel states |
| Grids | `gridBar`, `gridBeat`, `gridStep`, `blackKeyRow`, `whiteKeyRow` | arrangement, step and piano roll grids |
| Meters | `meterLow`, `meterMid`, `meterHigh`, `meterTrack` | level meters |
| Content | `onContent` | text and marks on content colours (chord degree colours) |
| Bands | `band1` to `band7` | frequency bands, low to high (sub to air), in guides, the Studio EQ and the Frequency guide; light looks use deeper shades |

Track and instrument colours (`ui::trackColour`) are shared by all looks so a song keeps its identity. So are the seven chord degree colours (`harmony::degreeColour`, ADR-0070) and the piano key faces (`pianoWhite`, `pianoBlack`), which no look overrides.

## 4. Contrast requirements

Checked by `tools/design/contrast.mjs` against every look; it exits non-zero on a failure.

| Pair | Minimum |
| --- | --- |
| `text` on `canvas`, `panel`, `control` | 4.5:1 |
| `textDim` on `panel`, `control` | 4.5:1 |
| `textFaint` on `panel` | 3:1 (hints and meta only, never essential text) |
| `onAccent` on `accent` | 4.5:1 |
| `accent` on `panel` | 3:1 (WCAG 1.4.11, non-text contrast) |
| `onContent` on each chord degree colour | 4.5:1 |
| `band1` to `band7` on `panel` | 3:1 (graphics; band names are always written next to the colour) |

Result on 6 Dec 2026: all looks pass. Result on 12 Dec 2026 with Afterglow and the band tokens: all five looks pass. Result on 13 Dec 2026 with the five Review 1 looks: all ten pass. Studio Night's `onAccent` was changed from white (3.27:1, a fail) to graphite (`#0c0e12`) to pass.

## 5. Typography

| Role | Face | Where |
| --- | --- | --- |
| UI | Inter (OFL) | labels, buttons, lists |
| Display | Instrument Serif (OFL) | panel headings in web looks |
| Numbers | JetBrains Mono (OFL) | time, tempo, values |

All three are embedded; the OFL allows bundling. Sentence case everywhere except Studio Night's small caps panel labels.

## 6. Components

Widgets live in src/app/ui/Widgets.h and are reused, never re-drawn per view.

- **IconButton, PillToggle:** take a colour *token reference* for their on state, so they follow the look. Passing a temporary colour is a compile error by design.
- **Knob:** fill follows a token (default `accent`).
- **Panel header:** `ui::drawPanelHeader` draws serif sentence case or caps labels depending on the look.
- **Mixer strip:** name, effect slots (green dot = on, faint = bypassed, a warning-colour bar under dynamics shows gain reduction), send rows (the fill is the level; drag sideways to change it), pan with mute and solo on one row, fader and meter, the output pill ("→ Master" or a bus), and the dB readout. The master strip shows S, I and TP loudness instead of sends and output.
- **Effect editor:** a non-modal floating window (always on top so playback and mixer stay live) with a serif title, one-line description, one knob per parameter with its value in mono figures, an On toggle, a Presets button, and for dynamics a sidechain picker and a gain-reduction bar. Custom scalable editors (such as **Mr Tone EQ** `640×192`, **Mr Tuner** `480×236`, **Mr Utility** `500×204`, **Mr Glue** `580×244`, **Mr MultiComp** `680×312`, **Mr Doubler** `560×240`, **Mr AutoPitch** `640×278`, **Mr Denoise** `580×248`, **Mr Flanger** `540×218`, **Mr Tremolo** `560×226`, **Mr Amp** `620×256`, **Mr Tone Shaper** `500×214`, **Mr PoorMan Tec** `640×310`, **Mr Solid-EQ** `680×308`, and **Mr Tape** `580×244`, `50%–200%`) lock aspect ratio on the content area only and provide a bottom-right corner grip handle. **Mr Tuner** leads with center note + octave, live frequency, center-zero `±50 ct` scale (`±2 ct` `success` lock zone, non-color directional cues), confidence bar, automatic silence stale-note clear (`--`), local `A4 Reference` (`430–450 Hz`), click-free `MUTE` pill, and single host `ACTIVE/BYPASSED` toggle. **Mr Utility** pairs `TRIM`, `WIDTH`, and `BALANCE` rotary knobs with `INV L`/`INV R`/`MONO`/`SWAP L/R` pills and a live center-zero phase correlation bar (`success`/`warning`/`danger` + numeric readout). **Mr Glue** features a top `0..-20 dB` `warning` Gain Reduction bar with calibrated ticks above 7 bus-compressor knobs (stepped Ratio/Attack/Release + Auto, detector-only SC HPF, Makeup, Mix) and a header Sidechain Key selector. **Mr MultiComp** pairs an interactive draggable 3-band LR4 crossover bar above three `band3`/`band5`/`band6` strips with per-band Solo/On pills, vertical GR meters, and 5 dynamics knobs. **Mr Doubler** displays a live Stereo Field Visualizer (`DRY` center + `accent`/`success` `Voice L`/`Voice R` spread badges + `MONO CHECK` pill) above 8 vocal-doubler knobs. **Mr AutoPitch** combines Key/Scale selectors, a clickable 12-note piano mask (`pianoWhite`/`pianoBlack`/`accent`/`success`), a live `DETECTED -> TARGET` pitch & `±50 ct` correction meter, and 6 vocal-correction knobs. **Mr Denoise** renders a 32-band live input spectrum (`accent`) overlaid with its learned noise-floor curve (`warning`) above `LEARN NOISE` / `RESET` / `LISTEN: NOISE ONLY` capture controls and 4 spectral suppression knobs. Clicking **Presets** opens a dedicated resizable floating window (`520×380` to `1600×1200`, responsive 1–5 column card grid, Hear on hover, and Save as preset) so presets are never clipped by compact effect windows. All floating windows and modal dialogs centre and clamp strictly to the single monitor displaying the main app window (ADR-0125).
- **Setup window:** a rail of pages on `canvas` (icon, name, one-line caption; the open page has an `accentSoft` fill, keyboard focus an `accent` ring, arrow keys move between pages) and a form on `panel`: page title, intro in `textDim`, sections divided by a hairline (caps labels or serif headings by look), a 168 px label column, controls on the right, hints in `textFaint` under the control. Warnings keep their text in `text` and carry a `warning` bar at the left, so meaning never rests on the warning colour's contrast. Screenshots: 29 to 33.
- **Song info form:** a modal window with a serif title (caps labels in Studio Night), three groups (Song, Credits, Performers) in a three-column grid, a label above every field, and one accent button for the main action. Missing fields get a `danger` outline and "Required" in their label row only after the first try to confirm, and the footer counts what is left. Screenshots 29 and 30.
- **Browser:** panel header, four text-only segments (All, Song, Plugins, Starred), the search field with a search icon, then folding sections (caps labels with a count in mono figures). Rows: icon in the item's content colour, name in `text`, type or `#tags` in `textFaint` at the right, and a star: filled `accent` when starred, a `textFaint` outline on hover or selection. The selected row has an `accentSoft` fill and, with keyboard focus, an `accent` ring; a previewing file says "Playing" in `accent`. Empty tabs show a hint in `textFaint`. Screenshots 39 to 41.
- **Plugin picker (F8):** a card on `raised` over the window dimmed with `canvas`, heading by look (serif or caps), search at the top right, sections Starred, Instruments (built-in sounds and plugin instruments), and Effects (built-in effects including MrTone EQ plus scanned plugin effects). Tiles on `control` with a `line` outline; hover `controlHover`, the highlighted tile `accentSoft` with an `accent` outline; a starred tile shows an `accent` star. Screenshots 42 in all four looks.
- **Plugin window preset bar:** a 40 px bar on `raised` above the plugin's own editor: Presets and Save preset on the left, Store spare and Swap with spare on the right (standard buttons).
- **Chord lane and Chords tab:** a chord is a block in its degree colour with a serif roman numeral (figure raised and smaller) and its name in `onContent`. Chords outside the key get diagonal stripes, so colour is never the only cue. The selected chord has an `accent` ring. In the tab, pads sit in rows (key, borrowed, secondary) with the number key in the corner. The inspector is on `raised`: 96 px label column, controls on the right, shape chips that wrap, and a small keyboard with the voiced notes in `accent`. Screenshots 48 in all four looks.
- **Chord ideas pages (ADR-0073):** a text-only page switch (Pads, Next, Progressions, Voicings, Bass notes) at the top of the Chords tab. Cards are on `control` with a `line` outline, `controlHover` on hover and an `accent` outline when chosen. A Next card shows the chord block, a caps strength label (Strong gets an `accent` dot, while the word stays in `text`, so meaning never rests on accent contrast), the function and name in `textFaint`, the reason in `text`, and "Your songs: n×" in `textFaint`. Progression rows show the name and feel on the left, then the chord blocks, then a "Fits here" or "Mine" badge. Voicing cards show the label, the notes in mono, and a small keyboard. The key faces use `pianoWhite` and `pianoBlack`, with the notes lit in `accent`. Screenshots 53 to 56.
- **Key panel and key changes (ADR-0074):** the circle of fifths uses `control` (majors) and `panel` (minors) segments with `raised` gaps; the chosen key is filled `accent` with `onAccent` text, the current key gets an `accent` outline, hover is `controlHover`. Scale rows use `accentSoft` plus an `accent` dot when chosen, the mood line in `textDim`. On the chord lane a key change is a 2 px `text` line with the key in a `text` tag (`panel` letters); chords starting there sit under the tag. The piano roll's chord strip reuses the degree colours with `onContent` names; chord-tone rows are tinted with the degree colour at 10 %. Screenshots 57 to 59.
- **Lyrics lane (ADR-0076):** a `panel` lane with a `hairline` top edge; lines are `raised` blocks with a `line` outline (`accent` when selected), words in `text`, the syllable count in `textFaint`, bar lines in `gridBar`. A line being dragged or written is an `accentSoft` ghost. The header button matches the Chords button. Screenshot 64.
- **Guides panel (ADR-0077):** a panel up to 360 px wide in the right slot (it and the co-producer take turns). The list shows a card per guide on `raised` (via `ui::drawCard`): caps topic label in `textFaint`, title in `text`, summary in `textDim`, "n of m" in mono and a 3 px progress bar in `accent` on `control`. In a guide, each step is a row with a numbered circle (`line` outline; a done step gets a `success` tick on a 20 % `success` tint); the open step is a card with an `accent` outline, its body in `textDim`, standard buttons for Show me and the step's actions, and the check hint in `textFaint`. Screenshots 66 and 67.
- **Master tab (ADR-0078):** a toolbar (target segments, reference button, "Ref" icon toggle, status in `textDim` at the right, Measure as the one `accent` button, Versions), then the seven steps as cards: the current step has an `accent` outline over `accentSoft`, a done step a `success` tick, the rest a `line` outline (`lineStrong` on hover); captions in `textFaint` show only when a card is at least 128 px wide. Three cards below on `raised`: Loudness (caps labels, 24 px mono figures, the short-term curve in `meterLow` over a sunken field, the target as a dashed `accent` line), Tonal balance (bars in `band1` to `band7`, the reference as `text` outlines, band names written under each bar) and Checks (status icons in `success`, `warning`, `danger` or `textFaint`, always with a written title, so colour is never the only cue). Screenshots 68 and 69.
- **Stage (ADR-0079):** a mode of the mixer. A half circle on `raised` with `line` and `hairline` arcs for front, middle and back and caps labels in `textFaint`; dots of 26 px in the channel's colour, hollow (a 2 px ring on `panel`) until placed, the selected dot ringed in `accent`, the hovered one in `lineStrong`; crowded pairs joined by a dashed `warning` line and listed in words, so colour is never the only cue. Names sit on a `panel` pill under each dot and are left out when they would overlap; the tooltip always names the dot. A 230 px side column shows the selected channel's values in mono figures, the crowded list (at most three) and the actions, with Place all by role as a full-width button. Screenshot 70.
- **Frequency view (ADR-0080):** a mode of the mixer. The plot is a card on `raised` with `hairline` grid lines, a `line` 0 dB line, mono labels in `textFaint` (frequencies under the plot, dB in a gutter to its right). HOME is shaded with `text` at 4% and labelled in `textFaint`; CHARACTER is shaded `accentSoft` and labelled in `accent`; the suggested low cut is a dashed `textFaint` line. The spectrum fills in `meterLow` at 16% with a `meterLow` outline (dimmer when held). The EQ curve is a 2 px `accent` stroke over a 10% fill (`textFaint` when the EQ is off); bell and shelf handles are circles ringed in their band colour (filled when they have gain), cut handles are rounded squares in `panel`; the selected handle gets an `accent` ring, the hovered one `lineStrong`. Clashing octaves get a `warning` bar along the bottom and are listed in words with their share, so colour is never the only cue. The seven bands sit under the plot in their band colours. Screenshot 71.
- **Studio Synth editor (ADR-0081):** a call-out on `raised`, opaque so the view behind never shows through. A `displayFont` title with the instrument and preset in `textDim` caption, the preset menu and Reset at the right. Sections are cards on `panel` at 60% with a `line` border and caption titles in `textFaint`, laid out in signal order on three rows. Knobs use the shared knob widget with mono values; choices are the shared segmented control, with the oscillator and LFO waves as icons and text widths measured from the label so nothing is cut. Envelope sections show a small `accent` curve in the title row. Screenshot 72.
- **Beat guide (ADR-0082):** no new surfaces: the guide panel, the rack and the arrangement as they are. Guide buttons say what they changed in the status bar with the undo key; a built song is brought into view in the arrangement rather than left below the fold. Screenshots 73 and 74.
- **Arrangement clips and waveforms (ADR-0129):** Clip headers use `ui::textOnColour()` (`>= 4.5:1` WCAG AA ink on every clip colour across dark and light looks); selected clips carry an `accent` border. Audio waveforms render a dual-layer peak silhouette + inner RMS core with theme-adapted contrast, stereo L/R split on rows `>= 42 px` tall, zoom-adaptive sample polylines below `2` samples/pixel, live gain/fade/crossfade envelope shaping, `danger` clip-overload caps above `0 dBFS`, and dashed loop seams. Hovering an audio clip reveals its top-corner fade handles (with right-click shape menu) and horizontal clip-gain line (double-click resets to `0 dB`); dragging either displays a floating `raised` + `accent`-bordered mono readout pill. Overlapping audio clips display equal-power `accent` X-crossfade curves over the overlap zone.
- **Guitar fretboard (ADR-0130):** A dock tab (`Guitar`, `ui::icons::fretboard()`) beside `Piano` and `Chords`. A sunken `raised` 24-fret neck with `line` fret wires, `lineStrong` tapered strings, `textDim` nut (`accent` capo bar when `capo > 0`), and `band3`/`band6` scale rings (`Notes` or `Degrees`). Active chord voicings use `accent` for root notes and `band5` for chord tones (`band4` for custom right-clicked grips) with `ui::textOnColour()` labels; live sounding notes glow in `accent` with `onAccent` ink. Screenshots `102-guitar-fretboard-*`.
- **Song starter & rhythm panel (ADR-0133, ADR-0134):** A dock tab (`Starter`, `ui::icons::starter()`) beside `Chords` and `Mixer`. Top header holds deterministic `Seed`, `Listen` / `Stop` audition, `Regenerate`, 1-undo-step `Apply to song`, and `Build arrangement`. Left `raised` control card houses Style/BPM/Key/Mode/Bars/Comp selectors, `Turnaround fill` and `Melody` pills, a 2×3 grid of rotary `ui::Knob` feel controls (`Energy`, `Density`, `Syncopation`, `Complexity`, `Swing`, `Humanize`), `ARRANGEMENT FORM` template picker (`Pop standard 60b` / `Club build 40b` / `Compact sketch 24b`), and 5 `warning`-tinted per-part lock toggles (`Chords`, `Drums`, `Bass`, `Comp`, `Melody`). Right `canvas` preview displays degree-coloured chord cards (`ui::textOnColour()` ink), a multi-bar velocity-scaled drum step grid (`accent`/`record`/`success`) with turnaround fill highlight, and stacked `Bass`/`Comp`/`Melody` piano-roll strips. Screenshots `103-rhythm-starter-*`.
- **Dock tabs:** below a 1360 px dock the 12 tabs show icons only, with the label first in each tooltip, so the views' own header controls always have room.
- **Co-producer panel:** chat bubbles use `accentSoft`; changes use `success`; problems use `warning` and `danger`.

- **Mr Britie editor (ADR-0189):** A scalable effect window (`940 x 440` at `100%`, aspect-locked `50%..200%`, corner handle, double-click resets to `100%`; below `75%` a compact header plus `Preamp` / `Channel` / `Dynamics` section tabs in a scrollable viewport). Token-only: every fill, line and ink is a `ui::colour::*`, `ui::size::*` or `ui::font*()` value, with zero hex literals, so it follows all 10 looks. Signal-order columns (Preamp, Channel, Dynamics widest) sit on `raised` cards. Functional colour: gain dials `record`, output and HPF dials `band3`, limiter row `text`, compressor row `warning`, the `1x` oversampling pill `success` and the `4x` pill `danger` (each with text, never colour alone), the latched `OVER` badge `danger` with `ui::textOnColour()`, and the `DIRECT` / `VIA PREAMP` path pill `accent` with `onAccent`. Twin `WET GR` needle meters use `meterTrack`, `meterLow`, `warning` and `meterHigh`. Hit targets are `>= 24 px` for buttons and `>= 36 px` for dials, with `2 px` `accent` focus rings and full keyboard control.
- **Mr Machinist editor (ADR-0190):** A scalable, wide and shallow tape-machine rack (`900 x 390` at `100%`, aspect-locked `50%..200%`, bottom-right handle, double-click resets only the current window to `100%`; the Size menu offers `Save as Default` and `Reset Default Size` through `mrMachinistDefaultScale`; below `75%` a compact layout keeps every control readable). Token-only: every fill, line and ink is a `ui::colour::*`, `ui::size::*` or `ui::font*()` value, with zero hex literals, so it follows all 10 looks. The seven sound controls (`INPUT`, `DRIVE`, `OUTPUT`, `IPS`, `W/F`, `NOISE`, `BIAS`) sit on `raised` cards in signal order. The `NOISE` readout says `Off` in words at its lowest step and a value such as `-78 dBFS` above it, `BIAS` reads as a percentage, and the `IPS` choice shows `7.5` or `15` as text. The `I/O` switch is a pill reading `I  ACTIVE` or `O  BYPASSED` that follows host bypass and never relies on colour alone, and an `OVERLOAD` badge carries text as well as colour. Hit targets are `>= 24 px` for buttons and `>= 36 px` for dials, with `2 px` `accent` focus rings and full keyboard control. It is a separate editor from Mr Tape, which keeps its own look.

## 7. Rules for contributors (and agents)

- Add or change a colour only through tokens, in every look at once, then run the contrast check.
- After any UI change, run the app with `--screenshots <dir>` under each look and look at them before asking for review.
- Do not add a look without a name, a one-line mood, and a passing contrast check.
- Never import a palette, logo, typeface or layout from another product.

## 8. Known gaps

- Step pads in light looks are low contrast when off; acceptable because state is also shown by fill, but worth a pass.
- *(Resolved in ADR-0097: High Contrast look added; resolved in ADR-0129: adaptive luminance-based clip header text contrast `>= 4.5:1` across all looks.)*
