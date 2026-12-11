# Architecture Decision Records

Short records of decisions that shape the project. Newest last. Status is one of: Proposed, Accepted, Superseded.

---

## ADR-0001: Licence model deferred until after Phase 0

- **Status:** Superseded by ADR-0054 (9 Dec 2026)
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
- `JUCE_WEB_BROWSER=0`: no web views. No telemetry. Any online feature needs its own ADR and your approval.
- Amended by ADR-0008: HTTPS is compiled in for the opt-in co-producer only (on Linux libcurl is loaded at run time).

## ADR-0005: Recording safety rules

- **Status:** Accepted
- Recordings are 24-bit WAV at the device sample rate, written by a background thread through a lock-free FIFO.
- The audio thread never blocks: the recorder swap uses a try-lock, and at worst one block is dropped during start or stop.
- Existing files are never overwritten.
- Paths are handled as UTF-8 on every OS (`ms/core/Paths.h`), so non-ASCII file names work on Windows.

## ADR-0006: Plugin hosting architecture (spike 2)

- **Status:** Accepted for Phase 0
- All formats sit behind one interface, `ms::engine::HostedPlugin` (prepare, release, process, createEditor). The engine never sees a format-specific type.
- **VST3, AudioUnit (macOS), LV2:** hosted through JUCE's plugin formats.
- **CLAP:** our own adapter on the MIT CLAP headers (`ClapPluginHost`), because JUCE does not host CLAP. Supports note and MIDI input, audio ports, editor embedding, timers, and posix fd callbacks on Linux.
- **Swapping an instrument while audio runs:** the audio thread reads an atomic pointer inside a flagged section; the message thread swaps the pointer, waits until no callback is inside that section, then releases and destroys the old plugin on the message thread. No locks on the audio thread.
- **MIDI input** (on-screen keyboard and MIDI devices) goes through a lock-free queue to the audio thread.
- **Known limits, to fix in later phases:** plugins run in-process (a crashing plugin crashes the app; sandboxing is Phase 3); no plugin delay compensation; no state save/load; CLAP `request_restart` is ignored; AU plugins that require asynchronous instantiation fail to load; effects receive no audio input yet; scanning is per file, not a library scan.
- **Testing:** CI builds two test-only instruments (a CLAP sine and a JUCE VST3 sine) and checks pitch, level, note-off, bad-file handling, and swapping instruments 20 times while a simulated audio thread runs.

## ADR-0007: Studio app architecture (increment 1)

- **Status:** Accepted
- **Song model** (`src/model`) is plain C++ with no framework types. Only the message thread edits it.
- **Engine handoff:** every edit compiles an immutable snapshot (sorted note events, resolved instrument and plugin pointers, mixer gains) and publishes it with one atomic store. The audio thread never locks or frees memory; old snapshots are deleted on the message thread once the audio thread has finished at least one full block after the swap. Instruments, inserts and audio files are cached by id or path, so edits never restart a plugin or reload a file. Held notes are released only when the note schedule changes, so mixer moves never cut notes.
- **Undo** stores whole copies of the song (200 steps). Simple and correct at this song size; to be replaced by command-based undo when songs grow.
- **Song files** (`.mssong`): JSON with a format name and version, written to a temporary file and then swapped in. Audio is referenced by absolute path for now; project folders with relative paths come with the project bundle work.
- **Built-in instruments** are synthesised in code, so the app ships with no sample licensing.
- **Design system:** all colours, spacing, sizes and type are tokens in `src/app/Theme.h`; a custom LookAndFeel applies them to stock controls. Icons are original vector paths. Fonts: Inter (UI) and JetBrains Mono (numbers), both SIL OFL 1.1, embedded in the binary.
- **Known limits:** constant tempo, no automation, no sends, plugin state is not saved, audio files are loaded fully into memory (30 minute cap per file), the browser lists plugin files without loading them, no plugin delay compensation.

## ADR-0008: Co-producer (AI assistant)

- **Status:** Accepted (6 Dec 2026, Daniel chose "Claude now, local model later")
- **Scope:** the co-producer edits the song through 16 validated tools (`src/assistant/SongTools`): tempo and loop, instruments, patterns, steps, notes, tracks, clips, mixer. Every input is range-checked; a bad call returns an error to the model and changes nothing.
- **Provider-neutral core:** `Conversation` runs the request, tool calls, results loop against the `ModelClient` interface. `AnthropicClient` is the first provider; a local model is a second `ModelClient` later.
- **Claude provider:** Messages API over HTTPS (no official C++ SDK exists), model `claude-opus-5-5` by default (Sonnet 5.5 and Haiku 5.5 selectable), adaptive thinking with an effort setting (default medium), server-side refusal fallback, automatic prompt caching. History is append-only and thinking blocks are echoed unchanged, as the API requires. Managed Agents was not used: the tools must run inside the app on the user's song.
- **Privacy:** off until the user adds their own Anthropic API key. The key is stored in the user's app-data folder (owner-only permissions on macOS and Linux) or read from `ANTHROPIC_API_KEY`, and sent only to api.anthropic.com. Requests carry the song's structure (names, notes, steps, mixer settings), never audio. The panel says this before the first request.
- **Undo:** one request is one undo step; the snapshot is taken just before the first successful edit.
- **Threads:** network calls run on a worker thread; every tool runs on the message thread, the only thread that edits the song.
- **Amended by ADR-0055:** a local model (Ollama, LM Studio, llama.cpp) is now a second provider.
- **Known limits:** no streaming display yet (replies appear when each step finishes), chats are not saved with the song, the key is not in the OS keychain, no plugin or effect-parameter tools yet, no audio analysis tools.
- **Inspiration:** the idea of an in-DAW assistant that acts through tools comes from OpenDaw's public README. OpenDaw is GPLv3; none of its code was read or used.

## ADR-0009: Theme engine and web-style looks

- **Status:** Accepted (6 Dec 2026, Daniel chose "Theme engine + 3 web-style looks")
- **Decision:** colours, radii and heading style are tokens that a look sets at runtime (`ui::applyLook`). Four looks ship: Studio Night (default), Paper Atelier, Moss & Signal, Gallery. Layout and controls are identical in every look; editing views keep their full detail.
- **Why:** Daniel wants the app to feel like an interactive web product (styles.refero.design principles), not a typical DAW. A token engine gets there without rewriting views, and makes later looks (high contrast, user themes) cheap.
- **Rules:** docs/DESIGN.md. Contrast is checked by `tools/design/contrast.mjs` (WCAG 2.2 AA); all looks pass.
- **Fonts:** Instrument Serif (SIL OFL 1.1) added for editorial headings.
- **Known limits:** clip label contrast on light looks, no high-contrast look yet (see DESIGN.md section 8).

## ADR-0010: Agent team pack with a Design Director

