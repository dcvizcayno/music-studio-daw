# Music Studio (working title)

An original, local-first DAW for artists who write, produce and record their own songs. Targets Windows, macOS and Linux.

**Status: Phase 0 (foundations), spikes 1 and 2.** This is a test bench, not a usable DAW yet. See [the roadmap](docs/planning/04-mvp-roadmap.md).

## What works today

### Spike 2: plugin hosting

- **Load instrument**: VST3, CLAP, AudioUnit (macOS) or LV2. Swapping instruments does not stop audio.
- Play it with the on-screen keyboard or any MIDI controller (enable it under **Audio settings**)
- **Open editor** shows the plugin's own window (VST3, AU, LV2 and CLAP)
- CLAP hosting is our own code; see `docs/DECISIONS.md` ADR-0006 for what is and is not supported yet

### Spike 1: audio device, playback, recording, latency

- Opens the default audio device; full device, sample rate and buffer selection via **Audio settings**
- Loads and plays WAV, AIFF, FLAC and Ogg files with a position bar
- Records inputs 1 and 2 to 24-bit WAV in `Music/Music Studio/Recordings` (never overwrites)
- Software input monitoring (off by default)
- **Round-trip latency measurement**: connect output 1 to input 1 with a cable and press *Measure round trip*
- Input and output peak meters, audio CPU readout
- Keyboard: Space plays/stops, R records

## Build

Requirements: CMake 3.22+, a C++20 compiler (Visual Studio 2022, Xcode 15+, or GCC 13 / Clang 16), Git. Dependencies (JUCE, Catch2) are downloaded automatically at configure time.

### Windows (Visual Studio 2022)

```powershell
cmake --preset windows
cmake --build --preset windows
ctest --preset windows
```

App: `build\src\app\MusicStudio_artefacts\Release\Music Studio.exe`

### macOS

```bash
brew install cmake ninja
cmake --preset default && cmake --build --preset default && ctest --preset default
open "build/src/app/MusicStudio_artefacts/Release/Music Studio.app"
```

### Linux (Ubuntu/Debian)

```bash
sudo apt install cmake ninja-build g++ libasound2-dev libjack-jackd2-dev libfreetype-dev \
  libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev \
  libxrandr-dev libxrender-dev libgl1-mesa-dev
cmake --preset default && cmake --build --preset default && ctest --preset default
"./build/src/app/MusicStudio_artefacts/Release/Music Studio"
```

## Layout

| Path | Contents |
| --- | --- |
| `src/core` | Pure C++ utilities (time, paths, latency detector). No JUCE. |
| `src/engine-api` | The engine interface the rest of the product depends on |
| `src/engine-juce` | Phase 0 engine on JUCE audio devices |
| `src/app` | Spike application and design tokens v0 |
| `tests` | Core, engine and plugin hosting tests (no audio device needed) |
| `tests/fixtures` | Test-only CLAP and VST3 instruments built in CI (never shipped) |
| `docs/DECISIONS.md` | Architecture decisions and dependency licence register |
| `docs/planning` | Feature map, product concept, architecture, roadmap |

## Principles

Local-first and private (no network code, no telemetry), real-time safe audio thread, never lose a take, original design. Research uses public sources only; no proprietary software is reverse engineered.

## Licence

Not yet decided (see ADR-0001). All rights reserved until then.
