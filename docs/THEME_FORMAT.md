# Mr Music Studio Theme Format & Theme Manager Reference

This specification is the user and developer reference for the external JSON Theme Manager (`Setup -> Appearance -> Theme Manager`, `ADR-0195`). It covers the portable `.mrtheme.json` and `.mrthemes.json` contracts, the legacy reference adapter, the optional `current-look.json` exchange snapshot, storage and upgrade rules, validation and repair, offline sharing, live reload, and recovery.

---

## 1. Design Boundary & Why Palette Changes Need No New Artwork

Build and install Mr Music Studio once. After that, adding, editing, reloading, exporting, and sharing compatible Looks works at runtime without rebuilding, reinstalling, or restarting the application.

- **One editing surface:** **Setup -> Appearance -> Theme Manager** is the single surface for browsing, creating, editing, previewing, importing, exporting, and managing Looks. **Looks** remains the collection name.
- **Shortcuts to the same page:** The transport palette button, **View -> Look -> Theme Manager...**, the existing Looks command shortcut, and Command Palette search (`settings`, `setup`, `appearance`, `looks`, `theme`, `theme manager`, `icons`) all bring the same Setup window forward on the **Appearance** page without discarding an open draft, filter, or scroll position. **View -> Look** remains available for quick switching using immutable Look IDs.
- **Visual values only (no new artwork needed):** A `.mrtheme.json` file carries colour tokens, corner radii, and three style flags (`dark`, `editorialHeadings`, `glow`). It never bundles or replaces fonts, images, SVGs, scripts, executable code, remote URLs, or layout geometry.
  - All **48 built-in instrument icons** (`resources/icons/instruments`) are stroke-only vectors re-tinted at draw time in their 9 instrument family colours (`band1..band7`), which are contrast-checked against `panel` in every Look.
  - All shared **Tabler outline action icons**, knobs, switches, segmented controls, sliders, VU and gain-reduction meters, and waveforms draw live from the active `ms::ui::colour::*` tokens and `ms::ui::size::*` radii.
  - Track colours, MIDI/chord degree colours, piano key faces (`pianoWhite`, `pianoBlack`), meter semantics, plug-in audio parameters, presets, automation, and project undo history stay untouched across theme changes.
  - Third-party VST3/AU/CLAP/LV2 plug-in editors remain under vendor control; only the Mr Music Studio host frame and preset bar follow the active Look.

---

## 2. Built-In Factory Looks (Read-Only)

All **14 factory Looks** are compiled read-only into Mr Music Studio and remain permanent recovery choices. Their IDs are reserved and cannot be overwritten by user files or imports.

| Registered ID | Display Name | Mode | Headings | Glow | Radius (`panel` / `small`) | Accent |
| --- | --- | --- | --- | --- | --- | --- |
| `studio-night` | Studio Night | Dark | Caps label | `false` | `6` / `4` | `#8B7CFF` |
| `paper-atelier` | Paper Atelier | Light | Serif | `false` | `10` / `6` | `#C4471F` |
| `moss-signal` | Moss & Signal | Dark | Serif | `false` | `10` / `6` | `#C5F03A` |
| `gallery` | Gallery | Light | Serif | `false` | `12` / `8` | `#2B59FF` |
| `afterglow` | Afterglow | Dark | Caps label | `true` | `12` / `8` | `#3EE0FF` |
| `dusk-rose` | Dusk Rose | Dark | Caps label | `false` | `8` / `5` | `#FF8FB1` |
| `sea-glass` | Sea Glass | Dark | Caps label | `false` | `8` / `5` | `#5FE3C0` |
| `ember` | Ember | Dark | Caps label | `false` | `8` / `5` | `#FF9A4D` |
| `linen` | Linen | Light | Caps label | `false` | `8` / `5` | `#2F6F4F` |
| `high-contrast` | High Contrast | Dark | Caps label | `false` | `8` / `5` | `#FFD400` |
| `porcelain` | Porcelain | Light | Caps label | `false` | `8` / `5` | `#086E68` |
| `paper-atelier-soft` | Paper Atelier Soft | Light | Serif | `false` | `10` / `6` | `#A83814` |
| `gallery-soft` | Gallery Soft | Light | Serif | `false` | `12` / `8` | `#224AE0` |
| `linen-soft` | Linen Soft | Light | Caps label | `false` | `8` / `5` | `#22593E` |