- **Status:** Accepted (6 Dec 2026, requested by Daniel)
- **Decision:** install the multi-agent-claude pack (v1.1.0, Daniel's repository) as-is, and add an eighth role, `designer` (Design Director), plus a project skill `daw-design`. The designer writes design specs, implements UI-only tasks, and must give a verdict on any change the user can see (G3), using docs/DESIGN.md, screenshots of every look and the contrast check.
- **Changes to the pack:** role lists in the manifest, both schemas, `lib/team.mjs` and the run-layout test; charter roster, tiers, UI rule, G3 and file map. The validator and its 22 tests pass and run in Linux CI.
- **Why a separate role:** QA checks behaviour; nobody checked design. A dedicated reviewer with its own rules keeps the app from drifting back to a typical DAW look.
- **Known limits:** the pack only runs inside Claude Code; `runs/` records are committed only when a run is worth keeping.

## ADR-0011: Mixing core (built-in effects, buses, sends, sidechain, loudness)

- **Status:** Accepted (7 Dec 2026, increment 2 part A; Daniel said "start it")
- **Effects:** eight built-in effects in a new pure C++ library, `src/dsp` (`ms_dsp`, no JUCE): EQ, compressor, gate, limiter, reverb, delay, chorus, saturator. Written from textbook designs (RBJ cookbook biquads, a Schroeder-Moorer reverb with the widely published public-domain comb and allpass lengths, a look-ahead limiter). No third-party code. Parameters are atomics, so the UI and the co-producer change them without locks.
- **Song model:** each mixer channel has an effect chain (built-in or plugin, max 8), sends (max 4, pre or post fader), and an output (the master or another channel, which makes it a bus). Compressor and gate can be keyed from another channel. Song file format version 2; version 1 files still load (their plugin inserts become plugin effects).
- **Routing safety:** `Project::mixGraph()` builds the routing graph, drops any connection that would close a loop, orders channels so every source is mixed before the bus it feeds, and computes solo-in-place (a soloed channel's whole audio path stays audible; a sidechain key source stays silent but still keys).
- **Loudness:** the master has an ITU-R BS.1770-4 / EBU R 128 meter: momentary, short-term, gated integrated and a 4x oversampled true-peak estimate. Tested against the standard's reference values (a 0 dBFS 997 Hz sine on one channel reads -3.01 LUFS). The K-weighting coefficients come from the standard's analog prototype, re-derived for any sample rate (the same published constants that libebur128, MIT, uses).
- **Known limits:** no plugin delay compensation yet (only the limiter adds latency, 1.5 ms). No oversampling in the saturator. Plugin effect state is not saved in the song yet (part E). Effect parameters are not automatable yet (part C).

## ADR-0012: Track solo, track order, autosave and crash recovery

- **Status:** Accepted (7 Dec 2026, increment 2 part B)
- **Track solo:** a `solo` flag per arrangement track, separate from mixer solo. While any track is soloed, only soloed tracks play; mute wins over solo. The engine skips clips of tracks that are not audible (`Project::isTrackAudible`), so effect tails on buses still ring out naturally. Saved in the song (written only when set, so version 2 files stay valid without a format bump).
- **Track order:** `Project::moveTrack` moves a track as one undo step: drag a header (an accent line shows the drop gap), use Move up / Move down in its menu, or the co-producer's `set_track` `position`.
- **Autosave:** while the song has unsaved changes, the app writes a recovery copy every 30 seconds (never while recording) to the app data folder (`Music Studio/Recovery`). It is a normal song file written through a temporary file, plus a small JSON note naming the song file it came from. It never overwrites the user's own song file. Autosave is off for `--render` and `--screenshots` runs.
- **Sessions and locking:** each running window owns one session id and holds an inter-process lock while it runs (`juce::InterProcessLock`: a named mutex on Windows, an `fcntl` lock elsewhere, released by the OS when a process dies). On start, any session files whose lock is free belong to an app that crashed or was killed; they are offered back, newest first. A sibling window in the same process is recognised through an in-process registry, because POSIX record locks never conflict inside one process.
- **Clean exit:** saving, opening or starting a song, or quitting after the save prompt deletes the session's files. Recovering opens the copy as unsaved changes on top of the original file name, so the next save goes where the user expects. Escape or "Later" deletes nothing.
- **Privacy:** recovery files are local only. Nothing is uploaded.
- **Known limits:** undo history is not part of the recovery copy. Audio files recorded in the crashed session are recovered only if their clips were in the last autosave (the WAV files themselves are already on disk in the recordings folder). On Linux and macOS JUCE leaves an empty lock file per session in `/var/tmp` or `~/Library/Caches/com.juce.locks`; the app deletes it when the session ends cleanly or its recovery copy is removed.

## ADR-0013: Automation lanes

- **Status:** Accepted (7 Dec 2026, increment 2 part C)
- **Model:** song-level `automation` lanes, one per control: a mixer channel's volume, pan, or a built-in effect parameter. Points are (beat, value) in the control's own units, kept sorted; linear between points, flat before the first and after the last. At most 64 lanes and 4096 points per lane. Lanes whose channel or effect is removed are pruned.
- **Song file version 3:** an `automation` array. Effect ids are not stored, so a lane names its effect by its position in the channel's chain. The loader drops lanes that point at nothing, malformed points and duplicate lanes. Version 1 and 2 songs still load.
- **Engine:** each lane is copied into the snapshot. At the start of every audio chunk (at most one device block), the player evaluates each lane at the playhead (also when stopped, so what you hear matches the curve) and sets the fader gain (the existing per-chunk ramp smooths it) or the effect's atomic parameter. No locks or allocation on the audio thread.
- **UI:** lanes sit below the tracks in the arrangement, with their own header (name, value under the playhead, on/off). "+ Automation" lists every control by channel. Volume is drawn on a dB scale and frequencies and times on a log scale, like their knobs. Points snap to the grid (bar snap becomes beat snap for points); Shift moves freely.
- **Co-producer:** `add_automation`, `set_automation`, `remove_automation`; volume values in dB, positions in bars; `get_song` lists lanes.
- **Known limits:** no plugin parameter or send-level automation yet (plugin state comes in part E). Effect parameters change once per chunk with no extra smoothing, so very fast sweeps of some parameters can be slightly stepped. Faders and knobs do not move with their automation yet. No curve shapes other than straight lines.

## ADR-0014: Clip editing (split, fades, clip gain, copy and paste)

- **Status:** Accepted (7 Dec 2026, increment 2 part D)
- **Model:** a clip gains `patternOffsetBeats` (where in its pattern a pattern clip starts), `fadeInBeats` and `fadeOutBeats` (audio clips; clamped so the two fades never overlap). `splitClip` cuts one clip into two at a beat and refuses cuts within 1/64 beat of an edge. The right half of an audio clip moves its source offset by the cut; the right half of a pattern clip moves its pattern offset (wrapped to the pattern length), so a split song sounds identical to the unsplit one. Each half keeps only its outer fade. `splitTrackAt` cuts every clip on a track under one beat.
- **Song file:** still version 3. `patternOffset`, `fadeIn` and `fadeOut` are written only when above zero, so older files and older readers are unaffected. Clip gain is clamped to 0..4 (about +12 dB) on load.
- **Engine:** linear fade gain per sample on audio clips. Pattern clips schedule from their offset and skip notes before the clip start.
- **UI:** split tool in the arrangement toolbar (click to cut; bar snap becomes beat snap, Shift cuts freely); S splits the selected clip at the playhead; Ctrl+C, Ctrl+X, Ctrl+V (paste at the playhead on the selected clip's track) and "Paste here" on empty space; square fade handles at the top corners of audio clips; Clip gain submenu (+6 to -12 dB) and Remove fades. The gain shows in the clip title when it is not 0 dB and gives way to the name on narrow clips. Every edit is one undo step.
- **Co-producer:** `split_clips` (track, bar) and `edit_audio_clips` (gain in dB from -48 to +12, fade lengths, optional bar range); `get_song` reports gain and fades.
- **Known limits:** fades are straight lines; no crossfades between overlapping clips; no time stretch, reverse or slip editing inside a clip; the clipboard holds one clip and is not shared with other apps; the gain menu has fixed steps (the co-producer can set any value).

## ADR-0015: Plugin state in the song, and track freeze

- **Status:** Accepted (7 Dec 2026, increment 2 part E)
- **Plugin state:** `HostedPlugin` gains `saveState` and `loadState` (message thread). CLAP uses the `clap.state` extension; VST3, AU and LV2 use JUCE's `getStateInformation` / `setStateInformation`. Instruments and plugin effects keep the state as base64 text (`pluginState`) in the song; states over 64 MB are refused. The player applies a stored state only when it loads a plugin, never on later edits, so undo cannot reset a plugin's sound. Studio copies every plugin's state into the song before saving, before each autosave and before asking about unsaved changes, so a plugin tweak alone counts as an unsaved change (seen within the 30 s autosave interval, or at once when saving or quitting). Opening a song drops all cached plugins, so each loads with its own state; right after opening, the states are read back once as a baseline so opening never counts as a change. A damaged or rejected state loads the plugin with its defaults and says so.
- **Track freeze:** "Freeze track" in the track menu renders the track's pattern clips offline into one 32-bit float stereo WAV per mixer channel its instruments feed, through a transparent mixer: notes, instrument level and pan are baked in; the channel's fader, effects, sends and automation stay live. A frozen track plays these stems in place of its pattern clips (its audio clips play as before), and instruments that only frozen tracks use stop processing, waking for 10 s after any preview or live MIDI. Frozen playback matches live playback sample for sample (engine test).
- **Never stale:** the track stores a fingerprint of everything that shapes its sound (tempo, its pattern clips, their patterns, and the instruments' kind, preset, plugin file, level, pan, mute and channel). When the fingerprint no longer matches, or a stem file is missing, the track plays live and its header says "Changed, plays live" with "Refreeze track" in the menu. A plugin's own settings are deliberately not in the fingerprint, because some plugins save identical settings as different bytes after a reload, which would unfreeze tracks for no reason: refreeze after changing a plugin's sound.
- **Files:** stems live in the app data folder (`Music Studio/Freeze`, beside `Recovery`), out of the browser's library. Unfreezing keeps the files so undo can bring the freeze back. Song file stays version 3 (`pluginState`, `freeze` are written only when set).
- **Known limits:** freezing blocks the window while it renders (a progress dialog with cancel is planned; the engine already supports cancelling). No automatic clean-up of old stem files yet. Frozen audio stops at once when playback stops, while live instruments ring out. The co-producer reports frozen tracks but cannot freeze them.

## ADR-0016: MIDI recording, quantize and MIDI file import

- **Status:** Accepted (7 Dec 2026, increment 3 part A)
- **Capture:** the player keeps a lock-free capture FIFO (8192 events). While capture is on and the transport plays, every channel message from the live MIDI input is stamped with its song position in beats inside the audio callback (playhead plus its sample offset in the block), so timing does not depend on how often the UI looks. Live input still plays the selected instrument as before. The UI drains the FIFO on its timer while recording.
- **One record button:** Record now captures audio from the armed track's input and MIDI for the selected instrument at the same time. With no audio input but an instrument selected it records MIDI only, and it refuses only when neither is possible. Recorded MIDI is shifted back by the output latency the driver reports, like audio, and notes that cross the loop end are closed there.
- **Takes:** notes are paired from note on and off (velocity 0 counts as off; a repeated note on closes the open note; minimum length a 64th) and stored as a new pattern "Take N" on a new clip of the armed track (or a new track), covering whole bars from the first note. Takes longer than 16 bars are split into 16-bar patterns. Audio takes quieter than -60 dBFS are discarded with their file. One recording, audio and MIDI together, is one undo step.
- **Quantize:** `quantizeNotes` moves note starts towards the grid by a strength (100% or 50%), optionally ends too, and keeps lengths otherwise. The piano roll's Quantize button (and Q) uses the snap setting, a 16th when snap is off, on the selected notes or all of them. The co-producer gets a `quantize_notes` tool with straight and triplet grids.
- **MIDI files:** `.mid` and `.midi` files are imported from the browser (double-click or drag to the arrangement, placed at the bar under the drop), by dropping a file from the desktop, or with Ctrl+I. Each track and channel becomes its own instrument, pattern and track. Channel 10 maps General MIDI drums onto the built-in kit (kick, snare, clap, hats, toms), reusing the song's drum voices; other percussion is skipped and counted in the message. Melodic parts get a built-in synth (bass preset below C3 on average, keys otherwise). The file's tempo is used only when the arrangement is still empty. Limits: 8 MB and 32 parts; SMPTE-timed files are refused. A failed import changes nothing.
- **Known limits:** no live MIDI recording could be tested in CI or the cloud container (no audio or MIDI device): it is covered by an engine capture test and model tests and needs a hands-on check on a real machine. No MIDI input selection yet (all enabled inputs record), no CC or pitch bend recording (part D adds a CC lane), no tempo map import (only the first tempo), and MIDI export is not implemented.

## ADR-0017: Count-in, punch in and out, input monitoring

- **Status:** Accepted (7 Dec 2026, increment 3 part B)
- **Count-in:** 0, 1, 2 or 4 bars, chosen in the transport's recording options and remembered on this computer (app settings, not the song). It applies when recording starts from a stop. The engine plays metronome clicks (even with the metronome off) while the playhead waits; the song starts exactly at the playhead when the count-in ends. MIDI played during the count-in keeps its true position, so a pickup note lands before the start. Audio recorded during the count-in is trimmed off: the input file starts early (its start beat can be negative), and the clip starts at the playhead.
- **Punch:** one range for loop and punch, like the locators in many DAWs: the loop range on the ruler. With punch on, the ruler range turns the record colour and a take keeps only notes that start inside it (cut at the punch-out) and only audio inside it. Recording from a stop at or after the punch-in starts a bar before it (pre-roll). An audio take replaces the track's audio in its range (clips are cut at the edges; the removed audio stays on disk, and undo brings it back). MIDI punch adds a take clip and does not replace notes yet; with loop and punch both on, passes overlay. Part C (take lanes) replaces both behaviours.
- **Input monitoring:** per track, Off, When armed, or Always (track menu), saved in the song (`monitor`, written only when not off). The input is added to the track's mixer channel before its effects, so you hear it with the channel's EQ, compression and reverb. Muted tracks do not monitor; a channel shared by several monitoring tracks gets the input once. The track header shows a record-coloured dot and "Monitoring". Off by default, because speakers and a microphone can feed back.
- **Known limits:** no input channel selection (input 1, or 1 and 2 as stereo); no automatic low-latency mode; count-in and punch are not exercised with a real device in CI (engine tests cover clicks, timing and monitoring); the co-producer cannot change recording options.

## ADR-0018: Loop recording, take lanes and swipe comping

- **Status:** Accepted (7 Dec 2026, increment 3 part C)
- **Model:** a track holds take groups. A group is a range (the loop range it was recorded over), its takes (each take is a list of clips: an audio slice and/or a pattern clip) and a comp (non-overlapping segments, each naming the take that plays there). The track's playable clips for the group are built from the comp (`rebuildComp`) and carry `takeGroup` and `sourceTake`; they are replaced whenever the comp changes, so the comp is the thing to edit. Where two takes meet, audio pieces get 5 ms fades so a swap never clicks. Nothing changes in the engine: it plays clips as before.
- **Recording:** the engine counts loop wraps and stamps each captured MIDI event with its pass. When the loop wrapped during a recording, or punch was on, the recording becomes takes over the loop range: the continuous audio file is cut into one slice per pass (`slicePasses`, a pass shorter than a beat is dropped), and MIDI is split into one pattern per pass (`notesByPass`; events moved across a wrap by latency go to the right pass). Each pass with audio or notes is one take. Recording the same range again adds takes to the same group. The newest take plays everywhere at first. Audio takes replace plain audio in the range (undo restores it).
- **Take editor:** a fourth dock tab, Takes (F8), shows the selected track's group: a comp lane on top and one lane per take with its waveform or notes. Dragging across a take (snapped to the editor's grid, default a beat) makes that take play there; double-clicking a take's name uses it everywhere; right-click deletes a take; Flatten keeps the comp as ordinary clips. Every edit is one undo step. Double-clicking a comp piece in the arrangement opens the editor; comp pieces wear their take's colour, as in the editor, and the track header counts its takes.
- **Song file:** still version 3. A track may have `takeGroups` (range, takes with their clips, comp as `[from, to, takeIndex]`); comp pieces are not stored but rebuilt on load. Older versions ignore the new key and lose the takes but keep the song.
- **Known limits:** recording into takes is covered by model tests (pass slicing, MIDI passes, comp) but was not run with a real device here. Editing a comp piece directly in the arrangement is overwritten by the next comp change. Take patterns stay in the pattern list after their take is deleted. No audition of a single take yet. The co-producer does not edit takes.

## ADR-0019: MIDI controller lanes (CC and pitch bend)

- **Status:** Accepted (7 Dec 2026, increment 3 part D)
- **Model:** a pattern holds, per instrument, controller lanes keyed by number: 0 to 119 are MIDI CC numbers (120 to 127 are channel mode messages, not controllers) and 128 is pitch bend (`pitchBendLane`). A lane is a sorted list of points (beat inside the pattern, value 0 to 1); a value holds until the next point, as MIDI controllers do, rather than ramping like mixer automation. Lanes belong to the pattern, not the track, because a CC move belongs with the notes it shapes: every clip of the pattern, takes and copies included, plays it. Helpers live in `model/Controls.h` (names, defaults, MIDI conversion, line drawing, range replace, thinning).
- **Playback:** the player turns points into CC (0xB0) and pitch bend (0xE0, 14 bits) events beside the notes. At equal positions the order is note-offs, controllers, note-ons, so a pedal or bend applies to the note that starts with it. Starting playback anywhere, seeking and every loop wrap chase each lane: the instrument gets the value in force at that position, or the lane's default (pitch bend and pan centre, volume 100, expression full, resonance and brightness centre, others 0). Stopping returns lanes to their defaults so previews are not left bent. A clip that starts part-way into its pattern starts with the value in force there. Hosted plugins get the messages as they are.
- **Built-in synth:** responds to mod wheel (vibrato up to half a semitone), volume (relative to 100) and expression, pan (balance), sustain pedal, resonance (CC 71), brightness (CC 74, filter cutoff), pitch bend (2 semitones each way) and reset all controllers. Gain changes glide over about 10 ms so moves never click. With no lanes it sounds exactly as before (tested). Drum voices ignore controllers.
- **Editing:** the lane under the piano roll switches between Velocity and a controller (a chooser in the header: the common controllers by name, any other CC in a submenu; lanes with data say "in use"). Drag to draw on the snap grid (a 32nd with snap off), Shift-drag for a straight line, right-drag to erase. Switch controllers (CC 64 to 69) draw only on or off. A readout shows the value as you draw or hover (pitch bend in semitones). Drawing stays inside the pattern. Each stroke is one undo step and repeats are thinned when it ends.
- **Recording and import:** CC and pitch bend played while recording are kept with the take (in its patterns, with the value in force when each pattern starts), loop passes included. Standard MIDI files import their controllers too (not on drum channels).
- **Song file:** still version 3. A pattern may have `controls`: instrument id, then lane number, then `[[beat, value], ...]`. Empty lanes are not saved; bad lanes and values are dropped or clamped on load. Older versions ignore the key and lose the lanes but keep the song. The freeze signature covers lanes, so a frozen track falls back to live when they change.
- **Known limits:** controller moves recorded with no notes in the same take are not kept yet (a take is made from notes). Lanes cannot yet be copied between patterns or instruments on their own, and points cannot be selected and moved; you redraw. Aftertouch and NRPN are not covered. The co-producer cannot edit lanes yet. Live recording of controllers was not run with a real device here; recording, import, playback and chase are covered by tests.

## ADR-0020: Export formats, stems, normalizing and the Release Check

- **Status:** Accepted (7 Dec 2026, increment 4 part A)
- **Module:** `ms_export` (`src/app/Export.h`) renders offline through a private `ProjectPlayer` from a copy of the song, so playback and editing are untouched; the dialog runs it on a background thread and can cancel. Writes go to a temporary file first. The CLI `--render` and the old WAV path use the same code.
- **Formats:** WAV 16, 24 or 32-bit float; FLAC 16 or 24-bit; Ogg Vorbis (JUCE's bundled encoders, BSD-style licences); MP3 at 320 kbps CBR by running the LAME encoder as a separate program when it is installed (found on PATH or the usual install folders, absolute paths only). We do not bundle LAME (LGPL), which keeps the licence choice open (ADR-0001). Without LAME the MP3 option is disabled and says why.
- **Dither:** TPDF, one LSB either side, for 16 and 24-bit integer output, with a fixed seed so the same song exports the same bytes.
- **Normalizing:** two passes (measure, then write). Peak: to the target's true-peak ceiling. Loudness: to the target LUFS, but never past the ceiling; there is no hidden limiter, so when the peaks stop it the report says so and suggests a master limiter.
- **Stems:** each unmuted track with clips, soloed through the same mixer and master, with the mix's normalizing gain so the stems add up to the mix.
- **Release Check:** integrated loudness, short-term and momentary maxima (full windows only), true peak (4x oversampled estimate), sample peak and clipped samples, compared with a target in plain words. Targets: Streaming -14 LUFS / -1 dBTP (Spotify's published guidance), Apple Music -16 LUFS / -1 dBTP, Loud master -9 LUFS / -1 dBTP. These are reference levels, not rules.
- **Known limits:** no sample-rate conversion of audio files beyond what the player already does, no metadata tags yet, no MP3 encoder of our own. Export of the selected time range only (no region list).

## ADR-0021: Audio clip editor that never changes a recording

- **Status:** Accepted (7 Dec 2026, increment 4 part B)
- **What:** an Audio tab in the dock (F5, or double-click an audio clip, or its menu's Edit audio) shows the clip's sound as a large waveform. Drag to select; Cut, Copy, Paste, Delete, Silence, Crop, Fade in and Fade out (smooth, linear, fast or slow curve), Normalize (peak to 0, -1, -3, -6 or -12 dB), Gain (+6 to -12 dB), Reverse and Invert polarity. Ctrl+X, C, V, A, Delete and Escape work while the editor has focus. A plain click moves the song playhead there.
- **Decision: edits write new files.** Every edit reads the clip's file, applies the change in memory (`ms_audioedit`, `src/app/AudioEdit.h`, pure and unit tested) and writes the result as a 32-bit float WAV to `<song> Audio/Edits/` (or `Music Studio/Recordings/Edits/` before the song is saved). The clip then points at the new file. The original is never touched, so Undo (which restores the clip) always brings back the exact sound, other clips that share the file keep theirs, and a crash mid-write cannot damage a recording.
- **Clip window:** the editor works on the part of the file the clip plays. Ranges are clamped to it. Delete and Paste change the clip's length (later audio moves); Crop moves the clip's offset into the file; the others keep the timing. Clip fades and clip gain stay non-destructive on top.
- **Paste between files:** pasted audio is resampled (linear) to the target file's rate; a mono file pasted with stereo audio becomes stereo.
- **Comp pieces:** clips built from a take comp are rebuilt from the takes, so they cannot be edited; the editor says to flatten first.
- **Alternative rejected:** a non-destructive edit list replayed at playback. It keeps files small but makes playback, freeze, export and the take system all understand edits. New files are simpler and cost disk space only.
- **Known limits:** edits run on the message thread (a few hundred milliseconds for a long take); one clipboard; no spectral view, no time stretch or pitch shift; old edit files are not cleaned up automatically (a later "Clean up unused audio" command).

## ADR-0022: General MIDI sound set from a SoundFont

- **Status:** Accepted (7 Dec 2026, increment 4 part C)
- **What:** a new instrument kind, `soundfont`: one General MIDI sound (bank 0, programs 1 to 128) or drum kit (bank 128: Standard, Room, Power, Electronic, TR-808, Jazz, Brush, Orchestra, SFX) played from a SoundFont 2 bank. Add one from the rack's Instrument menu (General MIDI sounds, by family), from the browser (favourites, or every sound and kit when searching), or by asking the co-producer (`add_instrument` type `gm` with a sound name or number, or `gm_drums` with a kit). Change it from the instrument's menu (Sound); any other `.sf2` file can be chosen per instrument. Imported MIDI files now use the program each part asks for, and channel 10 plays a kit with every percussion note kept. The piano roll names the drums on a kit's rows.
- **Player:** TinySoundFont 0.9 (MIT, single header, vendored in `third_party/tinysoundfont`). Each bank is read once (through JUCE, so non-ASCII paths work) and shared; every instrument plays a private copy with its own voices that shares the samples. Voices (96) and the channel are allocated in `prepare()`, so the audio thread never allocates. Notes, CC 7/10/11/64 and pitch bend work; bank select is ignored so a file cannot change the sound under the song. A missing bank is reported like a missing plugin and the instrument stays silent.
- **Sound set:** GeneralUser GS 2.0.3 by S. Christian Collins (261 presets, 13 kits, 32 MB), downloaded at configure time from the author's own repository, pinned to a commit and checked by SHA-256 (`cmake/Sounds.cmake`), and copied next to the app (`Sounds/`, inside the bundle on macOS) with its licence. Not stored in this repository. Its licence allows use in software projects and commercial music; it also says the origin of some samples cannot be fully confirmed. That is recorded in the dependency register and must be reviewed before a commercial release (ADR-0001).
- **Lookup order:** `$MS_SOUNDFONT`, the bundled copy, then the first `.sf2` in `Music/Music Studio/Sounds`. Build with `-DMS_GM_SOUNDS=OFF` to skip the download.
- **Alternatives rejected:** our own SoundFont player now (weeks of work for the same result; can replace TinySoundFont later behind `SoundFontInstrument`); FluidSynth (LGPL, a shared library to ship); synthesising 128 sounds in code (would not sound like the instruments they name).
- **Known limits:** TinySoundFont does not run SoundFont modulators or the chorus and reverb sends, so some GeneralUser presets sound plainer than in a full SF2 player; use the mixer's reverb and chorus. Mod wheel vibrato is not applied to GM sounds.

## ADR-0023: Live looper

- **Status:** Accepted (7 Dec 2026, increment 5 part A)
- **What:** a Looper dock tab (F4) with 16 pads. Click an empty pad to record a loop from the audio input (1 to 16 bars, from the next bar); click a full pad to start or stop it; Shift+click to overdub a new layer from the loop's start. Keys 1 to 8 and Q to I press the pads while the tab has focus. Pads can also hold audio files (drop from the browser or the desktop, or Load audio file), get a name, a level and a mixer channel, and be copied into the arrangement as a new track with the loop repeated over the loop range. The co-producer can name, level, route, resize and clear pads (`set_looper`, `set_looper_pad`) but never records or launches them.
- **Timing:** pads follow a looper clock that starts on the song's bar grid when the transport starts and then runs on through arrangement loops and seeks, so pads keep time whatever the playhead does. Launch and stop wait for the next bar, the next beat or happen at once (song setting). A pad's length is in beats; a file that does not fit is stretched (varispeed, linear interpolation), so loops follow tempo changes.
- **Recording:** the message thread allocates the whole buffer (latency plus loop) and hands it to the audio thread through one atomic pointer; the audio thread starts on the bar (or on the pad's loop start for an overdub, with the old loop already laid into the buffer), writes the input, and keeps going for the reported input plus output latency so that part can be dropped. At the loop end the pad plays the new audio straight from that buffer while the latency tail fills; the message thread then writes a 32-bit float WAV to `<song> Audio/Looper` (or `Music/Music Studio/Recordings/Looper`), puts it on the pad as one undo step, and only then releases the buffer, so there is no gap. Stopping the transport drops a recording still capturing. No locks or allocation on the audio thread.
- **Song file:** optional `looper` key (record bars, launch setting, pads by index with name, file, length in beats, gain, channel). Format version stays 3: older builds ignore the key.
- **Alternatives rejected:** recording through the existing track recorder (writes to disk on a background thread with no bar-accurate start or seamless hand-over); loops tied to song positions (they would jump at every arrangement loop or seek).
- **Known limits:** one recording at a time; a tempo change during a recording is not followed; stopping the transport stops every pad; loops copied to the arrangement play at the file's speed, so they are rendered to the song tempo first and do not follow later tempo changes; no MIDI pads (audio only); recorded loops are not cleaned up when a pad is cleared.

## ADR-0024: Sheet music view

- **Status:** Accepted (7 Dec 2026, increment 5 part B)
- **What:** a Score dock tab (F3) that shows the selected instrument's notes as piano sheet music on a grand staff: from the selected pattern, or everywhere the instrument plays in the song (pattern clips repeated and trimmed as playback does, with a moving playhead). Clefs, key and time signatures, note values from sixteenths to whole notes with dots, ties across beats and bar lines, rests, beams within each beat, flags, ledger lines and accidentals (once per bar, cancelled with naturals). The key is detected from the notes or chosen; notes split between the staves at middle C, G3 or C5, or all on one staff. Save image writes a black-on-white PNG for printing.
- **Model:** `ms::model::notation` (pure C++, tested): key detection with the Krumhansl-Kessler profiles (duration weighted), spelling for the key (minor keys write the raised leading note on the seventh letter), staff positions, and the layout of notes into bars and written values. The view only draws what the layout returns.
- **Glyphs:** the Bravura font (SMuFL, Steinberg, SIL OFL 1.1), embedded with the other UI fonts. Its size is calibrated at runtime on the black notehead, which SMuFL makes one staff space tall.
- **Alternatives rejected:** drawing clefs and noteheads as our own paths (looks amateur next to engraved music); MusicXML export to another program as the only score (needs another app to see anything); a GPL engraving library such as LilyPond or Verovio (licence and size).
- **Known limits:** one voice per staff (a note cut by a later note on the same staff ends there), no tuplets (notes snap to sixteenths), no clashing-second offsets in chords, no dynamics or articulations, compound metres such as 6/8 are grouped in quarter beats, drum kits are not notated, no PDF (PNG only), read-only (edit notes in the piano roll).

## ADR-0025: Piano hand split, chord symbols and note analysis

- **Status:** Accepted (7 Dec 2026, increment 5 part C)
- **What:** the Score tab can split notes between the hands automatically ("Hands: automatic", the default) instead of at a fixed key, and can write chord symbols above the staff per bar or per beat. The rack instrument menu gains "Split into left and right hands", which moves the left-hand notes to a new instrument "<name> left hand" (one undo step). The co-producer gains `analyze_notes` (read-only: key, range, average velocity, density, hand counts, chords) and `split_hands`, and `describe_song` reports the detected key.
- **Model:** `ms::model::analysis` (pure C++, tested). Hand split is a Viterbi pass over note onsets that chooses a split point per onset with soft costs: hand span (strong above an octave, near-impossible above 16 semitones), more than five notes in one hand, register (right hand below F3, left hand above G4), crossing and movement. Soft costs mean an unplayable chord still gets the best split, never a failure. Chord detection scores triads and seventh chords against duration-weighted pitch classes, with penalties for missing tones and extensions and a bonus when the root is in the bass; names are spelled in the detected key, with slash chords for inversions. Weak windows (strength below 0.6) and repeats are not written.
- **Alternatives rejected:** a fixed split note only (breaks on any left-hand melody or wide right-hand voicing); a trained model (needs data and a runtime we do not ship); sending notes to the co-producer to analyse (network, and slower than local maths).
- **Known limits:** two hands only (no third staff), no fingering, chord detection knows triads, sixths, sevenths and sus chords, not altered or polychords; analysis ignores drum kits.

## ADR-0026: CI minutes budget

- **Status:** Accepted (7 Dec 2026, after the 3,000 included minutes ran out)
- **Why:** GitHub bills hosted runners per OS: Linux x1, Windows x2, macOS x10. One full build was about 90 billed minutes, and every pull request built twice (the PR and the merge to main), so roughly 17 pull requests used the whole monthly allowance.
- **What:** pull requests and pushes to `main` build and test on Linux only. The full Linux + Windows + macOS build, with the downloadable app packages, runs on demand (Actions > CI > Run workflow) or for a `v*` tag, once per increment. Documentation-only changes do not build. A compiler cache (ccache, restored across runs) skips unchanged files, JUCE above all, on Linux and macOS. Pull requests are merged in batches, each batch checked once on all three systems.
- **Known limits:** a Windows- or Mac-only break is found at the batch build, not on the pull request that caused it; the planning job adds one billed minute per run.
- **Update (7 Dec 2026):** the owner made the repository public, so standard hosted runners are free. Pull requests, `main` and tags build all three systems again; the planning job, path filters and compiler cache stay because they still save time. If the repository goes private again, restore the Linux-only rule for pull requests and `main`.

## ADR-0027: Source published for viewing only, all rights reserved

- **Status:** Superseded by ADR-0054 (9 Dec 2026). Accepted 7 Dec 2026, owner's decision when the repository was made public.
- **What:** the repository is public so the code can be read. `LICENSE` reserves all rights: viewing is allowed; copying, modifying, distributing and commercial use need written permission. GitHub's Terms of Service still let GitHub users view and fork a public repository on GitHub; a fork gets no other rights. Third-party code keeps its own licence (register below).
- **Relation to ADR-0001:** this settles the licence of our own source. The licence for distributing the app itself still depends on the JUCE and ASIO decisions below; ADR-0001's rule (no distribution beyond the developer's machines and CI) stays until those are made.
- **Consequences for dependencies:**
  - JUCE 8 is AGPLv3 or the JUCE 8 EULA. A closed, all-rights-reserved app cannot use the AGPLv3 route, so any app build given to other people needs a JUCE licence (the free Starter tier covers up to USD 20,000 a year of revenue or funding; paid tiers above). Builds attached to CI runs of a public repository can be downloaded by any signed-in GitHub user, so they count as distribution.
  - Tracktion Engine (GPLv3 or commercial) is not used; adding it would now need its commercial licence.
  - ASIO stays disabled (`JUCE_ASIO=0`): the Steinberg ASIO SDK is GPLv3 or a proprietary Steinberg licence.
  - MIT (TinySoundFont, CLAP headers, VST3 SDK), ISC (LV2), BSL-1.0 (Catch2, tests only) and SIL OFL 1.1 (fonts) allow a closed app; their notices must ship with it.
  - GeneralUser GS allows use in software, including commercial; its sample-origin caveat still needs review before a commercial release.

## ADR-0028: Song markers, recent songs and MIDI panic

- **Status:** Accepted (7 Dec 2026, increment 6 part A)
- **Markers:** named places in the song (`Project::markers`, sorted by beat, at most 256), saved under an optional `markers` key (format version stays 3). In the ruler: double-click to add one on the bar, right-click for Add here / at the playhead, drag a flag to move it (snaps unless Alt), click to jump, double-click to rename, right-click to rename, delete or loop to the next marker. Keys: Ctrl+M adds at the playhead, Ctrl+1..9 jump to markers 1 to 9, [ and ] go to the previous and next marker. The co-producer reads markers in `get_song` and edits them with `set_marker`. The demo song has Intro and Verse markers.
- **Recent songs:** the Open button lists the last ten songs opened or saved (kept in the app settings; missing files are hidden) with Clear recent songs; Ctrl+O still opens the file picker.
- **MIDI panic:** Ctrl+., or pressing Stop while stopped, sends sustain off, all sound off, all notes off and pitch bend centre to every instrument (plugins on all 16 channels) on the next audio block, without stopping the transport.
- **Alternatives rejected:** markers as clips on a marker track (heavier, and a track can be deleted by mistake); JUCE's RecentlyOpenedFilesList (needs the juce_gui_extra module only for this).
- **Known limits:** no tempo or time-signature changes at markers (single tempo); markers do not move with ripple edits.

## ADR-0029: Menu bar, session logs and audio engine switch

- **Status:** Accepted (7 Dec 2026, increment 6 part B)
- **Menu bar:** File (new, open, open recent, save, save as, import audio, import MIDI, export, quit), Edit (undo, redo, split, delete, add marker, split piano hands, audio and MIDI settings), View (browser, co-producer, every dock view, larger dock, look), Transport (play, stop, record, start, markers, loop, metronome, MIDI panic, audio engine on) and Help (about, keyboard shortcuts, show log files). On macOS it is the system menu bar with About in the app menu; on Windows and Linux it is a 26 px bar above the transport, drawn with the look's tokens. Menu items show the same shortcuts the keyboard uses. New keys: Ctrl+Shift+P (MIDI panic, as well as Ctrl+.), Ctrl+Shift+I (import audio), Ctrl+Q (quit with the save prompt).
- **Logs:** every start moves `Music Studio.log` to `Music Studio.prev.log` and starts a new log, so two sessions are always kept. The folder is `Logs` next to the app for a portable copy (a writable app folder with a file named `portable`), else `~/Library/Logs/Music Studio` on macOS and the per-user app-data folder elsewhere. Status messages (file names, never song or file contents, never keys) are logged. A crash writes `Music Studio-crash.txt` (time, version, OS, CPU, stack) and on Windows a minidump `Music Studio-crash.dmp`.
- **Audio engine switch:** Transport > Audio engine on closes the audio device (stopping playback and finishing a recording first) so another app can use it, even in exclusive mode, and reopens the last device without a restart.
- **Alternatives rejected:** JUCE's ApplicationCommandManager (more machinery than this app needs; one `perform` function serves the menu and tests); a third-party crash reporter (network and dependencies).
- **Known limits:** no minidump on macOS or Linux (the system crash reporter covers them); the menu is in English only.

## ADR-0030: Arrangement edit tools, ranges, ripple and multi-clip editing

- **Status:** Accepted (7 Dec 2026, increment 6 part C)
- **Tools** (toolbar, Edit > Tool, keys 1 to 5 while the timeline has focus): Smart (move, trim, fades, gain; Ctrl or Shift-click adds clips to the selection, dragging one moves the whole selection in time), Range (drag across tracks to select a time span, Alt for no snap), Razor (click cuts a clip, Shift-click cuts every track at that point, Alt for no snap), Pen (drag on an empty lane to draw a new empty MIDI clip of that length), Eraser (click or drag over clips to delete them, one undo step per stroke).
- **Range commands:** S splits at both edges; Ctrl+C copies the clip parts inside; Ctrl+V pastes them at the playhead on the range's tracks, replacing what is there for the copied length; Ctrl+X cuts; Delete leaves a gap; Shift+Delete (or Delete with ripple on) closes it; Esc clears; right-click offers loop or punch over the range. Clips selection: Ctrl+A, Edit > Select clips after the playhead, Ctrl+C/X/V keep spacing across tracks, Ctrl+D duplicates after the selection.
- **Ripple editing** (toolbar toggle and Edit menu): deleting clips or a range moves later clips on the same tracks earlier by the removed length. Other tracks and markers stay.
- **Nudge:** Left and Right move the selected clips by one grid step, with Ctrl (Cmd) by a quarter step; with no clip selected they move the range.
- **Model:** `ms::model::editing` (pure, tested): trim, split at edges, copy, erase with ripple, paste with replace, copy whole clips, remove with ripple, nudge (stops at zero), duplicate, selection helpers.
- **Alternatives rejected:** a separate razor-edit mode like some DAWs (the range tool covers it); ripple across all tracks (moves material the user did not touch).
- **Known limits:** comp pieces (clips built from takes) are skipped by these tools: edit their takes. Automation does not move with ripple. Clip colour, slip editing, loop-extending edges and crossfade shapes: ADR-0031.

## ADR-0031: Clip edges, slip, looping audio, fade shapes, crossfades, clip colour and gain handle

- **Status:** Accepted (7 Dec 2026, increment 6 part C2)
- **Gestures (Smart tool):** both clip edges trim; the left edge moves the audio or pattern offset so what plays under the clip stays put. A plain audio clip cannot be trimmed past either end of its file. Ctrl (Cmd) on the right edge turns on looping and extends the clip, repeating the file on time. Alt-drag slips the contents under fixed edges (free of the grid; looping clips and pattern clips wrap). Ctrl (Cmd)-drag on a clip leaves a copy behind (the whole selection when the clip is part of it); a Ctrl (Cmd)-click without a drag adds or removes the clip from the selection on mouse-up. This replaces the old Alt-drag copy, so Alt means "slip" in the arrangement as it does in most DAWs. The gain readout in an audio clip's title bar (shown on selected clips and on clips not at 0 dB) drags up and down at 0.25 dB per pixel (Shift 0.05 dB), from -48 dB to +12 dB; a double-click resets it to 0 dB.
- **Clip fields** (saved as optional keys, so song format version stays 3 and older files load with defaults): `loop` (audio), `fadeInShape` and `fadeOutShape` (linear, fast, slow, s-curve), `crossfade` (audio, default on), `colour` (ARGB, 0 = pattern or track colour). Clip menu: fade-in and fade-out shape, Loop file, Crossfade overlaps, Clip colour (palette or default; applies to the selection).
- **Automatic crossfades:** where an audio clip starts inside another on the same track and runs past its end, the earlier clip fades out and the later one fades in over the overlap with equal-power curves, on top of any drawn fades. Either clip turning `crossfade` off leaves a plain sum. Computed when the player takes its snapshot (`model::editing::autoCrossfades`), so nothing is stored and editing never leaves stale fades behind.
- **Loops from the browser:** a dropped audio file starts as a looping clip when its WAV ACID chunk says it is a loop (not one-shot) or its name contains "loop". Sampler-chunk loop points are ignored: instrument samples carry them for sustain.
- **Command line:** the app opens a `.mssong` file given as an argument (also how the OS opens a double-clicked song once file associations ship with the installers).
- **Co-producer:** `edit_audio_clips` takes `fade_shape`, `loop` and `crossfade`; `get_song` reports them.
- **Alternatives rejected:** storing crossfades as fades on the clips (they go stale when clips move); time-stretching loops to the song tempo (needs a stretch engine: a later increment).
- **Known limits:** looping repeats the whole file from its start, not a chosen loop region; loops do not follow tempo changes; slipping a non-looping clip is limited to the file's length.

## ADR-0032: Track types, folders, bounce to audio and the new-song template

- **Status:** Accepted (7 Dec 2026, increment 6 part D)
- **Track kinds:** audio, MIDI, bus and folder (`model::TrackKind`, saved as `kind`). Each header shows a badge. Audio and MIDI tracks hold clips; the kind follows the clips (an empty audio track that receives a pattern clip becomes MIDI and the other way round), so nothing refuses a drop the user expects to work. A bus track stands for a bus mixer channel (Add bus creates the channel too) and holds automation and routing only. Songs without `kind` get it from their clips on load.
- **Folders:** a track's `folder` names its folder track; folders nest. Folder mute and solo reach every track inside, a soloed member alone still works. Collapse hides the members' rows (the folder row then shows a summary of their clips). Members stay right under their folder in the track list, so a folder moves as one block. Joining: drag a header under an open folder, or Move to folder in the track menu; Root level takes it out. Deleting a folder moves its tracks up one level with their clips. Bad links in a file (not a folder, or circular) are dropped on load.
- **Adding and removing:** Edit menu (Add audio track Ctrl+T, Add MIDI track Ctrl+Shift+T, Add bus, Add folder, Remove selected track) and the blank-lane menu (Add track submenu). New tracks go after the selected track, inside its folder. Removal is one undo step.
- **Bounce to audio:** renders the track's pattern clips with the freeze renderer (instrument level and pan, pre-channel) into "<song> Audio/Bounces", puts each rendered channel on a new audio track under the original on the same mixer channel (so the channel's effects still apply), and mutes the original so the two do not double. One undo step.
- **New song:** four empty audio tracks at 120 BPM in 4/4, plus the starter instruments and an empty pattern.
- **Alternatives rejected:** strict track kinds that refuse the other clip type (surprising when dragging between tracks); folders as a separate list beside tracks (two orders to keep in step); bouncing through the master bus (would print the master effects twice).
- **Known limits:** the range tool spans hidden rows inside a collapsed folder; mixer strips are per channel, not per track, so a folder has no strip of its own.

## ADR-0033: Tempo map

- **Status:** Accepted (7 Dec 2026, increment 6 part D2)
- **Model:** the song's `bpm` holds from beat 0 until the first `TempoPoint{beat, bpm}`; each point holds until the next (step changes, no ramps). Points sit after beat 0, stay sorted, at most 256, bpm clamped to 20..999. All beat to time maths goes through `model::tempo` (`at`, `secondsAt`, `beatAt`, `nextChangeAfter`) and the Project helpers `tempoAt`, `secondsAt`, `beatAt`, `secondsBetween`, `beatsForSeconds`. Saved as `tempoPoints` only when there are any, so older songs are unchanged.
- **Engine:** the player cuts each block at the next tempo point, so beats advance at the right rate on both sides of a change. Audio clips play by elapsed seconds from their start (`startSeconds`), so audio is not stretched; a clip's length in beats is worked out from the tempo map when it is recorded, imported, bounced or trimmed. Metronome, MIDI, automation and tempo-synced effects follow the tempo at the playhead.
- **UI:** a TEMPO strip under the ruler. Double-click empty space to add a change (asks for the bpm), double-click a pill to change it, drag to move (snapped, Alt for free), right-click for Change, Remove, Add here. The transport clock shows real time through the map. One undo step per edit.
- **Alternatives rejected:** a tempo automation lane with ramps (more work for each clip conversion, little gain for songwriting); time-stretching audio to follow tempo changes (needs a stretcher; may come later as an opt-in clip setting).
- **Known limits:** loop-recorded takes assume the tempo at the loop start; waveform drawing uses the tempo at the clip start; the looper and the step sequencer preview run at the song's base bpm. MIDI file import brings in the file's tempo changes only when it also adopts the file's tempo (empty arrangement); otherwise the song's tempo map is kept.

## ADR-0034: Recording options: count-in beats, punch rolls, offset, live preview

- **Status:** Accepted (7 Dec 2026, increment 6 part E)
- **Count-in:** off, 1 beat, 2 beats, 1 bar, 2 bars or 4 bars (`model::CountIn`); bars follow the time signature. Saved in the app settings as `countIn` (the old `countInBars` setting is read once).
- **Punch:** Loop and Punch exclude each other, so the transport plays straight through the punch range: turning one on turns the other off. Recording from a stop starts the pre-roll (0 to 4 bars, default 1) before the punch-in; after the punch-out the post-roll (0 to 4 bars, default 0) plays and recording stops by itself. The punch take still replaces audio inside the range and stays a take, so the earlier recording is kept.
- **Recording offset:** milliseconds (-500..500) added to the driver's reported round trip. Positive moves new audio earlier (more of the file's start is skipped); a negative total moves the clip later instead (`model::placeRecordedAudio`). MIDI keeps its own output-latency shift.
- **Loop in and out:** I and O set the loop (and punch) range ends at the playhead; the other end moves when the range would be empty.
- **Live preview:** while recording, the track shows the input peak per UI tick as a waveform and played notes as dashes; when a loop wraps, the pass just played stays faint behind the new one.
- **Takes:** stopping part way through the last loop pass keeps the last full pass playing (the short pass is still a take). Delete unused takes removes every take the comp never plays.
- **Monitoring:** unchanged (off, auto when armed, always), now labelled Auto.
- **Alternatives rejected:** punch inside a looping range (two meanings for one range); offsets in samples (the user thinks in milliseconds and sample rates change).
- **Known limits:** the live waveform follows the meter's peak per tick (about 30 per second), not the file; the post-roll stop is checked on the UI timer, so it can run a few milliseconds long; the live preview was not checked on screen here, because the test machine has no audio device.

## ADR-0035: Piano roll tools: transforms, triplet snap, musical typing, step record

- **Status:** Accepted (7 Dec 2026, increment 6 part F)
- **Transforms** live in `model::notes` (NoteTools.h), pure functions on a note list and a set of ids (all notes when none is selected), so they are tested without the UI: transpose (refuses the whole move if any note would leave 0..127, so chords keep their shape), reverse (mirror inside the covered span), legato (to the next later start, chords end together), swing (offbeats of the snap move to 55..75% of their pair; downbeats and order stay), humanize (bounded random start and velocity nudges, seeded). Each is one undo step.
- **Snap:** 1/32, 1/16 triplet, 1/16, 1/8 triplet, 1/8, 1/4 triplet, beat, 1/2, bar and off, shared by the arrangement, piano roll and takes. New enum values are appended so stored numbers keep their meaning; menus list them in musical order. The piano roll draws the snap's own lines when they are at least 6 px apart.
- **Note menu:** right-click without dragging opens it (add note here, paste here, copy, cut, duplicate, delete, select all, quantize, swing, transforms, other instruments' ghost notes); right-drag still erases. Ctrl+C, Ctrl+X, Ctrl+V work on notes; paste goes to the last click.
- **Musical typing:** with the keys button on, A S D F G H J K L ; ' play white keys and W E T Y U O P black keys from C4; Z and X shift the octave. Notes go into the engine's live MIDI queue, as from a device, so they also record. While it is on the piano roll takes those letter keys; other shortcuts work as usual.
- **Step record:** the player keeps every live note-on in a small FIFO while tapping is on, playing or not (`ProjectPlayer::setNoteTap`). The piano roll writes what arrives in one 25 ms poll as one step (a chord) at the red cursor with the snap's length and the played velocity, then moves the cursor on. Click places the cursor; Left and Right move it.
- **Also fixed:** captured live MIDI used the base tempo for its in-block position; it now uses the tempo at the playhead (ADR-0033).
- **Alternatives rejected:** a separate MIDI channel model with 16 channels per clip (our patterns already hold one note list per instrument, and the ghost notes show the others); transforms as UI-only code (untestable).
- **Known limits:** musical typing and step record could not be heard or checked on screen here, because the test machine has no audio device (the tap is covered by an engine test).

## ADR-0036: Program changes and the MIDI channel to plugins

- **Status:** Accepted (7 Dec 2026, increment 6 part F2)
- **Program lane:** program changes are a controller lane (`model::programLane` = 129, value = program / 127) beside CC and pitch bend, so they reuse drawing, recording, import, chasing and saving. The piano roll offers it as "Program change" and shows the General MIDI name of each value.
- **Follow:** `Instrument::followProgramChanges` (default on, saved as `followPrograms` only when off). When on, the player sends the lane as 0xC0 messages; SoundFont instruments switch preset (kits stay kits), plugins get the message. Playing from the middle chases the program in force, and before the first change the instrument's own program. When off, the lane is ignored and the chosen sound stays.
- **MIDI import:** the program before a part's first note picks the instrument's sound (as before); later program changes become the part's program lane.
- **MIDI channel:** `Instrument::midiChannel` (1..16, saved only when not 1). Plugin instruments get every channel message moved to that channel, using a scratch buffer sized at prepare (no allocation on the audio thread). Built-in instruments ignore channels. The choice is in the instrument's menu in the rack rather than on the mixer strip, because our strips are mixer channels, not instruments.
- **Alternatives rejected:** a separate program-change event list per pattern (a second editing path); per-note channels (patterns already hold one note list per instrument).
- **Known limits:** the channel move was not checked with a channel-aware plugin here (no such plugin on the test machine); the step-record tap and capture ignore the incoming channel.

## ADR-0037: Looper performance tools

- **Status:** Accepted (7 Dec 2026, increment 6 part G)
- **Groups and one-shots:** a pad can join group A to D (`LooperPad::group`); starting one member stops the others at the same instant. A one-shot pad (`oneShot`) plays its loop once and stops itself at the loop end.
- **Launch:** besides next bar, next beat and at once, "Loop start" waits for the start of the longest playing loop (a bar when none plays). A press up to 80 ms after a launch point (`lateTapGraceSeconds`) still counts for that point: the pad starts in phase, a few milliseconds into its loop, instead of waiting a whole bar.
- **Recording:** "Free" record length runs until the pad is pressed again and closes on the next bar. With "First loop sets the tempo", the first loop (all pads empty) starts at once, closes where you press, and sets the song tempo from its length: the fewest bars (1, 2, 4, 8, 16) that give 80 BPM or more. The playing pad keeps its place in time across the tempo change (`looperKeepTimeOnTempoChange`). When the transport was stopped, a new loop waits for the song's count-in setting. Loop recordings use the recording offset from ADR-0034 (negative totals clamp to 0).
- **Layers:** each overdub pushes the pad's previous file onto `undoLayers` (32 kept). Undo Layer and Redo Layer (pad menu, or Ctrl+Z / Ctrl+Y with the looper focused on the last pad pressed) swap files, each one song undo step. With no layer to undo, Ctrl+Z falls through to the song's undo.
- **Performance capture:** the player reports every pad start and stop on the looper clock (a straight timeline from where the transport started). When the transport stops, `commitLooperPerformance` writes one track per pad that sounded, with a looping clip over each window, in phase, using the file that played (split where an overdub or new take changed it). It is one undo step and can be turned off in the looper options. Pad audio is fitted to the song tempo first, as "Copy to the arrangement" already did.
- **Bank and keys:** 8 or 16 pads shown (`bankSize`; hidden pads keep their loops and keep playing). Keys 1 to 9 and 0 press pads 1 to 10, Q to Y pads 11 to 16, Shift+number overdubs, Esc stops all pads and cancels a recording, Space stays the transport.
- **Hear Input:** sends the audio input to the master while on (not doubled when a master-routed track already monitors it). The looper header shows an input meter under the button whether or not it is on.
- **Song file:** new optional keys `bankSize`, `hearInput`, `capturePerformance`, `firstLoopSetsTempo`, quantize `"loop"`, `recordBars` 0, and per pad `group`, `oneShot`, `undoLayers`, `redoLayers`. Old files load with today's behaviour. The co-producer's `set_looper` and `set_looper_pad` tools cover the new settings.
- **Alternatives rejected:** recording the performance as audio (doubles disk use and loses the pad files); a separate looper tempo (the looper stays on the song clock, so captured tracks line up).
- **Known limits:** the free-tempo first loop is timed to the block (a few milliseconds at usual buffer sizes); a tempo map is not followed by captured clips (they are fitted to the base tempo); nothing here was heard on a real audio device (no device on the build machine): the engine behaviour is covered by tests, the view was checked on screen.

## ADR-0038: Editing and printing the score

- **Status:** Accepted (7 Dec 2026, increment 6 part H)
- **Selecting notes:** clicking a note head in the Score tab selects it (Shift adds, a click on empty paper clears, Esc clears). The layout keeps where every drawn note came from (`Pitch::source`, `NoteOrigin` from `arrangedNotes`), so an edit reaches the pattern note itself. A pattern used by several clips is edited once (origins are de-duplicated), so every linked copy changes, as in the piano roll.
- **Accidentals:** Sharp, Flat and Natural move the selected notes (`applyAccidental`): sharp raises a semitone, flat lowers one, natural returns a note to its letter in the key. Each note stores a spelling preference (`Note::spelling`, -1 flat, 0 key, +1 sharp), so a raised A reads as A sharp rather than B flat when that is what you wrote. "Prefer flats" spells notes outside the key with flats.
- **Articulations:** staccato, staccatissimo, tenuto, accent, marcato and fermata as a bit set on the note (`Note::articulations`), drawn with Bravura glyphs opposite the stem (fermata always above). They are notation only: playback ignores them for now.
- **Delete and zoom:** Delete removes the selected notes. Zoom runs 50 to 300 percent (buttons, Ctrl+plus and Ctrl+minus, Ctrl+wheel); past 100 percent the paper widens and scrolls sideways.
- **PDF and print:** Export PDF draws the score on white paper at print resolution, cuts it into A4 pages at system breaks (`paginate`) and writes a small PDF 1.4 of page images (`PdfWriter`, Flate-compressed greyscale, no new dependency). Print writes the same PDF to the temp folder and opens it in the system viewer, which owns the printer dialog on every OS. Save PNG stays.
- **Song file:** note keys `artic` (0 to 63) and `spell` (-1 to 1), written only when set. Old files load unchanged.
- **Alternatives rejected:** a vector PDF with embedded Bravura (needs font subsetting and a text layout pass; page images at about 150 dpi print cleanly for sheet music); JUCE's print support (not available on all three systems); MusicXML export (later, with a proper exporter).
- **Known limits:** articulations do not change playback yet; one voice per staff stays (ADR-0024); PDF pages are images, so text in them cannot be searched.

## ADR-0039: Audio editor processing, baking and tempo matching

- **Status:** Accepted (7 Dec 2026, increment 6 part I)
- **Processing:** new edits in `AudioEdit`: insert silence at the cursor (a length, or as long as the selection), swap channels, mix to mono (both sides become the average, so the file stays stereo), remove DC offset (each channel's mean over the range), and crossfade at the cursor (5 to 50 ms, blending the audio before the join into the audio after it, each continued as its mirror image, so the step disappears without moving anything outside the window). Channel tools and DC removal work on the selection, or on the whole clip with no selection.
- **Shared files:** edits still write a new file (ADR-0021). When other clips play the same file and the edit keeps the length, the editor asks "Every clip / This clip only / Cancel"; Every clip moves those clips onto the edited file too. Length-changing edits (delete, crop, paste, insert silence) stay on one clip, because the other clips' windows would no longer line up.
- **Clip menu:** normalize clip gain (sets the clip gain from the peak it plays; no new file), loop on or off, bake clip gain (whole file, gain reset to 0 dB), bake fades (the fade handles' curves at the clip's tempo, handles reset; refused for a clip that loops its file), reverse the whole clip.
- **Tempo matching:** a clip can carry the tempo of its recording (`Clip::sourceBpm`, with `tempoSourceFile` and `fittedBpm`). The app stretches the source to the song tempo at the clip's start with a WSOLA time stretch (pitch kept; about 40 ms windows; 0.5 s for three minutes of stereo on the build machine), caches it under `<song> Audio/Edits/Tempo`, and re-stretches from the source whenever that tempo changes (`Studio::refitTempoClips`, part of the same undo step). The clip keeps its place in the music (the offset scales with the tempo). Guesses come from the file length in whole bars, or the user types the tempo. An edit or bake on a matched clip makes the new file the source at the current tempo. The co-producer sets it with `edit_audio_clips` `source_bpm` (0 turns it off).
- **Editor view:** snap for the selection (off, quarter beat, half beat, beat, bar, on the song grid; Alt drags freely), separate L and R lanes, a Play/Stop button that starts at the cursor or the selection, and an info line with the file name, format, sample rate, bit depth, channels, tempo, beats and length.
- **Song file:** optional clip keys `sourceBpm`, `fittedBpm`, `tempoSource`. Old files load unchanged.
- **Alternatives rejected:** real-time stretching in the audio thread (more CPU per clip and a new dependency; offline stretch is enough while tempo changes are edits, not automation); a resampling (varispeed) match (changes the pitch); changing the shared source file in place (the user's recording would be lost to Undo and to other songs).
- **Known limits:** the stretch follows the tempo at the clip's start, not a tempo map inside the clip; very large ratios (beyond 0.5 to 2) smear transients; stretching runs on the message thread, so a long file pauses the UI briefly the first time; nothing here was heard on a real audio device (the build machine has none): processing is covered by tests and the view was checked on screen.

## ADR-0040: Automation write modes, curves and lane editing

- **Status:** Accepted (8 Dec 2026, increment 6 part J)
- **Modes:** each lane has a mode (`AutomationLane::mode`): Read plays the curve; Touch writes while the control is held and returns to the curve on release; Latch writes from the first touch until playback stops; Write writes the whole pass with the control's current value. The mode button (R/T/L/W) on the lane header sets it, and the header shows the mode in the record colour whenever it is not Read.
- **Recording:** `model::AutomationWriter` collects one pass per lane from the message-thread timer (about 30 Hz) while playing. A pass ends on release (Touch), on stop, or when a loop jumps back; it then replaces the lane between its first and last beat (`AutomationLane::replaceRange`), pinning the old value just outside the range so the curve does not ramp into the new values, and is thinned (`thinAutomation`, tolerance 0.2% of the parameter's range). All passes that end together are one undo step. While a lane is being written the player skips it (`ProjectPlayer::setAutomationOverride`, lock-free, up to 16 lanes), so the user hears their own hand. Mixer faders, pan knobs and built-in effect knobs report touch, and follow the curve while lanes play.
- **Curves:** a point carries `curve` (-1..1) for the segment that follows it, shaped as `t^(8^curve)`. Alt-drag on a segment bends it; the lane menu straightens it.
- **Editing:** Shift-click adds a point to the selection, dragging a selected point moves the whole selection, Shift-drag box-selects, Delete removes the selection, Ctrl-drag or the pen tool draws freehand (thinned to about 1.5 pixels of the lane on release). Lanes can be one, two or three rows tall.
- **Song file:** optional lane keys `mode` and `rows`; a point is `[beat, value]` or `[beat, value, curve]`. Old files load unchanged. The co-producer's `set_automation` takes `mode` and a per-point `bend`.
- **Alternatives rejected:** writing from the audio thread (needs a lock-free queue back to the model for little gain at control rates); recording every timer tick without thinning (thousands of points per pass make editing hard).
- **Known limits:** plugin parameters and sends are not automatable yet; recording resolution is the UI timer rate (about 33 ms); a 17th lane written at the same time is recorded but not muted during the pass; nothing here was checked with a control surface.

## ADR-0041: Loudness panel, mixer mono and arm, plugin parameter automation

- **Status:** Accepted (8 Dec 2026, increment 6 part J2)
- **Loudness:** `LoudnessMeter` now also measures loudness range (EBU Tech 3342: short-term values every 100 ms, -70 LUFS absolute and -20 LU relative gates, 95th minus 10th percentile, kept in the same fixed 0.1 LU histogram scheme, so no allocation on the audio thread). Clicking the master strip's loudness readout opens a panel with momentary, short-term, integrated, range and true peak, the distance to a target (-14, -16 or -23 LUFS, an app setting that never changes the audio), a true-peak flag at -1 dBTP and Reset. Starting playback from a stop restarts the reading, so each playback is a fresh measurement.
- **Mixer:** each strip has Mono (sums left and right after the effects, before pan; saved as `mono`) and, on channels that a track plays through, R to arm the first such track (the same one-armed-track rule as the track header, so both views agree). Double-clicking the level readout types an exact level ("-6", "-6 dB", "-inf").
- **Plugin parameters:** `HostedPlugin` gains `parameters()`, `parameterValue()` and `setParameter()` with values normalized to 0..1. The JUCE host uses the plugin's automatable `AudioProcessorParameter`s (ids from `getParameterID()`); the CLAP host reads `clap.params` once after init and sends `CLAP_EVENT_PARAM_VALUE` events at the start of the next block (stepped parameters rounded). A lane names a parameter as `plugin:<id>` and keeps its display name in `label`; the player resolves the index when the song changes and sends only changed values. "+ Automation" lists every loaded plugin's parameters (in pages of 32). The co-producer can write such lanes (`param` `plugin:<id>`, values 0 to 1).
- **Alternatives rejected:** storing parameter indices (they shift between plugin versions); a separate loudness window (the call-out keeps it next to the master fader); resetting loudness on every play-from-anywhere only by hand (OpenDAW-style test cases expect a fresh reading per playback).
- **Known limits:** plugin parameter moves made in the plugin's own window are not recorded in Touch, Latch or Write yet (lanes are drawn); CLAP parameter rescans are ignored until the plugin is reloaded; nothing here was measured against an external BS.1770 meter on real audio hardware (the range is tested with the Tech 3342 two-level signal).

## ADR-0042: More built-in effects and effect search

- **Status:** Accepted (8 Dec 2026, increment 6 part K)
- **New effects** (ids are stored in songs and never renamed): `filter` (resonant low-pass, 12 or 24 dB per octave, cutoff glides over about 5 ms so sweeps do not click), `phaser` (six first-order all-pass stages swept two octaves around a centre by a sine LFO, right channel 90 degrees later, feedback up to 95%), `pitchShift` (two read heads in a 20 to 120 ms window with a sine-squared crossfade; whole semitones from -24 to +24 plus cents; timing kept, formants move with the pitch).
- **Delay:** new `sync` toggle (on by default, so old songs sound the same) and `freeTime` in milliseconds (1 to 3000) used when sync is off.
- **Effect search:** "+ Effect" opens a picker with a search box (matches name, id and description; names starting with the query first), Up/Down/Enter, and "Plugin..." to browse for a file.
- **Alternatives rejected:** an FFT phase-vocoder pitch shifter (better on chords, but more latency and code than the test cases need; can replace the delay-line shifter later behind the same id); a state-variable filter with modes (only low-pass is asked for; the EQ already has high and low cut).
- **Known limits:** the pitch shifter warbles on fast transients and wide chords at large shifts; the picker lists plugins only through "Plugin..." until the plugin scan cache (6O) lands.

## ADR-0043: Routing core: direct and silent outputs, send mute and polarity, effects buses, groups

- **Status:** Accepted (8 Dec 2026, increment 6 part L, first half)
- **Model:** `MixerChannel::directOut` (0 = follow `output`, -1 = nowhere, k = device output pair k, past the master) and `graphX/graphY` (routing view node position, -1 = automatic). `Send::muted` and `Send::inverted`. A channel with a direct or silent output has no output edge in the mix graph, so loop checks and solo follow what is heard. Song file keys `directOut`, `graph` [x, y], send `muted`, `inverted`; old files load unchanged.
- **One place for routing edits:** `model/Routing.h` (`addBus`, `addEffectsBus`, `setOutput`, `setDirectOut`, `addSend`, `routeToNewGroup`, `sendAll`, `usersOf`, `removeChannel`). The mixer and the co-producer use it now; the routing view (second half) will too. Removing a bus sends what pointed at it to the master, drops its sends and lanes, and renumbers higher channels everywhere (outputs, sends, sidechains, tracks, instruments, looper pads, frozen stems, lanes).
- **Engine:** the device is opened with up to 8 outputs (the driver gives fewer when it has fewer). Channels with a direct output write into that pair after their fader, so the master, its loudness meter and every render leave them out; a pair the device lacks is silent. "None" still runs the channel (meters, sends) but adds it nowhere. Instrument preview and input monitoring stay on the main pair. Muted sends are skipped; inverted sends use a negative gain.
- **Effects buses:** Reverb, Delay, Chorus and Phaser buses start with that built-in effect at 100% wet, so the send level sets the amount ("New effects bus" in every send and output menu).
- **Co-producer:** `add_bus` (optionally an effects bus), `route_channels` (new group, or batch sends that keep dry outputs), `remove_bus`, `set_send` `muted` / `invert`, `set_mixer_channel` `direct_out`.
- **Alternatives rejected:** encoding direct outputs as negative `output` numbers (every reader would have to know the code); a separate output-routing matrix in the engine (the per-channel destination is enough for pairs).
- **Known limits:** no device or channel chooser yet (the default device decides how many pairs exist); direct outputs were tested with a four-channel render, not on a multi-output interface.

## ADR-0044: Routing view: graph and matrix

- **Status:** Accepted (8 Dec 2026, increment 6 part L, second half)
- **Context:** Part one (ADR-0043) gave the model every route OpenDAW-class mixers have, but the only way to see them was one strip at a time. A song with groups, effects buses and sidechain keys needs a picture of the whole signal flow, and a fast way to patch it.
- **Decision:** A Routing dock tab (F2, View > Routing) with two modes.
  - **Graph:** one node per mixer channel, the master and each extra device output pair (pairs 2 to 4 the device has, plus any pair in use). Nodes show name, sources, effects, sends, mute/solo tags and a level bar; inaudible channels are dimmed. Output cables are solid, sends dashed with a level pill, sidechain keys dotted in the solo colour. Drag from OUT, SEND or the key jack to a node to patch (green or red outline and a one-line preview say if it will work); drop on empty space for a menu with New bus, New effects bus and, for outputs, None. Drag an existing cable to re-plug it (a send keeps its level, pre/post, mute and polarity: `routing::retargetSend`). Scroll or drag a send pill to change its level, double-click to type dB, right-click for pre-fader, mute, invert and remove. Click selects, Shift/Ctrl adds, box-select on empty space; Ctrl+G routes the selection to a new group, the node menu also sends each to a bus, mutes, deletes unused buses. Delete unplugs a selected cable (an output becomes None, with a message that undo restores it). Nodes can be dragged; places are saved in `graphX/graphY`. Arrange clears them; Fit zooms to all nodes; Ctrl+wheel zooms, wheel and middle/Alt-drag pan.
  - **Matrix:** a row per channel, OUTPUT columns (master, each channel, device pairs, off) as a single choice, SEND TO columns as levels. Click to route or add a -6 dB send; drag, scroll or double-click a level; right-click for the send menu. Loop and self cells are blank or struck through, and tooltips say why.
- **Model:** `routing::canOutputTo`, `canSendTo`, `retargetSend`, `setSidechain` (loop-checked), and `graphColumns` for the automatic layout (sources in column 0, every channel right of what feeds it, the master last). All edits in the view go through these, one undo step each; a refused edit changes nothing and shows the reason.
- **Also:** the mixer's send menu item "Level +6 dB" set the maximum send gain (1.25, about +1.9 dB). It now reads "Level max (+1.9 dB)". The dock switcher is 660 px wide for the eighth tab.
- **Not verified here:** live meter movement in the graph (the container has no audio device); multi-output hardware.

## ADR-0045: Export: bus stems, name tokens, master effects choice, more rates

- **Status:** Accepted (8 Dec 2026, increment 6 part M)
- **Context:** The parity test script (EXP-01 to EXP-05) asks for stems per bus that sum to the mix, named with tokens, separate master-effects defaults for mix and stems, 88.2 kHz, a time-selection range, a loudness range in the report and remembered settings.
- **Decision:**
  - `ExportOptions::stems` is now `StemMode { none, tracks, buses }`. Track stems are unchanged (each track with clips soloed). Bus stems render every channel that reaches the master directly and has something flowing into it (`busStemChannels`): each pass silences the other such channels (`directOut = -1`), so everything feeding the chosen channel plays exactly as in the mix while the other paths to the master are silent. With linear master processing, the stems add up to the mix (tested to within 0.001 at 32-bit float).
  - `stemNames` template with `{project}`, `{n}` (01...), `{name}`, `{kind}`, `{bpm}`, `{date}`. The result is made a legal file name, slashes become dashes, and duplicates get " (2)". Commas and other characters some file systems refuse are dropped.
  - `masterEffects` (default on) and `masterEffectsOnStems` (default off, so stems arrive clean for mastering). The master fader always applies, so levels match.
  - Sample rates 44.1, 48, 88.2 and 96 kHz; remembered as Hz (`exportRateHz`) rather than a list position.
  - Range "Time selection" uses the arrangement's range-tool selection; it is greyed out (with a hint) when there is none.
  - The report adds loudness range (LRA). Stems, names and both master toggles are remembered.
- **Consequences:** Songs and the co-producer are unaffected. A master with non-linear effects on stems means the stems no longer sum to the mix; the dialog's tooltip says so.

## ADR-0046: Co-producer chat: streaming, tool details, removal checks, per-song history

- **Status:** Accepted (8 Dec 2026, increment 6 part N-A)
- **Context:** The parity test script (AI-01 to AI-08) asks for replies that appear as they are written, a way to see the tool calls behind a change, a confirmation before the assistant deletes something, and chats that stay with the song and can be reopened.
- **Decision:**
  - The Claude provider streams (`"stream": true`, server-sent events) and sets `eager_input_streaming` on its tools. `StreamParser` rebuilds the same `ModelResponse` the non-streaming path produced (text, tool calls with their JSON input, opaque blocks echoed back, stop reason, `error` events), and reports text pieces through `ModelRequest::onTextDelta`. A stream cut off before `message_stop` is an error, never a partial success. Non-200 answers are read whole and keep the existing retry rules; a stream that has started is never retried, because tools may already have run. Blocks before a `fallback` marker are dropped in both paths, as the API requires.
  - The panel shows streamed text per content block and replaces it with the final text when the reply ends; streamed text for a block the final reply dropped is removed.
  - A details toggle in the panel header (remembered in assistant.settings) shows each tool call as `name {input}` and the retry lines. Change summaries are always shown.
  - `SongTools::destructiveAction` names the calls that delete something (remove instrument, clips, effect, bus, automation; clear pattern; remove marker or send; empty a looper pad). With "Ask before the co-producer removes anything" on (the default), the panel asks first. A refusal goes back to the model as a tool error that tells it not to retry and to ask the user. Undo still covers the whole request.
  - Chats are stored in the song file under `assistantChats` (an array of `{ title, created, updated, entries: [{ kind, text }] }`), outside the model so undo never touches them. `projectToJson`/`saveProject`/`loadProject` and the autosave copy carry them as "extras". The panel keeps at most 30 chats per song, 600 entries per chat and 20,000 characters per entry. "Export this chat..." writes it as Markdown (tool calls only when shown); the key never appears in it. Reopening a chat replays its requests and final replies as plain text (`Conversation::restore`); tool calls are not replayed, the model re-reads the song when it needs to. The API key is never written to the song.
  - Opening, recovering or starting another song closes the running request (its pending edits are refused) and shows that song's latest chat.
- **Consequences:** Song files that carry chats are larger and contain the user's prompts; a user who shares a song shares its chats (the history menu can delete one). Older builds ignore the key. A finished chat request marks the song as changed so its chat is saved.

## ADR-0047: Track inputs, and co-producer tools for tracks, notes, transport and the app

- **Status:** Accepted (8 Dec 2026, increment 6 part N-B)
- **Context:** The parity script asks to record and monitor a chosen input per track (TRN-03, AI-03) and for the co-producer to arm tracks, pick inputs, delete tracks, filter and remove single notes, use MIDI channels, run the transport, save and undo (AI-02 to AI-06). Until now every recording took inputs 1+2.
- **Decision:**
  - `Track::input` (`TrackInput { first, channels }`): no input, one input (mono) or a stereo pair, 0-based in the model and 1-based on screen ("In 3", "In 1+2"). Saved only when not the default (In 1+2), so older songs are unchanged; read values are clamped. The song file version stays 3.
  - The app opens up to 8 device inputs (then 2, then none). `DeviceStatus::inputNames` lists the active ones. Recording writes only the armed track's input (a mono input makes a mono WAV) and refuses a track with no input or an input the device lacks. Monitoring plays each monitoring track's own input; a mono input goes to both sides. The looper and the input meter keep using inputs 1+2.
  - The track menu gains Input (stereo pairs, then mono inputs with the device's names). A saved choice the current device does not have stays visible and ticked, so moving between machines loses nothing.
  - Co-producer tools on the song: `set_track` gains `armed` (one armed track at a time), `input` and `monitor`; `remove_track`; `get_pattern` filters (instrument, key, beat range, index) and note indexes; `remove_notes` (needs a filter) and `move_notes` (to another instrument, keeping timing); `set_instrument` gains `midi_channel`. In this app an instrument is the equivalent of a MIDI channel, so the script's channel steps map to instruments.
  - Tools on the running app go through a new `StudioHost` interface (`needsHost` in the spec): `get_transport`, `transport` (play, stop, record on the armed track, go to a bar), `save_song` (never opens a dialog: an untitled song is refused with advice), `undo`, `redo`, `list_inputs`. They do not count as song edits in the "N changes" note. Undo or redo inside a request starts a new undo step for later edits. `remove_track` and `remove_notes` ask first like other removals.
- **Consequences:** Plugin listing and adding plugins by request wait for the plugin scan cache (6O). Recording with an input outside the first 8 is not possible yet.

## ADR-0048: Co-producer analysis: levels, live master, frequency, stereo, transients, masking

- **Status:** Accepted (8 Dec 2026, increment 6 part N-C)
- **Context:** The parity script (AI-07) asks the co-producer to measure track levels, the live master, offline mix loudness, frequency balance, stereo image, transients and masking between two sources, with results that follow known test signals.
- **Decision:**
  - `app/MixAnalysis` renders the mix, or one track as it sounds in the mix (solo, others silent; a muted track renders silent), through the export renderer (`renderSong`, now public) at 48 kHz, for a bar range of at most 10 minutes. Measurements: sample peak, RMS, crest, EBU R 128 integrated loudness, true peak and LRA (the existing meter); six-band balance (sub, bass, low mids, mids, high mids, air) with 24 dB/octave edges; stereo correlation, width (side share), balance and mono-sum loss; onsets (10 ms level jumps of 9 dB over the last 30 ms, above -50 dBFS, 60 ms apart, placed at the first sample that reaches half the window's peak); masking per octave band (share of 100 ms frames where both sources are above -60 dB and within 10 dB, weighted by energy into one score).
  - Tools: `get_live_levels` (the master meter as it plays), `analyze_levels` (mix and up to 16 tracks), `analyze_frequency`, `analyze_stereo`, `analyze_transients`, `analyze_masking`. They return numbers plus a plain reading ("mono", "steady", "strong masking", bands to carve).
  - The heavy tools are flagged in their spec. The panel takes a copy of the song on the message thread and measures it on the co-producer's own thread, so the app stays responsive; Stop cancels a render. `ms_analysis_tools` holds the tool glue so tests run it without the UI.
- **Consequences:** Analysis is offline and repeatable; it does not hear live inputs, looper pads or plugins that only make sound when played live. Measurements are of the song as saved in memory, including unsaved edits.

## ADR-0049: Co-producer mix goals, role buses and mix stages

- **Status:** Accepted (8 Dec 2026, increment 6 part N-D)
- **Context:** The parity script (AI-08, AI-09) asks the co-producer to act on mix goals in plain words ("make the vocal clearer", "tighter drums", "more space", "ready for streaming"), to group tracks into role buses, to set a level by a measured peak, and to take a set of mix changes back as one.
- **Decision:**
  - Goal tools live in `assistant/src/MixTools` and work on the built-in effects only: `apply_mix_preset` (seven EQ plus compressor shapes), `set_dynamics` (tighter, gentler, natural = compression bypassed), `set_reverb_space` (a send to a shared "<Character> reverb bus" per character, made once), `set_bus_glue`, `set_master_profile` (low cut, compressor, limiter last; streaming -14 LUFS / -1 dBTP, loud, dynamic, broadcast, off) and `adjust_track_level` (the channel fader for audio, the instruments' levels for MIDI). Each reuses the first insert of a type rather than stacking more.
  - `suggest_roles` (read-only) and `create_role_buses` read a track's role from its name, its instruments' names and whether it plays a drum kit. Tracks with no clear role, on the master, or sharing a channel with another role are left alone and listed. Buses are reused on later runs.
  - `measure_peak_target` is a heavy analysis tool that renders the track and returns the change in dB plus the `adjust_track_level` call to apply. The change stays a separate, visible tool call.
  - `mix_stage` (start, commit, revert, list; at most 20) keeps a copy of the song when a stage starts, in the panel, for the open song only. Revert restores the mixer, each track's and instrument's channel and instrument levels; notes, clips and patterns stay. Revert asks first, like removals. The whole request is still one undo step.
- **Consequences:** Goals are deterministic and testable without a model. Stages are not saved in the song file and are cleared when another song opens. Plugin effects are not tuned by goals; the co-producer can still set their parameters through automation tools.

## ADR-0050: Plugin scan cache, search and plugins by request

- **Status:** Accepted (8 Dec 2026, increment 6 part O)
- **Context:** The parity script (MID-09, AI-04) asks for a scanned and cached plugin list, search, plugins that fail to load being identifiable without harming the rest of the app, and the co-producer listing and adding plugins. Until now the browser listed plugin file names only.
- **Decision:**
  - `engine::PluginCatalog` keeps one entry per plugin file (name, vendor, version, format, instrument or effect, editor, size and date, error) in `<app data>/Music Studio/plugin-cache.json` (version 1, written through a temporary file). Entries are keyed by path, so a cache never holds duplicates; a file is probed again only when its size or date changes (for a bundle, the newest of its top-level entries), and files that are gone drop out after a full scan.
  - Each plugin is probed in a child process: the app itself with `--probe-plugin <file> --probe-out <file>`, which loads the plugin, writes one marked JSON line and quits before any window, log or audio device. A crash, a hang (30 s) or no answer marks only that plugin as failed. `PluginScanner` runs the probes on its own thread and reports to the message thread; scanning starts with each interactive session (new and changed files only) and from the browser (Rescan, or right-click for a full rescan ignoring the cache).
  - The browser's Plugins section shows the catalog with kind and format, filters it with the library search, and lists failed plugins last with the reason (double-click shows it). Double-clicking an effect plugin adds it to the selected instrument's channel. The mixer's Add effect search also lists scanned effect plugins.
  - Co-producer: `list_plugins` (kind, search) and `add_plugin` (by name, unique prefix or path, only from the catalog; as an instrument or on a channel as an effect).
- **Consequences:** A plugin that crashes on load cannot take the app down during a scan, but it still loads in-process when a song uses it (sandboxed hosting remains a later step). Songs keep plugin paths, so a missing plugin shows as a load problem on its instrument or effect and the rest of the song plays.

## ADR-0051: Video lane and player through the user's own FFmpeg

- **Status:** Accepted (8 Dec 2026, increment 6 part P). Made without the owner's answer on FFmpeg; flagged in the parity report.
- **Context:** The parity script asks for importing a video, a video lane with thumbnails, a player in sync with the transport and common formats. JUCE has no portable video decoder (its VideoComponent is Windows and macOS only and plays on its own clock). Linking FFmpeg would bring LGPL or GPL obligations and large binaries into every build.
- **Decision:**
  - Music Studio uses `ffmpeg` and `ffprobe` that the user installed, as separate programs found on PATH (plus the usual Homebrew and /usr/local folders). Nothing from FFmpeg is linked or shipped. Without them, Import video explains how to install them and everything else works.
  - A song holds at most one video (`video` key: file, start, lane and player shown, plus duration, size and frame rate from the probe). No song file version change: older builds ignore the key.
  - `ffprobe` reads the streams; stills come from `ffmpeg -ss <t> -i <file>` as PNG; playback reads one raw BGRA stream (`FrameStream`) from the playhead and restarts it on a seek. Thumbnails are made on a worker thread, newest requests first, and cached.
  - The video lane sits under the ruler with thumbnails on a fixed video time grid; its menu replaces or removes the video, moves its start to the playhead or the song start and hides the lane or player. The player is a separate window with a fixed aspect, timecode and frame number.
- **Consequences:** Any format the user's FFmpeg reads works (tests make MP4, MKV, MOV, AVI, WebM and WMV when the encoders exist). Video has no audio track of its own in the song yet (import its sound as an audio clip). Real-time smoothness depends on the machine and FFmpeg build; it could not be checked in the build container (no audio device).

## ADR-0052: Release packages and build identity

- **Status:** Accepted (8 Dec 2026, increment 6 part Q)
- **Context:** The parity script (ENV-01, ENV-08) installs a Windows setup and a portable zip, copies the macOS app from a disk image and runs a Linux x86_64 AppImage, checks that each reports the intended build, that uninstalling keeps saved songs, and that logs and crash dumps land in the right place for installed and portable copies.
- **Decision:**
  - Every build carries a build identity: the commit (CI passes it as `MS_BUILD_ID`; a local build asks git at configure time, else "local"), generated into one source file so a new commit recompiles only that file. About, the first log line and `--version [file]` show "version (build id, package kind)", where the kind is portable, AppImage or installed.
  - Windows: an Inno Setup 6 script (`packaging/windows/MusicStudio.iss`) installs for all users under Program Files with a Start menu entry and the `.mssong` association; uninstalling removes only the app's own files. The portable zip holds the app, `Sounds/` and a `portable` file, which keeps logs next to the app (ADR-0029). CI installs the setup silently, launches it, uninstalls it and checks the app is gone, and launches the unzipped portable copy.
  - Linux: an AppImage made by `packaging/linux/make-appimage.sh` with appimagetool (downloaded in CI, its checksum logged; a build tool only, its MIT runtime heads the file). The app links libstdc++ and libgcc statically; ALSA, fontconfig, freetype and X11 come from the system, as AppImage guidance recommends. CI launches the AppImage and renders the demo through it.
  - macOS keeps the ad-hoc signed disk image from increment 3, now also checked with `--version`.
  - A new app icon (graphite tile, one violet signal, a sound wave settling on a staff) in `resources/icon`, used for all three systems.
  - `--crash-test` crashes on purpose after start so a tester can check the crash summary and, on Windows, the minidump.
- **Consequences:** Before selling the app, buy an Inno Setup commercial licence (the author's request for commercial users) alongside the JUCE licence. Downloads are still unsigned (SmartScreen, Gatekeeper right-click > Open); signing and notarisation need the owner's certificates. The AppImage needs glibc 2.39 or newer because CI builds on Ubuntu 24.04; an older baseline would need an older build image. appimagetool is fetched from its "continuous" release, which cannot be pinned by version; the logged checksum makes changes visible.

## ADR-0053: QA harness for the parity script, and the fixes it found

- **Status:** Accepted (8 Dec 2026, QA run of `Test Scripts Music Studio DAW.md`)
- **Context:** The parity script is manual. Many of its pass conditions are numbers (frame counts, delay times, level changes, null residuals, frame-accurate seeks) that a person reads off a meter. Running it on main found three defects in those numbers.
- **Decision:**
  - `tests/qa/QaScriptTests.cpp` (`ms_qa_tests`, tag `[qa]`) measures the engine-level pass conditions of 30 cases with the script's own fixtures built in code (T timing, W waveform, S stems, tones, impulses, M MIDI). Test names start with the case id. `MS_QA_OUT` collects the measurements for a report; `MS_QA_VIDEO` points at video fixtures (the video case skips without them or without FFmpeg).
  - Fix: every offline render (export, freeze, bounce, analysis) faded in over its first block (about 10 ms), because the per-channel fader smoothing started from silence. A channel's first block after `prepare()` now starts at the fader's value. Live playback is unchanged (the device runs before the transport starts).
  - Fix: an audio clip could play one sample past its end (rounding in samples per beat), which on a looping clip is the first sample of the next pass. Clip sample ranges are now half-open with a small tolerance.
  - Change: sends go up to +6 dB (`Send::maxLevel` = 2.0), as the script's aux test and common mixers expect; faders keep their +1.9 dB ceiling.
  - Fix: exporting an empty loop or time range said "the song is empty"; it now says the range is empty and what to do.
  - Fix: MP3 at 88.2 or 96 kHz was resampled by LAME to 48 kHz without a word. Export now refuses it with a reason, and the dialog greys those rates out for MP3.
  - Fix: the kit list showed 9 of the 13 drum kits in the bundled GeneralUser GS set; Standard 2, Standard 3, Dance and CM-64 are now listed too.
- **Consequences:** Songs keep loading (send levels were already at most 1.25). The QA harness runs in CI with the other tests; it renders a few minutes of audio in total.

## ADR-0054: Music Studio is licensed under AGPL-3.0-only

- **Status:** Accepted (9 Dec 2026, owner's decision)
- **Context:** ADR-0027 reserved all rights. Checking it against the dependencies found a gap. CI attaches app builds to runs of a public repository, which counts as distributing them. (1) JUCE 8.0.9 is AGPLv3 or the JUCE 8 EULA; an all-rights-reserved app can only use the EULA. (2) The VST3 SDK that JUCE 8.0.9 bundles (3.7.x; JUCE 8.0.10 is the same) is GPLv3 or Steinberg's proprietary licence, which needs an agreement signed by Steinberg before a build is published. The register wrongly listed it as MIT: MIT applies only from VST3 SDK 3.8. The app is for the owner's personal use, not for sale.
- **Decision:** our own code is licensed under the GNU AGPL v3 only (`LICENSE`, the unmodified FSF text). JUCE is used under AGPLv3 and the VST3 SDK under GPLv3, which AGPLv3 and GPLv3 section 13 allow to be combined. "Only" rather than "or later" keeps the choice of any future version with the owner.
- **Compatibility check (9 Dec 2026):** CLAP, TinySoundFont, AppImage runtime, libcurl: MIT or MIT style. LV2/lilv, CHOC: ISC. HarfBuzz, Mesa, Khronos, QuickJS: MIT. FLAC, Ogg Vorbis, GLEW: BSD. pnglib, zlib, Box2D: zlib. SheenBidi, Oboe, AudioUnitSDK: Apache 2.0 (compatible with GPLv3 and AGPLv3). jpeglib: IJG. Fonts: SIL OFL 1.1, which allows bundling with any software. GeneralUser GS: data under its own permissive licence, shipped as a separate file. FFmpeg and LAME: separate programs the user installs. Inno Setup: a build tool whose stubs its licence lets us ship. AAX (proprietary or GPLv3) is not used: we build no plugins. No conflict remains.
- **What ships:** every build has a `Licences` folder next to the app (inside the bundle on macOS) with `LICENSE.txt`, `THIRD_PARTY_NOTICES.md`, JUCE's `LICENSE.md`, the bundled VST3 SDK licence, the CLAP licence and the four OFL texts; GeneralUser GS keeps its licence in `Sounds/`. Help > About names the licence, the lack of warranty and the source address (AGPLv3 section 5(d), "Appropriate Legal Notices"). The source of each build is its commit in the public repository, which the build reports (AGPLv3 section 6(d)).
- **Consequences:** anyone may use, change and share Music Studio, but shared builds and changed versions must also be AGPLv3 with full source. No JUCE or Steinberg agreement is needed. ADR-0001's rule against distribution and ADR-0027 are superseded. ASIO can now be weighed again: Steinberg's ASIO SDK is also GPLv3 or proprietary, so enabling it under GPLv3 is possible, but stays off until decided separately.
- **Alternatives rejected:** keeping all rights reserved and accepting the JUCE 8 EULA (Starter tier, free up to USD 20,000 a year) plus signing Steinberg's VST3 agreement (paperwork and a signature before any shared build); keeping all rights reserved and stopping CI from attaching app builds (the owner would have to build every version locally).
- **If reversed:** copies already published under AGPLv3 keep that licence. A later change only applies to new versions, and to code from outside contributors only with their permission.

## ADR-0055: Local models for the co-producer

- **Status:** Accepted (9 Dec 2026, Daniel chose "Local and Claude, switchable"). Fulfils the "local model later" part of ADR-0008.
- **Context:** The co-producer needed the user's own Anthropic API key. Daniel wants to run it on Qwen or another model on his own computer, with no key and nothing leaving the machine.
- **Decision:**
  - A second `ModelClient`, `LocalModelClient` (`src/assistant`), speaks the OpenAI-compatible `POST /v1/chat/completions` API with `tools` and `stream: true`. Ollama, LM Studio and llama.cpp's `llama-server` all offer it, so one client covers the three. Ollama's own `/api/chat` was not used, so LM Studio and llama.cpp need no second code path. `tool_choice` is not sent (Ollama does not support it).
  - Settings: provider (Claude, the default, or local), server address (presets for Ollama `:11434/v1`, LM Studio `:1234/v1`, llama.cpp `:8080/v1`), model name (Check server fills it from `GET /models`), optional API key (sent as a Bearer token only to that server), and "Allow a server on another computer" (off). Stored with the Claude settings in the owner-only settings file.
  - Network rule: only loopback (`localhost`, `127.0.0.0/8`, `::1`) is accepted unless the user turns on remote servers; the client checks this before every request, and the URL parser ignores user-info tricks (`http://localhost@host`). No telemetry. Besides chat and the model list, the client asks Ollama's `/api/ps` (loopback only) for the context length the model was loaded with.
  - Small models break the tool protocol, so replies are read forgivingly: arguments may be streamed in pieces, sent as an object, fenced, wrapped in chatter or JSON-encoded twice; Hermes `<tool_call>` tags written as text (Qwen's format when a server's parser misses them) and a whole reply that is one JSON call to a known tool become real tool calls; `<think>` reasoning is never shown or kept. Arguments that still are not a JSON object go back to the model as a tool error (in `Conversation`, so every provider gets it) instead of running the tool on nothing.
  - Errors are written for the user: server not running, model not installed (with the `ollama pull` command), model without tool support, key refused, out of memory. Ollama silently cuts prompts to its context (4,096 tokens under 24 GB of VRAM), while the fixed prompt (instructions and tools) is about 12,000 tokens, so the chat shows a notice when the loaded context is smaller than the request.
  - Stop: the request runs on a `juce::WebInputStream` with a watcher that cancels it when Stop is pressed, so a request still waiting for its first token ends at once. The read timeout is 10 minutes (a large prompt on a CPU is slow).
  - Claude is unchanged: `AnthropicClient` and its settings keep their behaviour and storage keys.
- **Consequences:** Setup guide in `docs/LOCAL-MODELS.md`, with Qwen sizes by GPU memory. Quality depends on the model; Qwen 3.5 9B is the default suggestion and multi-step mix work is better with 27B or larger, or Claude. On macOS, plain `http://` to another computer is blocked by App Transport Security (loopback is exempt). Tests run the full loop against a mock HTTP server on 127.0.0.1 (`tests/assistant/LocalModelTests.cpp`).

## ADR-0056: Tracks own their channels, playback stops at the song's end

- **Status:** Accepted (10 Dec 2026). From Daniel's Windows test: after deleting and adding tracks, the mixer and routing still showed the old Kick and Snare channels and the new audio tracks played straight into the master; the tempo box could not be typed into; playback ran on past the last clip; a local co-producer model that was never downloaded gave only an error.
- **Decision:**
  - New audio tracks (the Track button, a dropped audio file, the new-song template, the co-producer's `add_track`) get their own mixer channel, named after the track and at unity gain, so adding one never changes the sound. MIDI tracks get none: their instruments have the channels. A full mixer (32 channels since ADR-0059) leaves the track on the master, as before.
  - Deleting a track also deletes what only it used (`routing::removeTrack`): the rack instruments its pattern clips play when no other track's clips play them and they have no notes in a pattern that track does not place (so unplaced rack work stays), then each of their channels and the track's own channel once nothing plays through it and no other channel outputs or sends into it. A sidechain key alone does not keep a channel; the effect listens to its own channel again. Removing a rack instrument frees its channel the same way. One undo step brings everything back; the status line says what went.
  - Renaming a track renames its channel when that track is the only thing playing through it.
  - The mixer's "+ Channel" button is now a menu: New channel, A channel for each audio track (for songs made before this change), and Remove unused channels (listed by name).
  - The demo's Vocals track has its own channel, added after the demo's other channels so their numbers stay.
  - The transport stops by itself when the playhead crosses the end of the last clip, unless it is recording, a loop that reaches past the end is running, or looper pads are playing or recording. Starting past the end plays on (nothing to cross). Play after such a stop starts from the top (the loop start when Loop is on). The check runs on the message thread at 30 Hz, so it can stop up to about 33 ms late.
  - Number fields (the tempo) open for typing on a single click without a drag as well as a double-click; a drag is one undo step and a plain click none. Text without a number is ignored instead of becoming the minimum (it used to set 20 BPM); "128,5" and "128 bpm" are read.
  - Co-producer, local model: after an error, the panel asks the user's model server for its models (the address the user set, nothing else). When the chosen model is not there it offers "Use <model>" for up to three installed ones, which saves the choice and sends the request again, and "Copy: ollama pull <model>" for Ollama. Opening the settings with a local model checks the server at once and, when the saved model is missing, selects an installed one (saved only with Save).
- **Consequences:** a song made before this change keeps its routing until the user picks "A channel for each audio track". Cutting at the last clip's end also cuts any reverb or delay tail there; export already adds its own tail.
- **Alternatives rejected:** making tracks and mixer channels one object (a larger model change that breaks the FL-style instrument channels the rack depends on); stopping inside the audio callback (more precise, but the message-thread check reuses the transport's normal stop path and needs no engine change); auto-pulling a model from Ollama (downloads gigabytes without the user asking).

## ADR-0057: Setup window, saved devices and ASIO on Windows

- **Status:** Accepted (10 Dec 2026). Daniel asked for a Setup menu with Audio, MIDI and File settings, ASIO driver support with the driver's panel, and a GPU setting for the local co-producer model. Supersedes the "ASIO stays off" lines of ADR-0001 and ADR-0054.
- **Context:** Device choice lived in JUCE's stock selector under Edit, was not saved (every start opened the system default), MIDI inputs had to be switched on there by hand each time, and Windows had no ASIO. Steinberg's ASIO SDK 2.3.4 (15 Oct 2025) is offered under GPLv3 or Steinberg's proprietary licence; Music Studio is AGPL-3.0-only (ADR-0054), and GPLv3 code may be combined with AGPLv3 code (section 13 of both).
- **Decision:**
  - A **Setup** menu (Audio, MIDI, Files, Local AI; Ctrl+, opens Audio; the transport's gear opens it too) opens one window with a page rail. Its design is our own (tokens only, every look); no layout, wording or art was taken from another product.
  - **Audio:** driver type, output and input device (one device for drivers without separate inputs, like ASIO), sample rate (44.1 and 48 kHz marked as recommended), buffer length as a slider over the lengths the device offers with samples and milliseconds, the driver's own panel when it has one (ASIO), status with the driver-reported delays, underruns (`AudioIODevice::getXRunCount`, or "not counted") and audio-thread load, a warning for Bluetooth-style devices, and **resampling quality** for audio clips: linear, cubic (4-point Hermite, the new default) or a 16-point Blackman-windowed sinc with its cut-off at 0.9 of the source's Nyquist (`ms::dsp::readAt`), used by playback and exports alike.
  - The device setup (AudioDeviceManager state XML, MIDI inputs included) is saved in `app.settings` (`audioDeviceState`) on every change and reopened at start, falling back to the default device when it is gone.
  - **MIDI:** a switch for whether MIDI inputs play instruments, each input on or off with its own activity light, the outputs found (listed only: sending MIDI out is not built), and a monitor of the last 300 messages. Inputs seen for the first time are switched on (remembered in `knownMidiInputs`), and plugging one in while the app runs does the same (`juce::MidiDeviceListConnection`). The engine's MIDI callback records into a fixed ring under a spin lock on the MIDI thread, never the audio thread; active sensing is not recorded.
  - **Files:** songs folder (default Documents/Music Studio/Songs; users with songs in the earlier Music/Music Studio/Songs keep it), extra Browser folders for samples and loops, extra plugin folders added to the standard ones, and a rescan. Folders inside the program folder are refused.
  - **Local AI:** shows which model the co-producer uses and, for Ollama, how much of each loaded model is in GPU memory (`GET /api/ps`: `size` and `size_vram`, loopback by default like the rest of ADR-0055), with advice for Ollama, LM Studio and llama.cpp. GPU offload itself is set in those servers; their OpenAI-compatible API has no per-request GPU setting.
  - **ASIO:** Windows builds fetch the ASIO SDK 2.3.4 zip from Steinberg (SHA-512 pinned) and compile JUCE's ASIO support against its headers (`JUCE_ASIO=1`). The SDK is not committed; its licence text ships in `Licences/ASIO-SDK-LICENSE.txt`. `-DMS_WITH_ASIO=OFF` builds without it.
- **Not built (said plainly in the window):** multi-core mixing (the mix runs on one audio thread), "smart disable" of idle plugins, named controller profiles (every controller is generic), MIDI output to hardware, and bit-depth choice (JUCE picks the device's best format).
- **Consequences:** Windows users with an audio interface get ASIO's shorter delays and the driver's panel. A changed buffer or sample rate restarts the device for a moment. Settings files from earlier versions keep working: missing keys take the defaults above.

## ADR-0058: Song info: required credits for every new song, saved and tagged

- **Status:** Accepted (10 Dec 2026, Daniel asked for New song to clear the project and require the song's metadata).
- **Context:** Daniel releases his songs with a fixed set of credits (title, author, release type, songwriter's legal name, beat, lyrics, produced, mastered, mixed, vocal, background vocals, acoustic and electric guitar, keyboard, recording engineer, key, date recorded) and kept them by hand in another program's comment box. Music Studio had no place for them, and New song asked only "Empty or demo".
- **Decision:**
  - `model::SongInfo` (`src/model`, no JUCE) holds the 17 fields in one table (`songFields()`): label, stable file key, kind (text, person, release, key, date) and form group. Every field is required (`songInfoProblems`). Release type is Single, Album or EP; key is one of 24 written as musicians do (C, Db ... Bm); the date is ISO 8601 (YYYY-MM-DD) and must exist. Text is trimmed, kept on one line and capped at 200 bytes of UTF-8 without splitting a character. A role nobody played is entered as "None" and left out of credits and tags.
  - The info lives in `Project`, so it is part of undo, autosave and crash recovery. The song file stores it as a `songInfo` object (only filled fields); loading drops an invalid key, date or release type. The format version is unchanged: older songs load with empty info, and older versions of the app ignore the key.
  - File > New song opens the song info form instead of the empty/demo menu. "Start from" (empty or demo) is a field on the form; the project is cleared only when the form is confirmed, so Cancel leaves the open song untouched. File > Song info edits the info later as one undo step. Songs without info open as before and are not forced through the form.
  - Fast to fill: the author, release type and every credit from the last confirmed form are offered again (app settings, `songInfoDefaults`, never the title, key or date); "Fill empty credits" copies the songwriter's name into every empty credit; the date starts at today. A song written and produced by one person takes a title, a key and one click.
  - The title becomes the song's name in the window, the transport and the default Save and Export file names (made legal for the file system).
  - Exports carry the info as tags, the mix and every stem (stems add their part to the title): WAV as RIFF INFO (title, artist, date, composer, lyricist, producer, engineer, comment, software), FLAC as a Vorbis comment block written after encoding (title, artist, date, key, release type, composer, lyricist, producer, mixer, engineer, one performer entry per role, comment), Ogg Vorbis as title, artist, date and comment (the set JUCE's writer supports), MP3 as an ID3v2.3 tag in UTF-16 through LAME's own options (title, artist, year, recording date TRDA, key TKEY, composer TCOM, lyricist TEXT, comment, software, and TXXX frames for release type, producer, mixer, engineer and performers). The comment always holds the full credits as "Label: value" lines, so every format carries all of them.
- **Consequences:** Formats that cannot hold a field get it through the comment. Ogg files do not carry the key or per-role credits as separate fields (adding them would mean rewriting Ogg pages ourselves). The export report says whether the file was tagged. Tests: `tests/model/SongInfoTests.cpp`, song file round trip in `tests/app/ProjectFileTests.cpp`, tags read back from WAV, FLAC and Ogg and found in the MP3 bytes (skipped without LAME) in `tests/app/ExportTests.cpp`. Screenshots 29 (every look) and 30 (missing fields).

## ADR-0059: A 32-channel mixer and a true-peak master limiter

- **Status:** Accepted (10 Dec 2026, Daniel confirmed both after the Door Half-Open stems QA).
- **Context:** A new song's template uses 8 of the 16 channels (four rack instruments, four empty audio tracks). Nine stems with five role buses and two effects returns needed all 16 after the template's rack was removed, and a delay return was refused for want of a channel. The limiter held sample peaks under its ceiling, so the streaming profile's "-1 dBTP" ceiling measured -0.65 dBTP, and a master needed a -1.75 dB ceiling to stay under -1 dBTP.
- **Decision:**
  - `Project::maxMixerChannels` is 33: the master and 32 channels. Every limit, menu, message and co-producer tool reads the constant. The engine's per-channel buffers grow with it (about 2x the memory of the mixer's bus buffers, no work for channels the song does not use).
  - The limiter is a true-peak limiter: each sample's level is the larger of the sample and the signal between it and the previous one, rebuilt at 4x with a 32-tap Hann-windowed sinc per phase (flat to 20 kHz at 48 kHz). The look-ahead gain is computed from that level, so the ceiling is in dBTP. The interpolator adds 15 samples of latency (about 1.8 ms in all at 48 kHz), reported to delay compensation.
- **Consequences:** Songs with more than 16 channels open in older versions with the extra channels dropped (the loader clamps to its own limit). Existing songs with a limiter sound a little quieter where inter-sample peaks were passing; their ceilings now mean what they say. Tests: true peak of a quarter-rate sine at 45 degrees and of +6 dB noise in `tests/dsp/DspTests.cpp`.

## ADR-0060: The song key: editable any time, in the top bar, and the piano roll follows its scale

- **Status:** Accepted (11 Dec 2026, Daniel's Mac test #1: song info must be editable any time, an editable key between Tempo and CPU synced with the song info, and piano roll notes and chords that snap to the key).
- **Context:** The song info (ADR-0058) held the key as text and nothing used it. File > Song info existed but Daniel did not find it, and the form refused to save until all 17 fields were filled, so songs from before song info existed could not be filled in bit by bit. The piano roll lit rows by the piano's black and white keys only.
- **Decision:**
  - `model::scale` (`src/model/Scales.*`, no JUCE) derives the scales from their step patterns (major W W H W W W H, natural minor W H W W H W W) rather than tables of note names, and gives: parsing a key as musicians write it, in-key tests, the nearest key note (`snapToKey`, both neighbours of a note outside the key are always in the key), scale steps (`stepInKey`), moving a note to another key (`moveToKey`: to the nearer tonic, and major to minor degree by degree so a melody keeps its shape), and the key's chords as stacked thirds of its own scale (triads and sevenths with names and Roman numerals). The song info's Key field stays the one stored value; there is no second copy to keep in sync.
  - Song info any time: File > Song info, a click on the song title in the top bar, and the key menu. Editing saves whatever is filled in (one undo step) and says how many fields are left; only New song still requires every field.
  - Top bar: a KEY field after Tempo and Meter, before CPU. Click it for the 24 keys (major and minor columns), "Change key and move the notes", "No key" and "Song info...". It shows the song info's key, so a change in either place shows in both.
  - Piano roll: a Scale button shows the key. With a key and a pitched instrument, the rows of the scale are lit, the tonic is tinted and named on the keyboard, and notes outside the key carry a warning edge. Scale snap (on by default) puts new notes, dragged notes and arrow-moved notes on key notes: a drag snaps in its own direction, a drag in time alone never changes a pitch, Up and Down walk the scale, and Alt (Option) places any note. The note menu adds the key's chords (I to vii and their sevenths) on the row clicked; "Move notes outside the key into it" fixes existing notes on request. Musical typing, step record, paste and MIDI import are not changed: what is played or imported is kept as it is.
  - Changing the key never moves notes silently: notes stay where they are and the ones now outside the key are marked. "Change key and move the notes" moves every pitched instrument's notes in every pattern with `moveToKey` as one undo step; drum voices and drum kits stay. Plugin instruments count as pitched, because the app cannot tell a drum plugin from a synth.
- **Consequences:** No song file change (the key was already saved). Only major and natural minor for now; harmonic and melodic minor or modes would add patterns to `intervals()`. Scale snap and row lighting are per session, not remembered. Tests: `tests/model/ScalesTests.cpp` (every key's notes, snapping, steps, every key to every key, every chord of every key). Screenshot 31 in every look.

## ADR-0061: MIDI import asks for each part's sound and keeps one pattern per part; dropped audio names its track

- **Status:** Accepted (11 Dec 2026, Daniel's Mac test of the PR 56 build).
- **Context:** Dropping a one-track MIDI file ("Synth Choir") made four patterns, "Synth Choir" to "Synth Choir 4", with gaps between them. Cause: the import reused the recording code, which cuts a take into patterns of at most 16 bars (patterns were capped at 256 steps) and leaves out 16-bar stretches with no note. The instrument was named "Synth Choir" after the file's own track name and played the file's General MIDI program, with no chance to choose another sound. Separately, an audio clip dropped on "Audio 8" left the track called "Audio 8".
- **Decision:**
  - Patterns can be up to `model::maxPatternSteps` = 4096 steps (256 bars of 4/4). The song file loader, the piano roll and the pen tool use the constant; the rack's length menu shows a pattern's own length when it is not one of the usual ones.
  - `addRecordedTake` takes `maxBars` (16 by default, so recording is unchanged). MIDI import passes 0: one pattern per MIDI track and channel, as long as the part, continuing in a second pattern only past 256 bars.
  - Importing a MIDI file (drop on the arrangement, File > Import MIDI, the browser) opens an "Import MIDI" dialog listing each part (name, channel, notes, length) with a sound menu: the file's own sound (the default, so Enter imports as before), a built-in synth (keys, bass, lead, pad), any General MIDI sound or drum kit (when a SoundFont is installed), an instrument already in the rack (reused, no new instrument), or a scanned instrument plugin. "Split into 16-bar patterns" brings back the old cutting for those who want it. `MidiImportOptions` carries these choices; `scanMidiData` reads the parts without importing.
  - A file with one part dropped on a track that holds clips and no audio clips goes on that track (renamed after the part when it still has a default name); otherwise each part gets a new track, as before.
  - Dropping an audio file names the track after the file when the track still has a default name (empty, "Track", "Audio N", "MIDI N" or "Track N"); a name the user chose is kept. A new track made by dropping below the tracks takes the file's name. The name is tidied: underscores become spaces, a leading track number of up to 3 digits and a trailing copy number ("(2)", " copy") go, so "7 Synth edit(2)" becomes "Synth edit". The track's mixer channel follows when only it plays there.
- **Consequences:** Older versions of the app load at most 256 steps of a pattern, so a song with a longer imported pattern opened there loses the rest of that pattern. Recording still makes 16-bar patterns. Tests: `tests/app/MidiImportTests.cpp` (one long pattern, split on request, chosen sounds, target track), `tests/model/RecordingTests.cpp` (maxBars 0 and the 4096-step limit), `tests/model/RoutingTests.cpp` (names). Screenshot 34 (dialog, every look in the screenshot run).

## ADR-0062: Instrument tracks from the Track menu, and an empty new song

- **Status:** Accepted (11 Dec 2026, Daniel's Mac test #3: "+ Track" and "Double-click to add a track" always made an audio track, and New song with "Empty song" kept Kick, Snare, Hi-hat, Keys and their mixer channels).
- **Context:** `ArrangementView::addTrack()` was hard-wired to an audio track, so making an instrument part meant adding a rack instrument, a pattern and a MIDI track by hand. The "empty" new song was a template: four rack instruments with their channels, "Pattern 1" and four "Audio N" tracks (ADR-0056, ADR-0059).
- **Decision:**
  - The Track button, a double-click below the tracks (in the track list or the lanes) and the lanes' right-click "Add track" open one menu: **Audio track**, **Instrument track** (General MIDI sounds and kits, built-in drums and synths, scanned plugin instruments, a plugin file, or an instrument already in the rack), Empty MIDI track, Bus and Folder. Ctrl+T and Ctrl+Shift+T still add an audio or MIDI track directly.
  - An instrument track is one undo step: the rack instrument (with its own mixer channel, as before), a one-bar pattern named after it and bound to it (an empty notes entry), and a MIDI track named after it in its colour with that pattern's clip at bar 1 (or the bar double-clicked in the lanes). The instrument, pattern and clip are selected, so the rack and piano roll open on it. `model::routing::addInstrumentTrack` and `trackInstrument`.
  - Deleting a track now also counts instruments bound to its patterns with no notes yet, so an untouched instrument track takes its instrument and channel with it. An instrument still bound to or played by another track stays.
  - The instrument choices live in one place, `src/app/views/InstrumentPicker.*` (spec strings shared with the rack and the MIDI import dialog: `kick`, `synth:keys`, `gm:<bank>:<program>`, `plugin:<path>`, `rack:<id>`). The rack's Instrument button uses it too and gains the scanned plugin instruments.
  - **New song > Empty song** is empty: the master channel only. No rack instruments, patterns, tracks, extra channels, routing or looper pads. The demo is still one choice away on the same form.
- **Consequences:** `routing::emptyTemplateTrack` no longer finds anything in new songs (kept for songs made from the old template). The QA script's ENV-04 now expects an empty new song. Screenshots 34 to 37 (empty mixer and rack, the add-track menu, an instrument track).

---

## Dependency and licence register

| Dependency | Version | Licence | Used for | Shipped? |
| --- | --- | --- | --- | --- |
| JUCE | 8.0.9 | AGPLv3 or commercial JUCE licence; used under AGPLv3 (ADR-0054) | Audio I/O, file formats, UI | Yes (compiled in) |
| Catch2 | 3.8.1 | BSL-1.0 | Tests only | No |
| Tracktion Engine | not yet added | GPLv3 or commercial | Planned (spike 3) | n/a |
| CLAP headers | 1.2.11 | MIT | CLAP hosting | Yes (compiled in) |
| Steinberg ASIO SDK | 2.3.4 (2025-10-15), Windows only | GPLv3 or proprietary Steinberg licence; used under GPLv3 (ADR-0057) | ASIO driver support | Yes, Windows builds (headers compiled in) |
| VST3 SDK | 3.7.x, bundled with JUCE 8.0.9 | GPLv3 or proprietary Steinberg licence (MIT only from 3.8, which JUCE 8.0.9 does not bundle); used under GPLv3 (ADR-0054) | VST3 hosting | Yes (compiled in) |
| LV2 / lilv (bundled with JUCE) | bundled with JUCE 8.0.9 | ISC | LV2 hosting | Yes (compiled in) |
| Inter typeface | 4.1 | SIL OFL 1.1 | UI font, embedded | Yes (OFL allows bundling) |
| JetBrains Mono typeface | 2.304 | SIL OFL 1.1 | Numbers and time, embedded | Yes (OFL allows bundling) |
| TinySoundFont | 0.9 (a3621a1) | MIT | Plays SoundFont 2 banks for the General MIDI sounds | Yes (compiled in) |
| GeneralUser GS | 2.0.3 (684543d) | Its own licence (`third_party/generaluser-gs/LICENSE.txt`): free use in software and music; sample origins not fully confirmed by the author | General MIDI sound set | Yes, next to the app (review before a commercial release) |
| Bravura music font | upstream master (37b1943) | SIL OFL 1.1 | Sheet music glyphs, embedded | Yes (OFL allows bundling) |
| FFmpeg (ffmpeg, ffprobe) | user installed | LGPL or GPL, depending on the build | Video import, stills and playback, run as separate programs | No (user installs it, ADR-0051) |
| Inno Setup | 6 (CI image) | Inno Setup licence (permissive); the author requests a paid commercial licence from for-profit users above USD 5,000 a year in revenue (jrsoftware.org/isorder.php, not strictly required) | Builds the Windows setup | Its setup and uninstall stubs, yes |
| appimagetool and AppImage type 2 runtime | continuous (checksum in CI log) | MIT | Builds the Linux AppImage | The runtime, at the start of the AppImage |
| Instrument Serif typeface | upstream 2022 release | SIL OFL 1.1 | Editorial headings, embedded | Yes (OFL allows bundling) |
| libcurl | system (Linux) | curl licence (MIT style) | HTTPS for the opt-in co-producer | No (system library) |
