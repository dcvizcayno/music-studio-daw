# Mr Music Studio

An original DAW for Linux, macOS and Windows, written in C++20 with JUCE 8. See `README.md` for the layout
and `docs/DECISIONS.md` for every architectural decision. See `CLAUDE.md` for the companion Claude Code instructions.

## Ground rules

- Original work only. Never inspect, decompile or run tools on another DAW's binaries; research public
  sources only. Never copy another product's code, names, art or look. GPL projects (for example OpenDaw)
  are concept references only.
- No network, telemetry or cloud dependency without an ADR and the owner's approval. The co-producer is the
  only network feature and is off until the user adds their own key.
- UI follows `docs/DESIGN.md` and the Mr Music Studio UI Design Framework (`assets/Mr-Music-UI-v5.1/`): tokens only,
  every look, WCAG 2.2 AA (`node tools/design/contrast.mjs`).
- Build: `cmake --preset` or `cmake -S . -B build -G Ninja`, then `cmake --build build`; test with
  `ctest --test-dir build`.

## UI Design Framework

All UI design, implementation, redesign and testing must follow the Mr Music Studio UI Design Framework located in `assets/Mr-Music-UI-v5.1/`. Read `README.md` and `AI-Handoff.md` before starting any UI-related task.

Preserve existing functionality, DSP behavior, parameter IDs, automation, routing, presets and backward compatibility. Reuse shared components, registered theme tokens and approved icon assets. Every UI change requires documented functional parity and applicable QA checks.

## Agent team

This repository carries an eight-role agent team (Supervisor, Researcher, Planner, Executor, QA, Design
Director, Security, Monitor). Its charter lives in the `team-protocol` skill, not here, so ordinary sessions
do not pay for it.

- Start a team run only when asked: `/team-run <task> [tier]`.
- Workers (`.claude/agents/team-*`) preload `team-protocol`; the Supervisor loads it through `team-supervisor`.
- The Design Director (`team-designer`) also preloads `daw-design` and gives a verdict on every UI change.
- Anything under `runs/` follows `team-protocol`: load that skill before reading or writing there.

## Conventions

- Text files are LF (`.gitattributes`); skill and agent frontmatter fails validation with CRLF.
- After changing anything in `.claude/`, `team/` or `scripts/`, run both and keep them green:
  - `node scripts/validate.mjs`
  - `node --test scripts/tests/*.test.mjs` (the glob form works on Node 18 to 22)
- Skill scripts are Node `.mjs` with no dependencies, so they run the same on Windows and Unix.
