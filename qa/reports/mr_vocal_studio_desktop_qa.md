# Mr. Vocal Studio Desktop Edition (Standalone + VST3/AUv2) - Independent QA Report

- **Product:** Mr. Vocal Studio Desktop Edition (`Mr. Vocal Studio.exe`, `Mr. Vocal Studio.vst3`, `Mr. Vocal Studio.component` on macOS, `ADR-0195`)
- **Branch & Commit:** `feat/mr-vocal-studio-desktop` (HEAD `1ecc4e3`, `42` added/modified files in worktree `ms-mvs-desktop` uncommitted at time of QA)
- **Role & Method:** Independent READ-ONLY QA. Zero edits to `src/**`, `tests/**`, `packaging/**`, `tools/**`, `resources/**`, `docs/**`, `cmake/**`, `.github/**`, or `CMakeLists.txt`. Only this report (`qa/reports/mr_vocal_studio_desktop_qa.md`) was written inside the repository.
- **Binaries Under Test:**
  - Standalone: `build-desktop/src/vocal-studio/MrVocalStudioApp_artefacts/Release/Mr. Vocal Studio.exe` (`9,125,376` bytes, Release, linked `2026-12-17 02:21:48`)
  - VST3 Plug-in: `build-desktop/src/vocal-studio/MrVocalStudioPlugin_artefacts/Release/VST3/Mr. Vocal Studio.vst3/Contents/x86_64-win/Mr. Vocal Studio.vst3` (`8,918,016` bytes, Release, linked `2026-12-17 02:21:53`)

## VERDICT: PASS_WITH_CONDITIONS

| Metric | Result |
|---|---|
| Open Critical defects | `0` |
| Open High defects | `0` (`H-1` fixed and independently re-verified) |
| Open Medium defects | `0` (`M-1` fixed and independently re-verified) |
| Open Low advisories | `0` |
| Static & clean-room hygiene (`42` added/modified files) | **PASS** (`0` CRLF, `0` non-ASCII in new/added lines, `0` ref HTML, `0` `build-desktop/` tracked, `0` private paths, `0` competitor names, `0` secrets, `git diff --check` exit `0`) |
| Standalone CLI `--version` & `--self-test` | **PASS** (both exit `0`; DSP, `111` presets, `44` Soother presets, `48` params, codecs, headless editor verified) |
| VST3 `moduleinfo.json` identity | **PASS** (`Vendor = Danyel OZ`, `Name = Mr. Vocal Studio`, `Version = 1.0.0`, `SDKVersion = VST 3.8.0`, `Sub Categories = [Fx, Vocal]`) |
| Focused Desktop Suite (`mvs_desktop_tests.exe`) | **PASS** (`1,457` assertions in `13` test cases, exit `0`) |
| Full Desktop CTest (`ctest --test-dir build-desktop -j 4`) | **PASS** (**687 passed, 0 failed** / `687` total, `23.01 s`, exit `0`) |
| Node validation & test gates | **PASS** (`validate.mjs` PASS, `32/32` unit tests PASS, `contrast.mjs` `14/14` Looks + `7` chord degrees PASS, `generate_mvs_manifest.mjs --check` PASS, manifest JSON valid) |
| Packaging & workflow audit (re-verified post-fix) | **PASS** (`MrVocalStudio.iss` PASS, raw & stamped `distribution.xml` valid XML, `entitlements_*.plist` valid XML, `bash -n` PASS, `MVS_DESKTOP_VERSION` `1.0.0` extracted cleanly) |
| macOS Universal 2, `auval`, 7 PKG combos, Windows Inno Setup, `pluginval` | **PENDING (GitHub Actions CI run)** |
| Manual DAW host listening & code-signing/notarization secrets | **PENDING (before public release)** |

**Conditions:** (1) GitHub Actions CI verification (`.github/workflows/vocal-studio-desktop.yml`) covering macOS Universal 2 (`arm64` + `x86_64`, `minos 11.0`), `auval`, `pluginval` strictness 5 (Windows VST3 + macOS VST3/AU), all `7` macOS PKG component combinations, and Windows Inno Setup `iscc` + all `3` component combinations (**PENDING**). (2) Manual DAW host compatibility matrix, human ear auditioning, and Windows Authenticode / Apple Developer ID + notarization secrets (**PENDING before public release**). Neither condition indicates a local code, stability, or packaging defect.

---

## 1. Static & Clean-Room Hygiene Audit

