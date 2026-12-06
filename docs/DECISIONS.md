# Architecture Decision Records

Short records of decisions that shape the project. Newest last. Status is one of: Proposed, Accepted, Superseded.

---

## ADR-0001: Licence model deferred until after Phase 0

- **Status:** Accepted (6 Dec 2026)
- **Context:** The product could be open source (AGPL/GPL) or proprietary. JUCE is dual AGPLv3/commercial; Tracktion Engine is GPLv3/commercial; the ASIO SDK is GPLv3/proprietary.
- **Decision:** Decide after Phase 0. Until then:
  - Nothing is distributed outside the developer's own machines and CI.
  - Every third-party dependency sits behind our own interfaces (`ms::engine::AudioEngine`) so either model stays possible.
  - Each dependency and its licence is listed in the table below.
  - ASIO is disabled (`JUCE_ASIO=0`); Windows uses WASAPI until the licence is chosen.
- **Consequence:** Windows latency in Phase 0 is WASAPI latency, usually higher than ASIO with pro interfaces.

## ADR-0002: C++20 + JUCE for Phase 0, Tracktion Engine to be evaluated behind `engine-api`

- **Status:** Accepted for Phase 0
- **Context:** Fastest route to device I/O, file formats, plugin hosting and UI on Windows, macOS and Linux. See `docs/planning/03-architecture-and-stack.md`.
- **Decision:** JUCE pinned to **8.0.9**. JUCE 9.0.6 exists (checked 6 Dec 2026), but Tracktion Engine's latest release (v3.2.0, May 2025) was built against a JUCE 8 development snapshot. Pinning 8.x keeps spike 3 (Tracktion adapter) low risk. Revisit JUCE 9 once Tracktion Engine supports it.
- **Finding:** Neither JUCE 8.0.9 nor 9.0.6 ships a CLAP *host* format (checked `juce_audio_processors/format_types`). A CLAP host adapter will be our own code on the MIT CLAP headers (spike 2).

## ADR-0003: Module boundaries

- **Status:** Accepted
- `ms_core`: pure C++20, no JUCE, real-time friendly utilities.
- `ms_engine_api`: header-only interface, no JUCE types.
- `ms_engine_juce`: Phase 0 implementation on `juce::AudioDeviceManager`.
- `ms_juce`: the only target that compiles JUCE modules (avoids duplicate symbols).
- `MusicStudio`: the app. Depends on the interface plus the concrete engine at wiring time only.

## ADR-0004: Local-first build configuration

- **Status:** Accepted
- `JUCE_WEB_BROWSER=0`, `JUCE_USE_CURL=0`: no networking or web views compiled in. No telemetry. Any future online feature needs a new ADR and your approval.

## ADR-0005: Recording safety rules

- **Status:** Accepted
- Recordings are 24-bit WAV at the device sample rate, written by a background thread through a lock-free FIFO.
- The audio thread never blocks: the recorder swap uses a try-lock, and at worst one block is dropped during start or stop.
- Existing files are never overwritten.
- Paths are handled as UTF-8 on every OS (`ms/core/Paths.h`), so non-ASCII file names work on Windows.

---

## Dependency and licence register

| Dependency | Version | Licence | Used for | Shipped? |
| --- | --- | --- | --- | --- |
| JUCE | 8.0.9 | AGPLv3 or commercial JUCE licence | Audio I/O, file formats, UI | Not yet (ADR-0001) |
| Catch2 | 3.8.1 | BSL-1.0 | Tests only | No |
| Tracktion Engine | not yet added | GPLv3 or commercial | Planned (spike 3) | n/a |
| CLAP headers | not yet added | MIT | Planned (spike 2) | n/a |
| VST3 SDK | via JUCE | MIT since 3.8 | Plugin hosting (spike 2) | n/a |
