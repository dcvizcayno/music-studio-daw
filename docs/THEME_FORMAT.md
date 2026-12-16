# Mr Music Studio Theme Format & Theme Manager Reference

This specification is the user and developer reference for the external JSON Theme Manager (`Setup -> Appearance -> Theme Manager`, `ADR-0195`, gap closure `ADR-0196`). It covers the portable `.mrtheme.json` and `.mrthemes.json` contracts, the interactive Import Review workflow, the legacy 10-Look / 390-colour reference adapter, the optional `current-look.json` exchange snapshot, storage and upgrade rules, multi-file crash-recovery journaling, inline dirty-draft external-edit conflict resolution, validation and repair, offline sharing, live reload, recovery, and clean-profile `TM-11` verification.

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

## 4. Theme Pack Format (`.mrthemes.json`) & Interactive Import Review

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

### 4.1 Interactive Import Review Dialog

Importing a single `.mrtheme.json`, a `.mrthemes.json` pack, or a legacy reference JSON opens the interactive, token-styled **Import Review** modal dialog (with a scrollable viewport for packs up to `100` entries) before any write touches `Themes/User/`:

- **Source header:** Displays the source filename and detected input format (**Single Look**, **Theme Pack**, or **Legacy Reference**).
- **Per-entry review rows:** Every entry displays:
  1. **4-colour preview swatch:** Live thumbnail of `canvas`, `panel`, `accent`, and `text`.
  2. **Identity & metadata:** Display name, creator (plain text, shown as supplied without implying verification), and stable `id`.
  3. **Status badge:** One of `New`, `Identical`, `Conflict`, `Factory Match`, or `Invalid`.
  4. **Diff / validation details:** Exact diff summary against the existing local Look (changed tokens, style flags, radii, and metadata) or field-level validation / contrast error list.
  5. **Per-entry action selector:**
     - **New valid entry (`New`):** Defaults to `Import`; user may switch to `Skip`.
     - **Existing user ID with changed content (`Conflict`):** Defaults to `Keep Both (new ID)` (allocating a fresh `user.<uuid>`). Users may choose `Skip` or `Replace (overwrite)`. Choosing `Replace (overwrite)` requires ticking an explicit overwrite confirmation checkbox after inspecting the diff. A higher `revision` or matching display name never authorizes silent replacement.
     - **Identical entry (`Identical` / `Factory Match`):** Matching uses immutable `id` and canonical content (independent of whitespace or JSON key order). Identical entries default to `Skip`. For factory matches (such as legacy reference entries), users may explicitly select `Import as Copy` (allocating a fresh `user.<uuid>`).
     - **Invalid entry (`Invalid`):** Locked to `Skip` with its exact failing field paths and reasons displayed.
- **Confirming commit:** The primary action button (`Import N Look(s)`) commits only the user-approved actions through the staged recovery-journal transaction (Section 7.4). Importing never activates a theme until the user explicitly clicks **Apply**.

### 4.2 Failed-Pack Safe-by-Default & Valid-Subset Opt-In

When a `.mrthemes.json` pack contains **any** invalid entry (schema error, malformed colour, or contrast failure):

1. **Safe by default (zero writes):** Every entry in the pack -- including valid entries -- defaults to `Skip`, and the confirm button starts disabled so a partially broken pack performs **zero writes** unless the user explicitly intervenes.
2. **Explicit valid-subset opt-in:** The dialog displays an explicit failure banner naming the invalid entry count alongside a **Select Valid Subset** button.
3. **Separate confirmed transaction:** Clicking **Select Valid Subset** (or manually selecting individual valid entries) opts in to importing only the valid entries as an explicit staged transaction while leaving every invalid entry locked on `Skip`.

---

## 5. Legacy Built-In Reference Adapter (10 Looks / 390 Colours)

Earlier design exports used root format `"Mr Music Studio built-in Looks reference"` with a `looks` array covering the **10 original built-in Looks** (`studio-night`, `paper-atelier`, `moss-signal`, `gallery`, `afterglow`, `dusk-rose`, `sea-glass`, `ember`, `linen`, `high-contrast` -- `10 x 39 = 390` exact colour tokens, omitting `glow`).

- The importer recognizes that exact root shape and reads every Look's complete 39-token `colours`, `name`, `description` / `mood`, `dark`, `editorialHeadings`, `radius`, and `radiusSmall` fields directly. It never regenerates colours from `makeYourOwn` and never follows external URLs.
- Because the legacy export omits `glow`, the adapter restores `glow` from the matching registered factory Look (`glow: true` for `afterglow`, `false` for the other nine).
- All 10 entries are presented inside the interactive **Import Review** dialog and compared against the registered factory Looks:
  - Unmodified entries matching a compiled factory Look show `Factory Match` and default to `Skip`.
  - Users can explicitly switch any entry to **Import as Copy** (`keepBothNewId`) to create an editable user Look with a fresh `user.<uuid>` ID.
- Built-in factory Looks are never overwritten. Unrecognized JSON shapes are rejected with field-level actionable guidance.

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
    import-journal.json    Transient multi-file import crash-recovery journal (removed on clean commit)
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

### 7.4 Multi-File Import Crash-Recovery Journal (`Themes/Staging/import-journal.json`)

Multi-file pack and batch imports use an on-disk crash-recovery journal so an unexpected crash, power loss, or forced termination mid-commit can never leave `Themes/User/` in a half-imported or corrupted state:

