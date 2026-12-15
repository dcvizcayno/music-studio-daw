# Building Music Studio on your own machine

One command builds the newest version on the machine you sit at and installs it. Each machine
builds only its own version: the Mac script makes the Mac app, the Windows script the Windows app.
GitHub Actions still builds and tests all three systems for every pull request; these scripts are
for getting a fresh app quickly, not a replacement for that check (ADR-0071).

## How fast is it?

| Build | What gets compiled | Typical time |
|---|---|---|
| First build on a machine | JUCE and all of Music Studio | 5 to 15 minutes, depending on the machine |
| After pulling a few changes | Only the files that changed, plus the app link | 1 to 3 minutes |
| Nothing changed | Nothing; it only reinstalls | under 30 seconds |

These are estimates, not measurements on your hardware: the scripts print their own time at the
end. They are faster than CI because the build folder stays on disk between runs, the app is built
without the test programs (add `--test` / `-Test` to include them), and link-time optimisation is
off. Turn it on with `--lto` / `-Lto` for a release-grade build; expect much longer links.

## macOS

Install once:

```bash
xcode-select --install          # Apple's compilers (Command Line Tools)
brew install cmake ninja ccache # build tools; ccache is optional but speeds up rebuilds
git clone https://github.com/dcvizcayno/music-studio-daw.git
```

[Homebrew](https://brew.sh) provides `brew`. The Command Line Tools should be enough; if the
configure step reports a missing macOS SDK or framework, install Xcode from the App Store and run
`sudo xcode-select -s /Applications/Xcode.app`.

Every time:

```bash
cd music-studio-daw
bash tools/build/build-macos.sh
```

The app is ad-hoc signed and copied to `/Applications` (or `~/Applications`). An app built on your
own Mac has no quarantine flag, so it opens without Open Anyway.

## Windows

Install once (PowerShell):

```powershell
winget install Git.Git
winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install Ccache.Ccache    # optional, speeds up rebuilds
git clone https://github.com/dcvizcayno/music-studio-daw.git
```

The C++ workload with its recommended parts brings the compiler, CMake and Ninja. If the script
says CMake or Ninja is missing, open Visual Studio Installer, Modify the Build Tools, and tick
"C++ CMake tools for Windows". Open a new PowerShell window after installing so the new tools are
found.

Every time:

```powershell
cd music-studio-daw
powershell -ExecutionPolicy Bypass -File tools\build\build-windows.ps1
```

It installs to `%LOCALAPPDATA%\Programs\Music Studio` for your user (no administrator rights) and
adds a Start menu entry "Music Studio (local build)". A setup you installed from a CI download stays
in Program Files with its own entry; uninstall it from Settings > Apps if you no longer want it.

## Options

| macOS | Windows | Does |
|---|---|---|
| `--test` | `-Test` | Builds the test programs and runs them before installing; nothing is installed if a test fails |
| `--no-pull` | `-NoPull` | Builds the files as they are, without updating to the newest main (for your own changes, or offline) |
| `--lto` | `-Lto` | Link-time optimisation, as in tagged releases |
| `--clean` | `-Clean` | Deletes `build-local` first; use it if a build fails in a way that a fresh start might fix |
| `MS_NO_OPEN=1` | `-NoOpen` | Does not open the app afterwards |

## What the scripts will and will not do

- They update only when the copy is on `main` (or can switch to it) with no uncommitted changes,
  and only by fast-forward. Anything else stops with a message; nothing is overwritten.
- Downloads happen only through CMake's pinned, checksummed dependencies (JUCE, Catch2, CLAP, the
  General MIDI SoundFont and, on Windows, the ASIO SDK), the same as CI.
- A running copy is closed politely on macOS (Music Studio keeps unsaved work in crash recovery);
  on Windows the script asks you to close it.
- The new app is copied to a temporary folder, checked, and only then swapped in, so a failed
  build or copy never leaves you without a working app.