`afterglow` is the only factory Look with `glow: true`. Clicking **Edit** on a built-in Look creates a new editable draft with a fresh personal `user.` ID; exporting a built-in Look writes a portable editable copy with a fresh `user.` ID.

---

## 3. Single Theme Format (`.mrtheme.json`, Schema v1)

Checked-in JSON Schema: `resources/themes/mrtheme.schema.json`.
Checked-in reference example: `resources/themes/examples/Midnight-Mint.mrtheme.json`.

Encoding is UTF-8 without trailing content. Use `<name>.mrtheme.json` for exchange; the importer also accepts plain `.json` files that pass the exact same schema and semantic validation.

### 3.1 Top-Level Fields

| Field | Type | Required | Rules |
| --- | --- | --- | --- |
| `format` | string | Yes | Must equal `"mr-music-studio.theme"`. |
| `schemaVersion` | integer | Yes | Must equal `1`. Unsupported versions are rejected with a field error and never silently rewritten. |
| `id` | string | Yes | Immutable identity. Factory IDs are reserved. Personal IDs use `user.` followed by a lowercase UUID (`user.xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx`). Persists across rename, edit, and export; a fresh UUID is generated on Duplicate, Save As, or exporting a built-in Look. Never derived from display name or file path. |
| `revision` | integer | Yes | Positive integer (`>= 1`), incremented on content edits. Informational only: a higher revision never authorizes silent overwriting on import. |
| `name` | string | Yes | Trimmed, non-empty plain text, `1..80` Unicode characters. Control characters are rejected. |
| `description` | string | No | Optional plain text, up to `500` Unicode characters. Control characters are rejected. |
| `creator` | string | No | Optional plain text, up to `80` Unicode characters. Displayed as supplied without implying verification. |
| `tags` | string[] | No | Optional array of up to `20` short plain-text tags. Control characters are rejected. |
| `dark` | boolean | Yes | `true` for dark themes, `false` for light themes. |
| `editorialHeadings` | boolean | Yes | `true` for Instrument Serif sentence-case panel headings; `false` for Inter small-caps headings. |
| `glow` | boolean | Yes | `true` to enable soft card outline glow (as in `afterglow`); decoration only, never sole state cue. |
| `radius` | number | Yes | Finite number in `[0, 24]` logical pixels (panel/card corner radius). |
| `radiusSmall` | number | Yes | Finite number in `[0, radius]` logical pixels (small control corner radius). |
| `colours` | object | Yes | Must contain **all 39** named tokens below and **no unknown tokens**. |

Unknown top-level behavior fields are rejected so themes cannot carry undocumented logic or executable data.

### 3.2 All 39 Required Colour Tokens & RGB/RGBA Rules

Every `.mrtheme.json` file must define the exact 39 tokens below inside `colours`:

| Group | Tokens (Count) |
| --- | --- |
| Surfaces (3) | `canvas`, `panel`, `raised` |
| Controls (3) | `control`, `controlHover`, `controlDown` |
| Lines (3) | `hairline`, `line`, `lineStrong` |
| Text (3) | `text`, `textDim`, `textFaint` |
| Signal (4) | `accent`, `accentSoft`, `onAccent`, `playhead` |
| Status (6) | `record`, `success`, `warning`, `danger`, `mute`, `solo` |
| Grids (5) | `gridBar`, `gridBeat`, `gridStep`, `blackKeyRow`, `whiteKeyRow` |
| Meters (4) | `meterLow`, `meterMid`, `meterHigh`, `meterTrack` |
| Content (1) | `onContent` |
| Bands (7) | `band1`, `band2`, `band3`, `band4`, `band5`, `band6`, `band7` |

**Colour syntax and byte-order conversion:**

