# 02. Product Concept

Version 0.1, 6 Dec 2026. Working title: **Music Studio** (a final, trademark-checked name is an open decision).

## 1. One-sentence pitch

A fast, fair, local-first DAW for artists who write, produce **and** record their own songs: beat-making speed, studio-grade recording and comping, and a song-structure layer (sections, chords, lyrics) that no mainstream DAW treats as first class.

## 2. Who it is for

| Persona | Today they juggle | What we give them |
| --- | --- | --- |
| **Primary: the singer-songwriter-producer** (you) | A beat DAW for ideas, a recording DAW for vocals, a notes app for lyrics | One timeline holding the beat, the takes, the chords and the words |
| Secondary: beatmaker moving into recording | Pattern DAW with weak comping | Patterns plus pro take lanes |
| Secondary: recording engineer on Linux | Limited choice of native pro DAWs | Native Linux build with modern plugin formats |

**Challenge to the brief:** "Better than FL Studio and REAPER at everything" is not achievable by a small team. Both have 20+ years of development. We win by being clearly better for one workflow (write, produce, record, release a song) and good enough elsewhere. I recommend we stay disciplined about that.

## 3. Product principles

1. **Ideas are never lost.** Always-on retroactive capture of audio *and* MIDI inputs (not only the master), crash-safe autosave, unlimited local history.
2. **Sensible by default, deep on demand.** Works well on first launch. Advanced options live behind progressive disclosure, not in a thousand-item preferences dialog.
3. **One interaction grammar.** The same modifier means the same thing everywhere, follows OS conventions, and is shown in-app (hover hints, a searchable command palette).
4. **Local-first and private.** No account, no telemetry, no cloud required. Optional features that need a network are opt-in and clearly labelled.
5. **Fair licensing.** Full-featured trial, no DRM dongles, generous update policy (inspired by the goodwill both products earned, implemented our own way).
6. **A plugin can never kill your session.** Out-of-process plugin hosting with automatic recovery.

## 4. Differentiators

| # | Feature | Problem it solves | Better than both because |
| --- | --- | --- | --- |
| D1 | **Song Map**: a structure lane with sections (Intro, Verse, Chorus...), a chord lane and a lyrics lane, all time-locked to the arrangement | Songwriters keep lyrics and chords outside the DAW; arranging by section is tedious | Move or duplicate a whole section and its audio, MIDI, automation, chords and lyrics move together. Lyrics show above the vocal take while recording. |
| D2 | **Unified Clips**: any clip (audio, MIDI, automation, or a group) can be a reusable *linked* instance or made *unique* with one action | Pattern workflows are fast but rigid; free item workflows lose reuse | Pattern-style reuse and free-form editing in one model, no separate pattern editor mode |
| D3 | **Take lanes done simply**: loop-record into lanes, swipe to comp, pre-roll/post-roll, per-track input monitor | Users ask for this in pattern DAWs; recording DAWs have it but with option sprawl | Opinionated defaults; one comping behaviour that just works |
| D4 | **Never-lose-it capture** of all armed and unarmed inputs (configurable buffer) | Great takes happen when not recording | Covers audio and MIDI per input, not just MIDI or just master |
| D5 | **Versions and Mix Snapshots**: local, branchable project history; A/B mixes inside one project | "Save as v7_final_FINAL"; no mix snapshots | Git-like safety without git, all on disk, no cloud |
| D6 | **Sandboxed plugins** with per-plugin CPU and latency readout, crash recovery and auto-reload | One bad plugin crashes the DAW | Isolation on by default rather than an advanced option |
| D7 | **Release Check**: LUFS (integrated, short-term), true peak, phase correlation on master; export presets for streaming and stems | Missing metering in pattern DAWs; scattered settings elsewhere | One screen that says "ready to release" or what to fix |
| D8 | **Command palette and documented scripting API** (sandboxed, versioned) | Scripting power is real but undiscoverable | Every action is searchable, bindable and scriptable through the same API |
| D9 | **Workspaces**: Create, Record, Edit, Mix, Release | Too many windows or too many menus | Each workspace shows only what that job needs; same project underneath |

## 5. Features that are table stakes (must exist, not differentiators)

Transport and tempo/time-signature map, audio and MIDI tracks, buses and sends, a capable note editor (velocity, scales, chord tools), a built-in sampler and drum instrument, automation, sidechain, plugin delay compensation, freeze/render-in-place, VST3/CLAP/AU/LV2 hosting, WAV/FLAC/MP3 export, stem export, MIDI learn, undo/redo history.

## 6. Out of scope for v1 (deliberately)

Video editing, notation/score view, surround/immersive mixing, online collaboration, a sample marketplace, AI music generation, running as a plugin inside other hosts. Each can be revisited after the core is excellent.

## 7. Optional, later: local AI assistance

Only if it runs offline and is opt-in: stem separation, take-picking suggestions (pitch and timing scores per take), lyric syllable alignment to the vocal. **[Assumption]** Open-weight models exist for stem separation; licences and quality must be verified before committing.

## 8. Success measures (draft KPIs)

| KPI | Target for v1 [Assumption, to be validated] |
| --- | --- |
| Time from first launch to first recorded 8-bar idea | Under 5 minutes, no manual |
| Crash-free sessions (plugin crashes isolated) | 99.5%+ |
| Project open time, 50 tracks | Under 3 seconds on a mid-range laptop |
| Round-trip latency achievable | Same as the audio driver allows (no added engine latency) |
| Idle CPU, empty project | Under 2% |

## 9. Risks and honest limits

| Risk | Mitigation |
| --- | --- |
| Scope explosion (a DAW is a multi-year product) | Phased roadmap with hard exit criteria per phase (see 04) |
| Real-time audio bugs (glitches, dropouts) | Strict real-time rules, automated null/render tests from day one |
| Plugin compatibility edge cases | Use established hosting code, validate against a test plugin set |
| Accidental similarity to existing products (UI, names) | Original design system, name check before any public release |
| Solo-developer bus factor | Clean architecture docs, tests, and a readable project format |
