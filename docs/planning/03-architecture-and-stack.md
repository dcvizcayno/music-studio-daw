# 03. Technical Architecture and Stack Recommendation

> **Historical proposal (6 Dec 2026), kept as written.** What was built: C++20 on JUCE 8 with our own song engine, mixer and effects behind `engine-api`, and our own CLAP host. Tracktion Engine was evaluated on paper and never added (see the register in `docs/DECISIONS.md`). The licence is AGPL-3.0-only (ADR-0054). The README describes the app as it is today.

Version 0.1, 6 Dec 2026. Status: proposal. No code has been written. Items marked **[Verify]** must be confirmed in Phase 0 spikes before we commit.

## 1. Requirements that drive the architecture

| Requirement | Consequence |
| --- | --- |
| Linux, macOS, Windows (your dev machine is Windows) | Cross-platform C++ or Rust; CI builds on all three from day one |
| Hard real-time audio | No allocation, locks, file or network I/O on the audio thread; lock-free messaging |
| Host VST3, CLAP, AU (macOS), LV2 (Linux) | Plugin hosting layer with per-format adapters |
| Plugin crashes must not kill the session (D6) | Out-of-process plugin hosting with shared-memory audio transport |
| Local-first, offline, no telemetry | No network code in core; project data on disk in an open, documented format |
| Fast iteration for a small team | Reuse a mature framework rather than writing device I/O, plugin hosting and UI from scratch |

## 2. Stack options compared

| Option | Pros | Cons | Verdict |
| --- | --- | --- | --- |
| **A. C++20 + JUCE 8 + Tracktion Engine** | Most complete path: device I/O (ASIO, WASAPI, CoreAudio, ALSA, JACK), VST3/AU/LV2 hosting, UI, plus a full DAW engine (edit model, clips, automation, rendering) on macOS, Windows, Linux | Licences cost money once revenue grows or if closed source (see section 3); engine's data model shapes ours | **Recommended for MVP** |
| B. C++20 + JUCE 8 + our own engine | Full control of engine design | Many extra months before the first usable build | Good later, if Tracktion Engine limits us |
| C. Rust (cpal audio, CLAP host crates, egui/Slint UI) | Memory safety, modern tooling | Weaker VST3/AU hosting ecosystem, less mature pro-audio UI toolkits; more to build ourselves **[Verify current state]** | Not for v1; consider for isolated components |
| D. Native engine + web UI (Tauri/Electron) | Fast UI iteration, rich web tooling | Two runtimes, IPC for every UI action, plugin editor windows still native, larger footprint | Not recommended for a DAW's main UI |
| E. Qt + own engine | Strong UI toolkit | Must build audio I/O and plugin hosting ourselves; Qt licensing too | Not recommended |

**Why A:** it gets us to a recordable, playable, plugin-hosting build fastest, which is when real product learning starts. The engine sits behind our own interfaces (section 5) so we can replace it later without rewriting the UI.

## 3. Licensing facts and the decision they force

| Component | Licence | Source |
| --- | --- | --- |
| JUCE 8 | Dual: AGPLv3, or commercial. Commercial Starter tier is free up to USD 20k annual revenue; Indie up to USD 300k (USD 800 perpetual per user); Pro unlimited (USD 3,500 perpetual per user) | JUCE README; JUCE forum EULA announcement |
| Tracktion Engine | GPLv3, or commercial tiers (prices on Tracktion developer site) **[Verify tiers and thresholds]** | GitHub repo |
| VST3 SDK | MIT since VST 3.8 (Oct 2025) | Sonicstate / Steinberg |
| ASIO SDK | GPLv3 or proprietary (Oct 2025) | Sonicstate / Steinberg |
| CLAP | MIT (open standard) | free-audio/clap **[Verify]** |
| LV2 | ISC / permissive **[Verify]** | lv2plug.in |

**Decision (6 Dec 2026): decide after Phase 0.** Until then the architecture stays licence-neutral: every third-party dependency sits behind our own interfaces, and we track each dependency's licence in `DECISIONS.md`. Nothing is distributed before the decision.

## 4. Process and thread model

```
+--------------------------- Main app process ----------------------------+
|  UI thread (JUCE)  <-- immutable snapshots --  Document model + Undo     |
|        |                                            |                    |
|        v  commands                                  v compile            |
|  Command bus  ------------------------------->  Engine graph (RT-safe)   |
|                                                     |                    |
|  Audio thread(s): device callback -> graph -> device out                 |
|  Worker threads: disk streaming, file decode, waveform/peak building,    |
|                  autosave, retro-capture ring buffers -> disk            |
+-----------------------------|-------------------------------------------+
                              | shared-memory audio + lock-free queues
                 +------------v------------+   +------------------------+
                 | Plugin sandbox process  |   | Plugin sandbox process |
                 | (1..n plugins per proc) |   | (crashing plugin only) |
                 +-------------------------+   +------------------------+
```