- All 39 tokens accept case-insensitive 6-digit RGB hex (`#RRGGBB`) and normalize to uppercase `#RRGGBB` on export.
- **Only `accentSoft`** permits 8-digit **alpha-last RGBA** hex (`#RRGGBBAA`), preserving transparency.
- All other 38 tokens in v1 must be opaque (`#RRGGBB`, alpha `FF`); supplying translucent alpha on any token other than `accentSoft` is rejected.
- Internal JUCE `juce::Colour` / `ms::model::palette::Argb` stores **alpha-first ARGB** (`0xAARRGGBB`). The codec converts explicitly between file RGBA and internal ARGB:
  - File `#62E2C333` (`R=62, G=E2, B=C3, A=33`) `<->` internal `0x3362E2C3` (`A=33, R=62, G=E2, B=C3`).
  - File `#62E2C3` (`R=62, G=E2, B=C3`, opaque) `<->` internal `0xFF62E2C3`.
- **Make Your Own shorthand stays separate:** The **Make Your Own** editor input accepts two hex codes (`canvas accent`) or five hex codes (`canvas panel control text accent`), including 3-digit shorthand, and derives all 39 tokens via `model::palette::derive`. Saved `.mrtheme.json` files always store the full 39 explicit tokens, never shorthand.

### 3.3 Safety Limits & Rejection Rules

All limits are enforced before expensive parsing, allocation, or disk writes:

| Limit / Rule | Value |
| --- | --- |
| Single `.mrtheme.json` max size | `128 KiB` (`131,072` bytes) |
| Pack `.mrthemes.json` max size | `8 MiB` (`8,388,608` bytes) |
| Max themes per pack | `100` |
| Max JSON nesting depth | `12` |
| Rejected syntax & content | Invalid UTF-8, duplicate JSON object keys, trailing content after root value, NaN/Inf or non-finite numbers, missing or unknown colour tokens, translucent non-`accentSoft` tokens, control characters in strings, path traversal (`..`, slashes, reserved device names) or symlinks escaping the managed root, unsupported `schemaVersion`. |

Any failure reports the exact file name and failing field path and performs **zero writes** to disk or preferences.

### 3.4 Complete Example (`Midnight-Mint.mrtheme.json`)

This user theme example (derived from High Contrast) is checked in at `resources/themes/examples/Midnight-Mint.mrtheme.json` and validated by both `ThemeCodecTests` and `tools/design/contrast.mjs`:

```json
{
  "format": "mr-music-studio.theme",
  "schemaVersion": 1,
  "id": "user.4ec5e2da-9321-4f4f-8279-376dbfb7635d",
  "revision": 1,
  "name": "Midnight Mint",
  "description": "High Contrast with a mint signal and cool playhead",
  "dark": true,
  "editorialHeadings": false,
  "glow": false,
  "radius": 8,
  "radiusSmall": 5,
  "colours": {
    "canvas": "#000000",
    "panel": "#0A0A0A",
    "raised": "#131313",
    "control": "#1B1B1B",
    "controlHover": "#2A2A2A",
    "controlDown": "#383838",
    "hairline": "#3A3A3A",
    "line": "#555555",
    "lineStrong": "#8A8A8A",
    "text": "#FFFFFF",
    "textDim": "#D6D6D6",
    "textFaint": "#A8A8A8",
    "accent": "#62E2C3",
    "accentSoft": "#62E2C333",
    "onAccent": "#000000",
    "playhead": "#B7F6E6",
    "record": "#FF4D5E",
    "success": "#3DDC97",
    "warning": "#F5B440",
    "danger": "#FF5A5F",
    "mute": "#F5B440",
    "solo": "#4FC3F7",
    "gridBar": "#3A3A3A",
    "gridBeat": "#262626",
    "gridStep": "#181818",
    "blackKeyRow": "#000000",
    "whiteKeyRow": "#131313",
    "meterLow": "#3DDC97",
    "meterMid": "#E4D54A",
    "meterHigh": "#FF5A5F",
    "meterTrack": "#000000",
    "onContent": "#101216",
    "band1": "#7D6BFF",
    "band2": "#A98BFF",
    "band3": "#4F9DFF",
    "band4": "#36CBE6",
    "band5": "#4FD9A0",
    "band6": "#F2C14E",
    "band7": "#FF8A9E"
  }
}
```

---

## 4. Theme Pack Format (`.mrthemes.json`) & Import Review