## Build identification and release proposals (ADR-0169)

- **Single version source:** Root `CMakeLists.txt` (`project(MusicStudio VERSION ...)`) is the sole semantic product version.
- **Automatic build identity:** `cmake/GenerateBuildId.cmake` refreshes the short Git revision (`MS_BUILD_ID`) on every incremental build without requiring a CMake reconfigure, and falls back cleanly to `unknown` when built from a source archive without `.git`. CI builds additionally embed `MS_BUILD_NUMBER` (`GITHUB_RUN_NUMBER`), `MS_BUILD_ATTEMPT` (`GITHUB_RUN_ATTEMPT`), `MS_BUILD_KIND` (`CI` or `Release`), and `MS_MERGE_COMMIT` (when distinct from the PR head).
- **Consistent display:** Window titles, **Help > About Mr Music Studio** (with **Copy build info**), session logs, and `--version` all format through `ms_build_info`. CI verifies that Linux, macOS, and Windows artifacts agree on version, build number, and commit before publishing.
- **Reviewable release proposals:** Run `node scripts/propose-release.mjs` (or trigger the manual **Propose Release Version** workflow in GitHub Actions) to inspect commits since the last semantic tag and open a reviewable version-bump PR. Use `node scripts/propose-release.mjs --check-tag vX.Y.Z` to validate a tag against `CMakeLists.txt` before tagging. Release proposals never push tags or publish releases automatically.

## Code signing and notarization (ADR-0180)

CI (`.github/workflows/ci.yml`) supports **secret-gated** Windows Authenticode signing and macOS Developer ID signing + Apple notarization. Signing activates automatically when the platform's GitHub Actions secrets are configured, and falls back cleanly when absent so pull requests, forks, and unconfigured repositories stay 100% green.

### Required GitHub Actions secrets

Configure these under **Settings > Secrets and variables > Actions** in GitHub:

| Secret | Platform | Purpose & format |
|---|---|---|
| `WINDOWS_CERT_PFX_BASE64` | Windows | Base64-encoded PKCS#12 (`.pfx`) Authenticode code-signing certificate (`[Convert]::ToBase64String([IO.File]::ReadAllBytes('cert.pfx'))`) |
| `WINDOWS_CERT_PASSWORD` | Windows | Password protecting the `.pfx` certificate |
| `APPLE_CERT_P12_BASE64` | macOS | Base64-encoded **Developer ID Application** `.p12` exported from Keychain Access (`base64 -i devid.p12 \| tr -d '\n'`) |
| `APPLE_CERT_PASSWORD` | macOS | Password used when exporting the `.p12` file |
| `APPLE_SIGNING_IDENTITY` | macOS | Full signing identity name (e.g., `Developer ID Application: Danyel OZ (TEAMID)`) |
| `APPLE_ID` | macOS | Apple ID email enrolled in the Apple Developer Program |
| `APPLE_TEAM_ID` | macOS | 10-character Apple Developer Team ID |
| `APPLE_APP_PASSWORD` | macOS | App-specific password generated at `appleid.apple.com` for `xcrun notarytool` |

### Fallback behavior (PRs, forks, and unconfigured repositories)