Key rules:
- The **document model** (tracks, clips, Song Map, settings) is the single source of truth. Every change is a **command** (enables undo/redo, scripting, macros and the command palette from one mechanism).
- The engine receives **compiled, immutable graph snapshots** swapped atomically. The audio thread never touches the document.
- **Plugin sandboxing [Verify]:** neither JUCE nor Tracktion Engine is known to provide out-of-process hosting out of the box; this is custom work. Plan: run in-process in Phase 1, add a sandbox host process in Phase 3 with a per-plugin setting. Expect some added latency of one buffer for sandboxed plugins **[Assumption, measure in spike]**.

## 5. Module layout (proposed)

| Module | Responsibility | Depends on |
| --- | --- | --- |
| `core` | IDs, time/tempo math, logging, error types, settings | nothing |
| `model` | Document model, commands, undo, Song Map, versions | core |
| `engine-api` | Our interfaces: transport, graph, render, capture | core |
| `engine-tracktion` | Adapter implementing engine-api with Tracktion Engine | engine-api, Tracktion, JUCE |
| `plugins` | Scanning, cache, format adapters, CLAP adapter, sandbox client | engine-api |
| `sandbox-host` | Separate executable hosting plugins | plugins |
| `io` | Project bundle read/write, media import/export, migrations | model |
| `ui` | Design system, workspaces, editors, command palette | model, engine-api |
| `scripting` | Sandboxed script runtime bound to the command API (Phase 4) | model |
| `app` | Wiring, startup, crash recovery | all |

**CLAP hosting [Verify]:** JUCE has not announced CLAP hosting as of its last public statement found (forum, July 2023). Plan: implement a CLAP host adapter on the official MIT CLAP headers, behind the same `plugins` interface as VST3/AU/LV2. Check whether Tracktion Engine or a newer JUCE release has added it before building our own.

## 6. Project file format (local-first, future-proof)

```
MySong.msproj/            (a folder; shown as one file on macOS via bundle)
  project.json            schema-versioned, human-readable, diff-friendly
  songmap.json            sections, chords, lyrics
  media/                  recorded and imported audio (WAV/FLAC), never modified in place
  versions/               saved versions and mix snapshots (deltas of project.json)
  capture/                retroactive capture buffers flushed to disk
  cache/                  waveform peaks, freeze renders (safe to delete)
```

- Atomic saves (write temp, fsync, rename). Autosave every N seconds to a rolling journal.
- Every schema change ships a migration and a test.
- Paths stored relative to the bundle so projects are portable across OSs.

## 7. Supporting libraries (candidates)

| Need | Candidate | Licence | Note |
| --- | --- | --- | --- |
| Time-stretch / pitch | Signalsmith Stretch | MIT **[Verify]** | Permissive; Rubber Band is higher-profile but GPL or paid |
| Audio file I/O | JUCE formats, plus libFLAC / dr_libs | BSD / public domain **[Verify]** | Avoid LGPL static-link complications |
| Tests | Catch2 | BSL-1.0 | Unit and integration |
| Plugin validation | pluginval (as a test tool, not shipped) | GPLv3 **[Verify]** | Use in CI only |
| Build | CMake + Ninja, vcpkg or CPM for deps | | Reproducible builds |
| CI | GitHub Actions: Windows, macOS (arm64 + x64), Ubuntu | | Requires a repository |

## 8. Quality and security practices

- **Real-time safety checks:** debug builds trap allocations and locks on the audio thread.
- **Golden render tests:** render reference projects offline; compare against stored output (null test within tolerance). Catches engine regressions automatically.
- **Plugin test set:** a list of free plugins across formats validated in CI.
- **Crash reports stay local**; the user chooses to share them.
- **No network code in core.** Any future online feature lives in a separate optional module.
- **Code signing:** macOS notarization (Apple Developer Program, about USD 99/year) and Windows code signing certificate are required for a smooth install. Budget for both before public beta.

## 9. Distribution

| OS | Format |
| --- | --- |
| Windows | MSI or Inno Setup installer, plus portable zip |
| macOS | Signed, notarized DMG (universal binary) |
| Linux | Tarball and Flatpak **[Verify Flatpak audio and plugin path constraints]**; AppImage as an alternative |

## 10. Open technical questions

1. Your C++ experience level? It changes how much I scaffold versus explain.
2. Do you want me to create a GitHub repository for this (private), so CI can build on all three OSs?
3. Do you have a Mac and a Linux machine (or VM) for testing, or should CI be the only coverage at first?
