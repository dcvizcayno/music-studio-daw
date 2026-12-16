# Mr. Vocal Studio Desktop Edition - Licensing and Compliance Inventory

- Version: `1.0.0`
- Repository: `https://github.com/dcvizcayno/music-studio-daw`
- Primary Repository License: **GNU Affero General Public License, version 3 only (`AGPL-3.0-only`)**

This document audits the license terms, third-party components, and distribution obligations for **Mr. Vocal Studio Desktop Edition** (Windows Standalone, Windows VST3, macOS Standalone, macOS VST3, and macOS AUv2). It complements `LICENSE` and `THIRD_PARTY_NOTICES.md`.

---

## 1. Repository and Product License

- **License:** GNU Affero General Public License v3.0 only (`AGPL-3.0-only`), Copyright (C) 2026 Daniel Vizcayno.
- **Full Text:** `LICENSE` in the repository root (distributed as `LICENSE.txt` alongside installed binaries).
- **Scope:** All first-party code in `ms_dsp`, the Mr. Vocal Studio Desktop targets, UI views, presets, manifests, and packaging scripts in this repository is licensed under `AGPL-3.0-only`.
- **Important:** Because Mr. Vocal Studio Desktop Edition is compiled against JUCE 8.0.15 under AGPLv3 and (on Windows) Steinberg ASIO SDK 2.3.4 under GPLv3, every distributed binary of Mr. Vocal Studio Desktop Edition is governed by `AGPL-3.0-only` (with GPLv3 Section 13 compatibility for ASIO on Windows).

---

## 2. Third-Party Component Inventory

### 2.1 Compiled Into Mr. Vocal Studio Desktop Binaries

| Component | Version | Copyright Holder | License Used Here | Applicable Outputs | License Text Shipped |
| --- | --- | --- | --- | --- | --- |
| **JUCE Framework Modules** | `8.0.15` | Raw Material Software Limited | **AGPLv3** (dual-licensed AGPLv3 / JUCE 8 commercial EULA; used strictly under **AGPLv3**) | All 5 outputs (Win/macOS Standalone, VST3, AUv2) | `JUCE-LICENSE.md` |
| **Libraries Bundled Inside JUCE** (FLAC, Ogg Vorbis, pnglib, zlib, HarfBuzz, SheenBidi, jpeglib, etc., as enabled by linked JUCE modules) | As shipped with JUCE `8.0.15` | Respective authors listed in `JUCE-LICENSE.md` | Permissive (BSD, MIT, ISC, IJG, zlib, Apache 2.0, public domain per library) | All 5 outputs (per linked module) | `JUCE-LICENSE.md` |
| **Steinberg VST3 SDK** (bundled inside JUCE) | `3.8.x` (as shipped with JUCE `8.0.15`) | Steinberg Media Technologies GmbH | **MIT** (from VST3 SDK 3.8+) | Windows VST3, macOS VST3 | `VST3-SDK-LICENSE.txt` |
| **Steinberg ASIO SDK Headers** | `2.3.4` (`2025-10-15`) | Steinberg Media Technologies GmbH | **GPLv3** (dual-licensed GPLv3 / Steinberg proprietary; combined with AGPLv3 under Section 13 of both licenses) | Windows Standalone only (optional ASIO driver support) | `ASIO-SDK-LICENSE.txt` (Windows builds) |
| **Inter Typeface** | `4.1` | The Inter Project Authors | **SIL Open Font License 1.1 (`OFL-1.1`)** | All 5 outputs | `Inter-OFL.txt` |
| **JetBrains Mono Typeface** | `2.304` | The JetBrains Mono Project Authors | **SIL Open Font License 1.1 (`OFL-1.1`)** | All 5 outputs | `JetBrainsMono-OFL.txt` |
| **Instrument Serif Typeface** | `2022 release` | The Instrument Serif Project Authors | **SIL Open Font License 1.1 (`OFL-1.1`)** | All 5 outputs | `InstrumentSerif-OFL.txt` |

**Trademark Notice:** ASIO and VST are trademarks of Steinberg Media Technologies GmbH. Audio Unit and macOS are trademarks of Apple Inc. Windows is a trademark of Microsoft Corporation.

### 2.2 Installer / Packaging Components

