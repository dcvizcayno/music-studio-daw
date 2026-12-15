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