To export or share multiple Looks together, use a `.mrthemes.json` pack:

```json
{
  "format": "mr-music-studio.theme-pack",
  "schemaVersion": 1,
  "themes": [
    { "...complete single-look object..." }
  ]
}
```

- Up to `100` complete single-look objects, total file size `<= 8 MiB`.
- Duplicate `id` values within the same pack are rejected.
- A pack never contains ZIP archives, embedded binaries, or external file paths.
- **Import review & conflict rules:**
  - Every entry is shown with name, creator, preview swatch, ID, differences, validation status, and chosen action before any write.
  - Matching uses immutable `id` and canonical content (independent of whitespace or JSON key order). Identical entries are skipped automatically.
  - If an incoming `user.` ID matches an existing user theme with different content, the default action is **Keep Both** (allocating a fresh `user.` UUID). **Skip** or **Replace** require reviewing the diff and confirming explicitly. A higher `revision` or matching display name never authorizes silent replacement.
  - Failed packs perform **zero writes** by default; if some entries are valid, the user may explicitly confirm importing only the valid subset as a separate staged transaction.
  - Importing never activates a theme until the user explicitly clicks **Apply**.

---

## 5. Legacy Built-In Reference Adapter

Earlier design exports used root format `"Mr Music Studio built-in Looks reference"` with a `looks` array (10 palettes, 390 colours, omitting `glow`).

- The importer recognizes that exact root shape and reads its complete `colours`, `name`, `description`, and style fields directly. It never regenerates colours from `makeYourOwn` and never follows external URLs.
- Because the legacy export omits `glow`, the adapter restores `glow` from the matching registered factory Look (`glow: true` for `afterglow`, `false` for the other nine).
- Each entry is compared against the registered factory Looks. Identical built-ins are skipped by default; users can choose **Import as Copy** to create an editable user Look with a fresh `user.` UUID.
- Built-ins are never overwritten. Unrecognized JSON shapes are rejected with actionable guidance.

---

## 6. Optional Follow Snapshot Exchange (`current-look.json`)

Future standalone, VST3, and AU plug-in products stay **Independent** by default. Users who want an external product to follow the DAW's active Look can opt in via **Publish confirmed Look** in **Setup -> Appearance -> Theme Manager**.

- **Target location:** A user-approved exchange folder strictly outside scanned `Themes/` folders, writing `<exchange-folder>/current-look.json`.
- **Envelope schema:**

```json
{
  "format": "mr-music-studio.current-look",
  "schemaVersion": 1,
  "generation": 1,
  "theme": { "...complete validated v1 mr-music-studio.theme object..." }
}
```

- `generation` is a strictly monotonic positive integer incremented on each confirmed publication.
- When the confirmed DAW Look is a built-in factory Look, the published `theme.id` uses a consistent `user.` copy ID while keeping the DAW's registered factory ID unchanged.
- **Strict privacy & safety guarantees:**
  - Disabled by default (produces no file when off).
  - Written atomically (temp file + reread verify + atomic rename) **only** after a confirmed **Apply** or a confirmed save of the active Look.
  - **Never** publishes previews, unsaved drafts, failed saves, local file paths, project names, credentials, or audio settings.
  - **Stop Publishing** stops future updates cleanly; publication errors (such as a read-only folder) leave the DAW selection and any previous valid snapshot intact.
  - `current-look.json` is never scanned as a selectable catalog entry inside Mr Music Studio.
  - External clients read it on the UI/editor thread only, never write back, never require a running DAW, and fall back gracefully to their last valid local appearance or Independent / Import Theme if the snapshot is missing or unreadable.

---

## 7. Storage Layout, Settings Resolution & Upgrades

### 7.1 Folder Layout

Mr Music Studio resolves its settings file at runtime through `setup::appSettingsOptions().getDefaultFile()`. The managed **Themes** folder sits directly beside `app.settings`:

| Platform | Default Themes Folder |
| --- | --- |
| Windows | `%APPDATA%\Music Studio\Themes\` |
| macOS | `~/Library/Application Support/Music Studio/Themes/` |
| Linux / other desktop | Sibling `Themes/` folder next to `app.settings` (use **Open Themes Folder**) |

Inside `Themes/`:

```text
Themes/
  User/
    <id>.mrtheme.json      Authoritative editable user themes (app-generated filenames)
  index.json               Local cache: origin, favorites, migration markers, fingerprints
  Backups/                 Unscanned last-known-good snapshots for Restore Previous Version
  Trash/                   Unscanned soft-deleted user themes for Undo Remove
  Staging/                 Unscanned temporary staging files for atomic writes & pack commits
```

- User edits are **never** written into the application bundle or install directory.
- `Themes/User/*.mrtheme.json` files are authoritative; if `Themes/index.json` is missing or corrupt, the manager rebuilds it from valid user files without losing palettes.
- Canonical path validation ensures the manager never reads or writes through symlinks or paths escaping the managed root.

### 7.2 Single Selection Source & Locating the Active File When `app.settings` Has No Theme Entry

The confirmed active Look ID is stored in `app.settings` under the existing key `look`. There is no second competing selection file.

**How to locate the active theme when `app.settings` has no `look` entry:**

1. If `app.settings` does not exist yet or contains no `look` key, Mr Music Studio uses its compiled default Look (`studio-night`) without synthesizing a custom file. Because `studio-night` is a built-in factory Look compiled into the binary, there is no external JSON file on disk for it.
2. Open **Setup -> Appearance -> Theme Manager** and inspect the active Look diagnostics readout (or click **Open Themes Folder** / **Reveal File**):
   - It shows the exact runtime-resolved `app.settings` path, the active Look ID, its origin (**Built-in** vs **User** file path under `Themes/User/<id>.mrtheme.json`), persistence status, and any last safe error.
   - For any user Look, **Reveal File** highlights the exact `<id>.mrtheme.json` file in Explorer / Finder. For a built-in Look, click **Duplicate** or **Export Selected** to produce an editable JSON file.

### 7.3 Legacy `customLook` Upgrade & Migration

Upgrading from an older build preserves every factory Look selection (`look`) and any legacy `customLook` setting:

1. Existing `look` selections matching any factory ID survive unchanged.
2. If `customLook` is present, line 1 is read as the display name and line 2 is parsed by `model::palette::parsePalette` + `model::palette::derive` (preserving native style defaults and exact derived colours).
3. The manager writes one external theme under `Themes/User/<migration-id>.mrtheme.json` using a deterministic migration ID and source fingerprint recorded in `Themes/index.json`.
4. The migrated file is reopened and verified **before** remapping an active `look=custom` selection to the new ID. If `look` was not `"custom"`, the migrated theme is added to **My Looks** without changing the active Look.
5. The legacy `customLook` key is kept in `app.settings` for safe rollback, and migration is marked complete so repeated launches never duplicate the theme and never resurrect it if the user later deletes it.
6. If `customLook` is corrupt or unparseable, it is left untouched and flagged with a **Repair** action; factory Looks remain fully usable.
7. Uninstall and reinstall preserve the user's `Themes/` folder and backups. On downgrade, newer unsupported `schemaVersion` files are left untouched on disk and flagged safely while a valid factory Look runs.

---

## 8. Workflows: Preview, Save vs Apply, Validation, Repair & Recovery

### 8.1 Making a Copy & Editing

- Click **Duplicate** on any Look (or **Edit** on a built-in Look) to create an independent editable draft with a fresh `user.` UUID. The built-in original is never modified.
- **Make Your Own** derives a full contrast-checked 39-token palette from two or five hex codes and previews any automatically adjusted tokens before saving.
- **Advanced** groups all 39 tokens (Surfaces, Controls, Lines, Text, Signal, Status, Grids, Meters, Content, Bands), `radius`, `radiusSmall`, `dark`, `editorialHeadings`, and `glow` with local undo/redo, per-field reset, original-vs-edited comparison, and a dirty marker.
- Switching Setup pages, closing Setup, or switching Looks with unsaved edits prompts **Save**, **Discard**, or **Cancel** (Cancel keeps the draft and focus).

### 8.2 Preview vs Save vs Apply

| Action | Effect on Open UI | Writes `.mrtheme.json`? | Writes `app.settings` (`look`)? |
| --- | --- | --- | --- |
| **Local sample strip** | Updates the sample strip inside Theme Manager only (including invalid drafts while fixing contrast) | No | No |
| **Live Preview** | Temporarily applies a validated snapshot across the full app (mixer, timeline, transport, open plug-ins) with a **15-second Keep/Revert countdown**, `Escape` cancel, and accessible neutral recovery bar; reverts on timeout, close, or restart | No | **Never** |
| **Save** | Stores a validated user theme file without switching away from an unrelated active Look | Yes (atomic) | No |
| **Save & Apply** | Stores edits to the active Look and commits it live so disk and UI stay consistent | Yes (atomic) | Yes |
| **Save As** | Generates a fresh `user.` UUID and writes a new file | Yes (atomic) | Optional |
| **Apply** | Commits a validated Look immediately across all windows and records previous Look for **Undo Apply** | No | Yes |

### 8.3 Contrast Validation & Explicit Repair

Before a theme can be applied globally or saved as valid, the validator runs:

1. All **17 required pairs** from `model::palette::checkAll` (matching `tools/design/contrast.mjs`):
   - `text` on `canvas`, `panel`, `control`, `controlHover`, `controlDown` (`>= 4.5:1`)
   - `textDim` on `panel`, `control` (`>= 4.5:1`)
   - `textFaint` on `panel` (`>= 3.0:1`)
   - `onAccent` on `accent` (`>= 4.5:1`)
   - `accent` on `panel` (`>= 3.0:1`)
   - `band1..band7` on `panel` (`>= 3.0:1`)
2. Independent **`onContent` contrast** against all **7 chord-degree colours** (`>= 4.5:1`).
3. Alpha compositing over the actual target background colour.
4. `lineStrong` on `panel` (`>= 1.5:1`) is reported as a separate **advisory** distinct from mandatory failures.

When validation fails:

- Full palettes are **never** silently recoloured.
- The UI lists every failing pair, measured ratio, and required threshold, and blocks global application while keeping the clean confirmed Look active.
- Click **Repair Preview** to inspect proposed minimal adjustments on a copy; colours are rewritten only after explicit user approval.

### 8.4 Sharing Offline

- **Export Selected** writes one portable `.mrtheme.json`.
- **Export Collection** writes multiple selected Looks into one `.mrthemes.json` pack.
- **Share** opens an export preview showing the exact sanitized JSON leaving the machine, followed by **Save As** and **Reveal File** (and OS share sheet only on explicit user action where supported).
- Exported files contain zero local paths, credentials, machine IDs, project names, or settings. Another musician can import them completely offline via file picker, drag-and-drop, or a USB drive -- no cloud account or network connection is ever required.

### 8.5 External Edits, Live Reload & Restoring After Bad Edits

- **Live reload:** Theme Manager watches `Themes/User/` off the audio thread (with polling fallback and manual **Rescan**), debouncing bursts (~350 ms), retrying incomplete writes, and ignoring temporary files and self-writes.
  - Editing an inactive file updates its card.
  - A valid external edit to the active file triggers a reversible preview (or offers **Compare / Reload / Save As** if you have unsaved local edits). Rejecting it keeps the confirmed snapshot and suppresses repeated prompts for that file hash.
- **Restoring after a bad edit or corrupt file:**
  1. Every save writes a same-directory temp file, rereads and validates it, saves a backup copy in `Themes/Backups/`, and replaces atomically.
  2. Use **Restore Previous Version** on any user theme to roll back to its last-known-good backup.
  3. If an active theme file is broken or deleted outside the app, startup loads its last confirmed valid snapshot (or falls back temporarily to `studio-night` while preserving your preferred `look` ID) and offers **Repair**, **Locate**, or **Reset Appearance** (**Start with Factory Look**).
  4. Removing a theme asks for confirmation by name, persists a safe replacement Look first if the deleted theme was active (cancelling deletion if replacement persistence fails), and moves the file to `Themes/Trash/` with **Undo Remove**.
  5. Read-only folders or disk-full errors report clearly what remained temporary, keep factory Looks and existing valid settings intact, and never touch songs, automation, plug-in state, or audio settings.