| Component | Version | Copyright Holder | License | Applicable Outputs |
| --- | --- | --- | --- | --- |
| **Inno Setup** (setup and uninstall stubs) | `6` | Jordan Russell and Martijn Laan | **Inno Setup License** (`https://jrsoftware.org/files/is/license.txt`) | Windows `.exe` Installer only |
| **macOS `pkgbuild` / `productbuild`** | Apple Xcode / Command Line Tools | Apple Inc. | System packaging tool (no third-party runtime linked into product) | macOS `.pkg` Installer only |

### 2.3 Build and Test Only (Not Shipped in Binaries)

| Component | Version | Copyright Holder | License | Purpose |
| --- | --- | --- | --- | --- |
| **Catch2** | `3.8.1` | Catch2 Contributors | **Boost Software License 1.0 (`BSL-1.0`)** | C++ unit and DSP test suites only (never linked into shipped app or plug-in binaries) |

### 2.4 DAW-Only Components Excluded From Desktop Edition

Because Mr. Vocal Studio Desktop Edition is target-isolated from `ms_juce` (the full Mr Music Studio DAW), it does **not** link or ship DAW-only components such as `GeneralUser GS SoundFont`, `TinySoundFont`, `Bravura` music notation font, `CLAP` hosting headers, `libcurl` co-producer transport, `AppImage` runtime, `FFmpeg`, or `LAME`.

---

## 3. Distribution Obligations (`AGPL-3.0-only` + Component Notices)

Whenever you distribute or convey any Mr. Vocal Studio Desktop Edition binary or installer (Windows `.exe`, macOS `.pkg`, or standalone `.app`/`.vst3`/`.component` bundles), you MUST satisfy all of the following:

1. **Corresponding Source Code:** Provide access to the complete corresponding source code for the exact build being distributed, including all CMake files, DSP/UI sources, manifests, presets, and installer/packaging scripts (`https://github.com/dcvizcayno/music-studio-daw`, pinned to the exact commit reported by `--version` and **Help > About**).
2. **Shipped License Texts:** Include verbatim copies of:
   - `LICENSE.txt` (full GNU AGPL-3.0 text),
   - `THIRD_PARTY_NOTICES.md` (or desktop-specific notice summary),
   - `Licences/JUCE-LICENSE.md`,
   - `Licences/VST3-SDK-LICENSE.txt` (with VST3 builds),
   - `Licences/ASIO-SDK-LICENSE.txt` (with Windows ASIO-enabled builds),
   - `Licences/Inter-OFL.txt`, `Licences/JetBrainsMono-OFL.txt`, `Licences/InstrumentSerif-OFL.txt`.
   On Windows, place these in the installation directory / `Licences\` folder. On macOS, bundle them inside `Contents/Resources/Licences/` of the `.app` (and alongside plug-in resources / installer documentation).
3. **Appropriate Legal Notices in UI:** Keep a prominently visible **Help > About** (or Info) dialog displaying:
   - Copyright notice,
   - No-warranty statement,
   - Notice that recipients may convey the work under GNU AGPL-3.0-only,
   - How to view the license and obtain the exact corresponding source commit.
4. **Font OFL-1.1 Compliance:** Preserve copyright notices and OFL-1.1 texts for Inter, JetBrains Mono, and Instrument Serif; do not sell the fonts by themselves; do not use Reserved Font Names for modified font derivatives.
5. **No Additional Restrictions:** Do not apply DRM, hardware dongles, license-server lockouts, or contractual terms that restrict rights granted by `AGPL-3.0-only`.

---

## 4. Commercial / Proprietary Relicensing Notice

**Commercial or proprietary relicensing CANNOT be done silently or by merely toggling a build flag.**

Shipping a closed-source or proprietary commercial edition of Mr. Vocal Studio Desktop Edition requires **explicit, separate rights clearance** before any distribution:

1. **JUCE Commercial License:** A valid paid JUCE 8 commercial license (Starter, Indie, or Pro, per Raw Material Software Limited revenue thresholds and EULA terms) covering all developers and the distributed product.
2. **Steinberg ASIO SDK Proprietary Agreement (Windows):** If not distributing under GPLv3/AGPLv3, a signed Steinberg ASIO SDK proprietary license agreement is required (or ASIO support must be omitted in favor of WASAPI-only builds).
3. **Steinberg VST3 Trademark / SDK Compliance:** Follow Steinberg's VST3 SDK MIT license and VST trademark usage guidelines.
4. **First-Party & Contributor Copyright Clearance:** Written permission or a Contributor License Agreement (CLA) from every copyright holder of first-party code included in the relicensed build.

Until all four steps are formally completed and documented, **every build of Mr. Vocal Studio Desktop Edition remains strictly `AGPL-3.0-only`**.
