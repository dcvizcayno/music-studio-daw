# 04. Phased MVP Roadmap

> **Historical roadmap (6 Dec 2026), kept as written.** Development moved to increments that each ship a working build; the Tracktion adapter spike was dropped and the engine is our own code on JUCE. See the README for what works today and `docs/DECISIONS.md` for every decision since.

Version 0.1, 6 Dec 2026. Durations are **[Assumptions]** for one developer working with AI assistance part time; they will be recalibrated after Phase 0. Each phase ends only when its exit criteria pass. Nothing ships to other users before Phase 3.

## Overview

| Phase | Name | Goal | Est. duration |
| --- | --- | --- | --- |
| 0 | Foundations | Prove the stack on all 3 OSs, lock key decisions | 2 to 4 weeks |
| 1 | Sketch | Make and record a simple song idea end to end | 2 to 3 months |
| 2 | Songwriter | The differentiators: Song Map, takes and comping, linked clips, capture, versions | 2 to 3 months |
| 3 | Mix and Release | Pro mixing, metering, sandboxed plugins, private beta | 2 to 3 months |
| 4 | Extend | Scripting, control surfaces, polish, public 1.0 | 3+ months |
| 5 | Optional | Local AI helpers, notation, immersive audio | later |

## Phase 0: Foundations

| Deliverable | Exit criteria |
| --- | --- |
| Decisions recorded: licence model, product name shortlist, repository | Written in a `DECISIONS.md` (architecture decision records) |
| Repository with CMake skeleton and CI on Windows, macOS, Linux | Green builds on all three |
| Spike 1: play a WAV, record input, measure round-trip latency | Works on Windows (ASIO/WASAPI) and at least one of macOS/Linux |
| Spike 2: scan and host one VST3 and one CLAP instrument | Sound plays; editor window opens |
| Spike 3: Tracktion Engine adapter behind our `engine-api` | Transport play/stop/loop driven through our interface |
| Design system v0: tokens (colour, type, spacing on 8 pt grid), light and dark | Token file plus 5 core components (button, slider, knob, meter, list) |

## Phase 1: Sketch (first usable build, for you only)

Scope:
- Transport, tempo, time signature, metronome, loop
- Audio and instrument tracks; buses; sends; mixer with meters
- Audio clips (trim, fade, split, move) and MIDI clips
- Note editor: draw, velocity, quantize, scale highlighting
- Built-in sampler and 16-step drum instrument (original design)
- VST3 and CLAP hosting (AU on macOS, LV2 on Linux if the adapter is ready)
- Record audio and MIDI; input monitoring per track
- Export WAV/FLAC; autosave and crash recovery; undo/redo; command palette (basic)

Exit criteria: you produce a 1 minute demo (beat plus one recorded vocal) without a crash, on Windows and one other OS; golden render tests in CI.

## Phase 2: Songwriter (the reason this product exists)

Scope:
- **Song Map**: section, chord and lyrics lanes; move/duplicate a section moves everything inside it
- **Unified Clips**: linked instances and "make unique"
- **Take lanes**: loop record, swipe comp, pre-roll/post-roll
- **Never-lose-it capture** for audio and MIDI inputs
- **Versions and Mix Snapshots** stored in the project bundle
- Workspaces: Create, Record, Edit, Mix (Release comes in Phase 3)

Exit criteria: you write and record one complete song (verse, chorus, bridge, comped lead vocal) entirely in the app, and rate each differentiator against your current tools in a short written review.

## Phase 3: Mix and Release (private beta)

Scope:
- Automation lanes and clips; sidechain; full plugin delay compensation
- VCA groups, gain trim, phase invert, freeze and render in place
- **Release Check**: LUFS, true peak, correlation; streaming and stem export presets
- **Sandboxed plugin hosting** with crash recovery and per-plugin CPU display
- Signed and notarized installers; crash reports kept local
- Onboarding: first-run template, in-app hints, keyboard map

Exit criteria: 5 to 10 trusted beta users complete a song; crash-free sessions at or above 99.5%; time to first recorded idea under 5 minutes for new users.

## Phase 4: Extend (towards 1.0)

Scope: sandboxed scripting API over the command system, MIDI learn and OSC, controller mappings, themes built on design tokens, time-stretch and pitch editing, accessibility pass (keyboard navigation, screen reader labels, contrast), documentation site, licensing and trial system (offline-friendly, no DRM dongles).

Exit criteria: public 1.0 checklist passes (functional, performance, accessibility, security, regression suite).

## Phase 5: Optional

Local, opt-in AI helpers (stem separation, take scoring, lyric alignment), notation view, immersive/surround mixing, plugin hosting of our app inside other DAWs.

## What I need from you

1. ~~Licence model~~: decided to choose after Phase 0; architecture stays licence-neutral until then.
2. Approval to start **Phase 0** and to create a private GitHub repository (I will ask before writing any code).
3. Your C++ comfort level and weekly hours, so I can recalibrate the estimates.
4. Which OS besides Windows you can test on.