- **Windows:** Secrets are passed strictly via step-level `env:` into `Sign Windows app binary (Authenticode)` (before packaging) and `Sign Windows installer (Authenticode)` (after Inno Setup). When either secret is absent, both steps print an informative skip line and exit `0`, shipping unsigned `MusicStudio-Windows-Portable.zip` and `MusicStudio-Windows-Setup.exe`. When both secrets are present, `Music Studio.exe` is signed before packaging (so both the portable zip and installed app carry a valid signature) and `MusicStudio-Windows-Setup.exe` is signed after Inno Setup with SHA-256 + RFC 3161 timestamp (`http://timestamp.digicert.com`), verified via `signtool verify /pa /v`, and the temporary `.pfx` in `RUNNER_TEMP` is zero-wiped and deleted in `finally {}`.
- **macOS:** All six Apple secrets are passed via step-level `env:` into `Package app (macOS)`. When any of the six is absent, the step logs an informative skip line and falls back to ad-hoc signing (`codesign --force --deep --sign -`), keeping `packaging/macos/install.sh` (ADR-0067) and all PR checks green. When all six are present, CI imports the `.p12` into an ephemeral keychain under `RUNNER_TEMP`, signs `Music Studio.app` with Hardened Runtime (`--deep --force --options runtime --timestamp`) and `packaging/macos/entitlements.plist` (audio input + disabled library validation for third-party plugins), signs `MusicStudio-macOS.dmg`, submits with `xcrun notarytool submit --wait`, staples with `xcrun stapler staple`, verifies Gatekeeper acceptance with `spctl --assess --type execute -vv`, and always deletes the temporary keychain and `.p12` in an `EXIT` trap.
- **Partial secret detection:** If only a subset of a platform's secrets is populated, CI emits a `::warning::` annotation and falls back cleanly rather than failing the build.

### Local dry-run verification

**Windows (self-signed local dry run):**

```powershell
# 1. Locate signtool.exe from Windows Kits
$signtool = (Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" |
  Sort-Object FullName -Descending | Select-Object -First 1).FullName

# 2. Create an ephemeral self-signed code-signing cert in CurrentUser\My and export a temp PFX
$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=Music Studio Local Test" -CertStoreLocation Cert:\CurrentUser\My
$pw = ConvertTo-SecureString "local-dry-run" -Force -AsPlainText
$pfx = Join-Path $env:TEMP "ms-dryrun.pfx"
Export-PfxCertificate -Cert $cert -FilePath $pfx -Password $pw | Out-Null

# 3. Sign a local copy of Music Studio.exe and inspect signature + timestamp
Copy-Item "build-local\src\app\MusicStudio_artefacts\Release\Music Studio.exe" "$env:TEMP\Music Studio.dryrun.exe"
& $signtool sign /fd SHA256 /tr "http://timestamp.digicert.com" /td SHA256 /f $pfx /p "local-dry-run" "$env:TEMP\Music Studio.dryrun.exe"
# Note: /pa requires a trusted root (use /v to inspect a self-signed cert, or temporarily trust the test cert in CurrentUser\Root)
& $signtool verify /v "$env:TEMP\Music Studio.dryrun.exe"

# 4. Clean up test artifacts and ephemeral certificate
Remove-Item -Force $pfx, "$env:TEMP\Music Studio.dryrun.exe"
Remove-Item -Force "Cert:\CurrentUser\My\$($cert.Thumbprint)"
```

**macOS (entitlements + Hardened Runtime local dry run):**

```bash
# 1. Lint the Hardened Runtime entitlements plist
plutil -lint packaging/macos/entitlements.plist

# 2. Dry-run ad-hoc signing with Hardened Runtime and entitlements on a local build
app="build-local/src/app/MusicStudio_artefacts/Release/Music Studio.app"
codesign --deep --force --options runtime --entitlements packaging/macos/entitlements.plist --sign - "$app"
codesign --verify --deep --strict --verbose=2 "$app"
codesign -d --entitlements :- "$app"

# 3. With a Developer ID Application certificate installed locally:
# codesign --deep --force --options runtime --timestamp \
#   --entitlements packaging/macos/entitlements.plist \
#   --sign "Developer ID Application: Your Name (TEAMID)" "$app"
# xcrun notarytool submit package/MusicStudio-macOS.dmg \
#   --apple-id "$APPLE_ID" --team-id "$APPLE_TEAM_ID" --password "$APPLE_APP_PASSWORD" --wait
# xcrun stapler staple package/MusicStudio-macOS.dmg
# spctl --assess --type execute -vv "$app"
```