Scope: all `42` modified/untracked files reported by `git status --porcelain --untracked-files=all` (`3` modified: `CMakeLists.txt`, `docs/DECISIONS.md`, `tests/CMakeLists.txt`; `39` untracked across `.github/workflows/`, `cmake/`, `docs/`, `packaging/vocal-studio/`, `resources/manifests/`, `src/vocal-studio/`, `tests/vocal-studio/`, `tools/packaging/`), re-verified after the `H-1` and `M-1` packaging/workflow fixes.

| Check | Result | Exact Measured Output |
|---|---|---|
| `git diff --check` | **PASS** | Exit `0` (`0` whitespace or conflict-marker issues) |
| Zero CRLF (`\r`, `0x0D`) across all `42` files | **PASS** | `CRLF_COUNT=0` across all `42` files (including post-fix `build_pkg.sh`, `vocal-studio-desktop.yml`, `MrVocalStudio.iss`, `distribution.xml`) |
| Zero non-ASCII bytes (`> 0x7E`) in all new files & added diff lines | **PASS** | `0` non-ASCII bytes in all `39` new files and `0` non-ASCII bytes in added diff lines of `CMakeLists.txt`, `docs/DECISIONS.md`, and `tests/CMakeLists.txt` (only pre-existing historical lines in `docs/DECISIONS.md` contain UTF-8 bytes) |
| Zero reference HTML studies (`Mr-Vocal-Studio-0*.html`) | **PASS** | `REF_HTML_COUNT=0` |
| Zero tracked `build-desktop/` files | **PASS** | `BUILD_DESKTOP_TRACKED_COUNT=0` |
| Zero private user paths (`C:\Users\`, `D:\Users\`, `E:\Projects\`) | **PASS** | `PRIVATE_PATH_COUNT=0` |
| Zero competitor vendor/product names | **PASS** | `0` genuine competitor hits across all `39` new files and all added diff lines of modified files |
| Zero hardcoded secrets or signing credentials | **PASS** | `SECRET_COUNT=0` (all signing/notarization values in `.github/workflows/vocal-studio-desktop.yml` and `build_pkg.sh` are environment/GitHub Secrets references only) |

---

## 2. Binary, CLI & VST3 Identity Verification

### Standalone CLI Receipts

| Check | Command | Exit | Exact Output |
|---|---|---|---|
| `--version` | `Mr. Vocal Studio.exe --version <temp>` | `0` | `product=Mr. Vocal Studio`, `publisher=Danyel OZ`, `version=1.0.0`, `buildNumber=0`, `buildAttempt=0`, `buildKind=Local`, `commit=1ecc4e3`, `timestamp=2026-12-16T18:21:46Z`, `installMode=StandaloneDesktop` |
| `--self-test` | `Mr. Vocal Studio.exe --self-test` | `0` | `SELF-TEST PASS: DSP, 111 presets, 44 Soother presets, 48 params, codecs, and headless editor verified.` |

### VST3 `moduleinfo.json` Verification

File: `build-desktop/src/vocal-studio/MrVocalStudioPlugin_artefacts/Release/VST3/Mr. Vocal Studio.vst3/Contents/Resources/moduleinfo.json`

| Field | Verified Value | Status |
|---|---|---|
| Top-level `Name` | `Mr. Vocal Studio` | **PASS** |
| Top-level `Version` | `1.0.0` | **PASS** |
| `Factory Info.Vendor` | `Danyel OZ` | **PASS** |
| `Factory Info.URL` | `https://github.com/dcvizcayno/music-studio-daw` | **PASS** |
| Audio Module Class `CID` | `ABCDEF019182FAEB446E6F7A4D767374` (`Dnoz` / `Mvst`) | **PASS** |
| Component Controller Class `CID` | `ABCDEF011234ABCD446E6F7A4D767374` (`Dnoz` / `Mvst`) | **PASS** |
| `SDKVersion` | `VST 3.8.0` | **PASS** |
| `Sub Categories` | `["Fx", "Vocal"]` (both classes) | **PASS** |

### Binary SHA-256 Receipts

| Artifact | Size (bytes) | SHA-256 |
|---|---|---|
| `build-desktop/src/vocal-studio/MrVocalStudioApp_artefacts/Release/Mr. Vocal Studio.exe` | `9,125,376` | `AAD5BB99345507E36A0BE704ADD5247CC415A76AF9081A86EC0682C20F5F89BA` |
| `build-desktop/src/vocal-studio/MrVocalStudioPlugin_artefacts/Release/VST3/Mr. Vocal Studio.vst3/Contents/x86_64-win/Mr. Vocal Studio.vst3` | `8,918,016` | `E8360E7D784ADFDBDA3E667DCB0D155EC28B903FD8086E354163B71E1AC61590` |

---

## 3. Independent Test Suites & Node Gates

Every command below was executed independently from the `ms-mvs-desktop` worktree:

| Suite / Gate | Command | Result | Exact Measured Output |
|---|---|---|---|
| Desktop C++ Unit & Integration Suite | `build-desktop\tests\mvs_desktop_tests.exe --reporter console` | **PASS** | Exit `0`, `All tests passed (1457 assertions in 13 test cases)` (seed `1956299588`) |
| Full Desktop Build CTest | `ctest --test-dir build-desktop --output-on-failure -j 4` | **PASS** | Exit `0`, **687 passed, 0 failed** (`100% tests passed, 0 tests failed out of 687`, `23.01 sec`) |
| Workspace Schema Validator | `node scripts/validate.mjs` | **PASS** | Exit `0`, `PASS` (`8` roles, `4` skills, `3` contracts) |
| Node Unit Tests | `node --test scripts/tests/*.test.mjs` | **PASS** | Exit `0`, **32 passed, 0 failed** (`5294.29 ms`) |
| WCAG 2.2 AA Contrast | `node tools/design/contrast.mjs` | **PASS** | Exit `0`, `All required pairs meet WCAG 2.2 AA.` (`14/14` Looks + `7` chord degrees) |
| Manifest Generator Syntax | `node --check tools/packaging/generate_mvs_manifest.mjs` | **PASS** | Exit `0` |
| Desktop Manifest JSON | `node -e "JSON.parse(require('fs').readFileSync('resources/manifests/mr_vocal_studio_desktop_manifest.json','utf8'))"` | **PASS** | Exit `0` (`schemaVersion=1`, `productName="Mr. Vocal Studio"`, `version="1.0.0"`, `parameterCount=48`, `windowsAppId="{8C4E2A91-5D13-4F7A-B2E0-9A61D3C4E802}"`) |

---

## 4. Packaging & Workflow Verification (Post-Fix Re-Verification)

| Artifact / Check | Result | Findings |
|---|---|---|
| `packaging/vocal-studio/windows/MrVocalStudio.iss` AppId isolation | **PASS** | `AppId={{8C4E2A91-5D13-4F7A-B2E0-9A61D3C4E802}`, verified distinct from Music Studio DAW (`packaging/windows/MusicStudio.iss`: `{{6F1B6C1E-7B57-4C1D-9C55-3E0D3F5A2B71}`) |
| `MrVocalStudio.iss` component independence | **PASS** | Independent `standalone` (`Mr. Vocal Studio.exe`, `.mvsession`/`.mvpreset` associations, Start Menu/Desktop icons) and `vst3` (`{commoncf64}\VST3\Mr. Vocal Studio.vst3`) components; `NextButtonClick` requires at least one component; `CheckDuplicateVst3Copies` warns without deleting alternate copies |
| `MrVocalStudio.iss` user data preservation | **PASS** | No `[UninstallDelete]` on user profile paths; `CurUninstallStepChanged` explicitly preserves user presets, sessions, recordings, and preferences in AppData/Documents |
| `packaging/vocal-studio/macos/distribution.xml` static XML | **PASS** | Well-formed XML (`root=installer-gui-script`), `3` selectable choices (`choice_app`, `choice_vst3`, `choice_au`), `hostArchitectures="arm64,x86_64"`, `os-version min="11.0"`, default `<pkg-ref version="1.0.0">` |
| `packaging/vocal-studio/macos/entitlements_app.plist` static XML | **PASS** | Well-formed plist (`root=plist`), `com.apple.security.device.audio-input = true` |
| `packaging/vocal-studio/macos/entitlements_plugin.plist` static XML | **PASS** | Well-formed plist (`root=plist`), empty `<dict/>` (Hardened Runtime only, no extra entitlements) |
| `bash -n packaging/vocal-studio/macos/build_pkg.sh` | **PASS** | Exit `0` (re-verified post-fix) |
| `bash -n packaging/vocal-studio/macos/uninstall.sh` | **PASS** | Exit `0`; ownership-checks `CFBundleIdentifier` / `CFBundleName`, refuses symlinks, preserves `~/Library/Application Support/Danyel OZ/Mr. Vocal Studio` |
| `build_pkg.sh` runtime `distribution.xml` stamping (lines 241-245) | **PASS** | Scoped `sed -E "/<pkg-ref /s/version=\"[^\"]+\"/version=\"$VERSION\"/g"` + `xmllint --noout`. Independent test with `VERSION="1.2.3"` preserved `<?xml version="1.0" encoding="UTF-8"?>`, stamped all `3` `<pkg-ref>` entries to `version="1.2.3"`, and passed XML parsing (`STAMPED_XML_PARSE=OK (root=installer-gui-script)`) |
| CI & packaging version extraction consistency | **PASS** | `.github/workflows/vocal-studio-desktop.yml:90,395` and `build_pkg.sh:61` parse `MVS_DESKTOP_VERSION` from `CMakeLists.txt` (verified `EXTRACTED_VERSION=1.0.0`, fallback `1.0.0`); `MrVocalStudio.iss:16` and `distribution.xml:42-44` default to `1.0.0`, matching built binaries and desktop manifest |

---

## 5. Conditions & Pending Gates

1. **GitHub Actions CI Run (`.github/workflows/vocal-studio-desktop.yml`) - `PENDING`:**
   - **macOS Universal 2 (`arm64` + `x86_64`, `minos 11.0`):** build, `lipo`/`vtool` checks, `auval -v aumf Mvst Dnoz`, Tracktion `pluginval` strictness 5 on VST3 + AU, and all `7` selectable PKG component install/uninstall combinations + `uninstall.sh` user-data sentinel check.
   - **Windows x64 CI Packaging & Validation:** Tracktion `pluginval` strictness 5 on VST3, Inno Setup 6 (`iscc`) compilation, and all `3` silent `/COMPONENTS=` install/uninstall combinations (`standalone`, `vst3`, `standalone,vst3`) + user-data sentinel preservation.
2. **Manual DAW Host Matrix & Human Ear Listening - `PENDING (before public release)`:**
   - Real-world host testing (load, audio processing, PDC, state recall, automation, MIDI harmony, sidechain, UI resize/zoom) across target Windows & macOS DAWs per `docs/MR_VOCAL_STUDIO_COMPATIBILITY.md`, plus human listening auditioning of presets and Vocal Moments.
3. **Code-Signing & Apple Notarization Secrets - `PENDING (before public release)`:**
   - Windows Authenticode (`WINDOWS_CERT_PFX_BASE64`, `WINDOWS_CERT_PASSWORD`) and Apple Developer ID Application/Installer + `notarytool` (`APPLE_CERT_P12_BASE64`, `APPLE_INSTALLER_CERT_P12_BASE64`, `APPLE_ID`, `APPLE_TEAM_ID`, `APPLE_APP_PASSWORD`) secrets must be configured for production release artifacts (workflow currently falls back safely to `-UNSIGNED_QA` artifacts when absent).

---

## 6. Defect & Advisory Register

- **Open Critical:** `0`
- **Open High:** `0`
- **Open Medium:** `0`
- **Open Low:** `0`
- **Resolved & Independently Verified During QA (`2`):**
  - **H-1 (RESOLVED & VERIFIED - `packaging/vocal-studio/macos/build_pkg.sh:242-245`):** Initial pass caught unanchored `sed` corrupting line 1 `<?xml version="1.0" encoding="UTF-8"?>` to `<?xml version="1.0.0" encoding="UTF-8"?>`. Fixed by scoping `sed` to `<pkg-ref ` lines and adding `xmllint --noout "$STAMPED_DIST_XML"`. Re-verified with `VERSION="1.2.3"`: line 1 preserved as `<?xml version="1.0" encoding="UTF-8"?>`, all `3` `<pkg-ref>` versions stamped to `1.2.3`, XML parse `OK`.
  - **M-1 (RESOLVED & VERIFIED - `.github/workflows/vocal-studio-desktop.yml:90,395`, `packaging/vocal-studio/macos/build_pkg.sh:61`, `packaging/vocal-studio/windows/MrVocalStudio.iss:16`, `packaging/vocal-studio/macos/distribution.xml:42-44`):** Initial pass caught CI and packaging stamping `0.1.0` (DAW version) while binaries and manifest reported `1.0.0`. Fixed to parse `MVS_DESKTOP_VERSION` (`1.0.0`) from `CMakeLists.txt` with `1.0.0` defaults across `.iss` and `distribution.xml`. Re-verified `EXTRACTED_VERSION=1.0.0`, `bash -n` exit `0`, `0` CRLF, `0` non-ASCII.