1. **Stage & verify:** Every approved entry is validated, serialized, written to a staged temporary file inside `Themes/Staging/`, and reread-verified before any file in `Themes/User/` is touched.
2. **Backup replaced targets:** For any entry explicitly confirmed as `Replace`, the existing file in `Themes/User/` is copied to a backup path inside `Themes/Backups/` prior to commit.
3. **Write `Themes/Staging/import-journal.json`:** Before moving staged files into `Themes/User/`, Theme Manager atomically writes `Themes/Staging/import-journal.json` recording every planned operation (target path in `Themes/User/`, staged source path, backup path if replacing an existing Look, and whether the target is newly created).
4. **Commit & remove journal:** Staged files are moved into `Themes/User/`, `Themes/index.json` is updated, and `Themes/Staging/import-journal.json` (plus staged temporary files) is deleted once all entries succeed.
5. **Automatic startup replay (`recoverInterruptedImportJournal`):** On startup (`ThemeManager::initialize()`), if `Themes/Staging/import-journal.json` is still present from an interrupted import:
   - Every replaced user Look is restored verbatim from its recorded backup file.
   - Any partially committed new file created during the interrupted batch is removed from `Themes/User/`.
   - Staged temporary files and `import-journal.json` are removed cleanly.
   - A safe, non-destructive recovery notice is surfaced in diagnostics while `Themes/User/` is rescanned cleanly with zero corrupt entries.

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

### 8.5 External Edits, Dirty-Draft Conflict Resolution, Live Reload & Recovery

- **Live reload:** Theme Manager watches `Themes/User/` off the audio thread (with content-aware file stamps combining mtime, size, and FNV-1a hash, polling fallback, and manual **Rescan**), debouncing bursts (~350 ms), retrying incomplete writes, and ignoring temporary files and self-writes.
  - Editing an inactive file refreshes its card in the catalog without disrupting the active Look.
  - A valid external edit to the active file (when no unsaved local draft is open for that Look) triggers a reversible preview. Rejecting the preview keeps the confirmed snapshot and suppresses repeated prompts for that exact file hash.
- **Inline Dirty-Draft External-Edit Conflict Bar:** If an external editor modifies the active user Look on disk while you have unsaved local edits open for that same Look ID in **Setup -> Appearance -> Theme Manager**, Theme Manager preserves both versions (never silently overwriting either) and displays an accessible inline conflict bar with four explicit actions:
  - **Compare:** Opens a structured diff summary listing every changed colour token, style flag (`dark`, `editorialHeadings`, `glow`), corner radius (`radius`, `radiusSmall`), and metadata field (`name`, `description`, `creator`, `tags`) between your unsaved local draft and the external disk version.
  - **Reload External:** Loads the external disk version into the draft editor (recording a local draft undo entry first so your prior unsaved edits can still be recovered via draft Undo) and clears the conflict bar.
  - **Save Local As New:** Saves your unsaved local draft as a separate user theme under a fresh `user.<uuid>` ID, keeping both the external disk file and your local edits intact.
  - **Keep Local:** Dismisses the conflict bar, retains your unsaved local edits in the editor, and suppresses repeat prompts for that exact external file hash (a later external edit with a different hash will notify again).
- **Restoring after a bad edit or corrupt file:**
  1. Every save writes a same-directory temp file, rereads and validates it, saves a backup copy in `Themes/Backups/`, and replaces atomically.
  2. Use **Restore Previous Version** on any user theme to roll back to its last-known-good backup.
  3. Interrupted multi-file imports roll back automatically on the next startup via `Themes/Staging/import-journal.json` (Section 7.4).
  4. If an active theme file is broken or deleted outside the app, startup loads its last confirmed valid snapshot (or falls back temporarily to `studio-night` while preserving your preferred `look` ID) and offers **Repair**, **Locate**, or **Reset Appearance** (**Start with Factory Look**).
  5. Removing a theme asks for confirmation by name, persists a safe replacement Look first if the deleted theme was active (cancelling deletion if replacement persistence fails), and moves the file to `Themes/Trash/` with **Undo Remove**.
  6. Read-only folders or disk-full errors report clearly what remained temporary, keep factory Looks and existing valid settings intact, and never touch songs, automation, plug-in state, or audio settings.

---

## 9. Clean-Profile Verification Workflow (`TM-11`)

To verify end-to-end runtime theming on a clean profile without touching your personal settings, source repository, or compiler, run the built application binary with the non-intrusive `--verify-theme-manager` CLI hook:

```powershell
# Windows example (uses an isolated temporary directory; zero %APPDATA% writes)
"Music Studio.exe" --verify-theme-manager "<temp_root_dir>"
```

```bash
# macOS / Linux example
"./Music Studio" --verify-theme-manager "<temp_root_dir>"
```

The command executes strictly inside `<temp_root_dir>` and verifies the complete `TM-11` external-reload, cross-profile exchange, and upgrade-survival lifecycle:

1. **Profile A clean start:** Initializes an isolated Profile A with all 14 read-only built-in factory Looks and `studio-night` active (zero pre-existing `app.settings` or user themes).
2. **External file drop & live reload without restart:** Drops a valid `.mrtheme.json` file externally into Profile A's `Themes/User/` directory and triggers live directory reload without restarting or rebuilding the application, confirming immediate catalog discovery and activation.
3. **Offline portable export:** Exports a sanitized portable `.mrtheme.json` copy from Profile A (verifying zero local file paths or private metadata).
4. **Profile B clean start & import:** Initializes an isolated Profile B, runs import review + staged commit on the portable `.mrtheme.json`, and confirms Profile B discovers and activates the imported Look cleanly.
5. **Simulated upgrade survival:** Re-initializes fresh `ThemeManager` instances over both Profile A and Profile B directories (simulating an app upgrade or relaunch), confirming both profiles preserve their user Looks, active selections, and all 14 factory Looks verbatim, and exits with code `0`.
