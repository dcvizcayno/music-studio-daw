---
name: daw-design
description: Music Studio's design rules in practice - where tokens and widgets live, which files count as UI, how to build, render screenshots for every look, and run the WCAG contrast check. Use when designing, implementing or reviewing anything the user sees in the Music Studio app.
---

# Music Studio design in practice

The design system is `docs/DESIGN.md`. Read it before any UI work. This skill is the practical part:
where things live and how to prove a UI change is right.

## Where things live

| What | Path |
|---|---|
| Tokens, looks, fonts, `applyLook` | `src/app/Theme.h`, `src/app/Theme.cpp` |
| Look and feel (JUCE drawing of standard controls) | `src/app/ui/LookAndFeel.*` |
| Shared widgets (IconButton, PillToggle, Knob, DragNumber, icons) | `src/app/ui/Widgets.*` |
| Views | `src/app/views/*` |
| Window layout, look menu, screenshots | `src/app/MainComponent.*` |
| Embedded fonts (OFL only) | `resources/fonts/` |
| Contrast check | `tools/design/contrast.mjs` |

**UI files** (the only files a design task may change): everything above plus `docs/DESIGN.md` and
`docs/screenshots/`. Never `src/engine*`, `src/model`, `src/assistant`, `tests/` or CI.

## Rules that catch most defects

- No hex colour or `juce::Colours::*` literal in views or widgets. Use `ui::colour::*`.
- Widgets that hold an "on" colour take a **token reference** (`colour::accent`), never a copy, so they
  follow look changes. A temporary colour does not compile by design.
- Components that cache colours must refresh them in `lookAndFeelChanged()`.
- A new token is added to every look in `looks()` and to DESIGN.md section 3, then the contrast check runs.
- Layout never depends on the look.

## Prove it

Run from the repository root.

```bash
cmake --build build --target MusicStudio            # build the app
node tools/design/contrast.mjs                      # must exit 0
Xvfb :97 -screen 0 1920x1080x24 &                   # Linux headless only, once
DISPLAY=:97 "build/src/app/MusicStudio_artefacts/Release/Music Studio" --screenshots /tmp/shots
```

The screenshot run writes 01 to 05 in the saved look (Studio Night by default) and 06 to 08 in Paper
Atelier, Moss & Signal and Gallery. Open each PNG you are judging and cite it. On Windows or macOS, run the
same binary with `--screenshots` from a normal terminal.

Check the diff for literals:

```bash
git diff -U0 -- src/app | grep -nE '0x[0-9a-fA-F]{6,8}|Colours::' | grep -v 'Theme.cpp'
```

Any output is a finding unless the task explicitly adds a token in Theme.

## References

Mood references may come from public galleries such as styles.refero.design. Take principles (one accent,
editorial serif headings, calm surfaces, generous spacing), never palettes, logos, type or layouts.
