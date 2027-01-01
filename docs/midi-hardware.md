# MIDI hardware reference

Controllers in the owner's studio, for planning and hands-on testing. Identified from photos taken on
28 Dec 2026. Nothing here has been tested with the app yet.

## Controllers

| Controller | Controls | Built-in sounds | Suggested role |
|---|---|---|---|
| Arturia KeyLab Essential 49 (looks like the mk3) | 49 keys, 8 pads, knobs, faders, transport buttons, pitch and mod wheels, screen | No | Main keyboard, recording, mixing |
| Akai MPK Mini Play | 25 mini keys, 8 pads, 4 control knobs plus volume, joystick | Yes, with a speaker | Portable sketchpad, beats |
| Black keyboard with pitch and modulation wheels | To be confirmed | To be confirmed | To be confirmed |

On the MPK Mini Play, turn **Internal Sounds** off when recording into the app, so its own sound does not
double the selected instrument.

## What the app already covers

From the README and docs/DECISIONS.md at commit `aa8725f`:

- Several MIDI inputs, each switched on or off in Setup > MIDI, with an activity light and a message monitor.
- Inputs plugged in while the app runs are picked up; a keyboard held by another program is retried (ADR-0220).
- Notes, velocity, pitch bend, mod wheel and other controllers are recorded.
- MIDI Learn inside Mr. Fab-pi only.

## Suggested next steps

Proposals only. Each needs the owner's approval, and an ADR where it changes the architecture.

1. App-wide MIDI Learn for knobs, faders and pads. MIDI learn and controller mappings are already on the
   roadmap (docs/planning/04-mvp-roadmap.md).
2. Map a controller's play, stop, record and loop buttons to the transport.
3. Named controller profiles, starting with the two identified above. Every controller is generic today.

## Hands-on checks

- [ ] Each controller appears in Setup > MIDI and its activity light responds.
- [ ] Notes and velocity record correctly from keys and pads.
- [ ] Pitch bend and modulation record into the controller lanes.
- [ ] Two controllers connected together both play the selected instrument.
- [ ] Unplugging and reconnecting a controller restores it without a restart.
- [ ] The MIDI monitor shows what the knobs, faders and transport buttons send (note the CC numbers here).
