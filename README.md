# Music Studio (working title)

An original, local-first DAW for artists who write, produce and record their own songs, designed and written for Danyel OZ. Targets Windows, macOS and Linux. Made for personal use.

**Status: in active development.** The arrangement, instrument rack, piano roll, mixer, browser, recording, comping, looper, sheet music, routing, video, export and the co-producer all work today (see "What works today"). Work in progress and what is still missing are listed below.

## What Music Studio is (and is not)

- **Original work.** The design, workflows, song model, playback engine, mixer, built-in instruments and effects and the looks are written for this project. The song engine (scheduling, mixing, metering) and the built-in effects in `src/dsp` are our own code.
- **Built with the JUCE framework.** JUCE 8 provides the audio and MIDI device layer, VST3 / AU / LV2 plugin hosting, audio file formats, windows and drawing, the same way an app built with Qt is a Qt app. CLAP hosting is our own adapter on the official CLAP headers. JUCE and every other component keep their licences and notices (see "Licence" below).
- **Not based on OpenDAW or any other DAW.** No code from OpenDAW (GPL) or any other DAW was copied into Music Studio or used to write it. OpenDAW's published features served only as a checklist of what to cover (the QA checklist in `Test Scripts Music Studio DAW.md`), and its README gave the idea of an in-app assistant that acts through tools (ADR-0008). FL Studio and REAPER workflows were studied from their public manuals only; no proprietary software was inspected or reverse engineered.

![Arrangement and instrument rack](docs/screenshots/01-arrangement-and-rack.png)

## What works today

| Area | What you can do |
| --- | --- |
| **Sampler channel and rack edits** | Drop a sample on the rack to make a sampler channel (root key, transpose, attack, release, one-shot, reverse, cut groups) or open **Create Playable Instrument / Mapping Editor...** from any rack row for multi-zone key & velocity mapping (soft/hard layers, round-robin alternate takes, per-zone root keys, note-off & sustain-lift release samples), automatic background sampling of permitted instruments with disk size estimate/progress/cancel, and portable `.msinstrument` packages independent of the source plugin (ADR-0161); right-click or Ctrl-click the mute pill to solo; Shift-click to pick several, then clone (Alt+C), move (Alt+Up/Down), route to free mixer channels (Ctrl+L), colour, sort, fill each 2/4/8 steps or rotate; drag the end of the steps to set any pattern length up to 512 steps (ADR-0065) |
| **FL Studio keys** | The same keys as FL Studio by default (ADR-0064): L Pattern/Song mode (Pattern mode loops the selected pattern), Ctrl+M metronome, Ctrl+T typing keyboard, Ctrl+N save new version, Ctrl+R / Ctrl+Shift+R export WAV / MP3, Ctrl+H stop sound, Ctrl+Alt+Z undo, Numpad + and - patterns, F4 next empty pattern, F5 arrangement, F8 plugin picker, Alt+F8 browser, Tab and Enter; in the piano roll Ctrl+B duplicate, Ctrl+Q and Alt+Q quantize, Shift and Ctrl+Up/Down transpose, and the P B D T C E Z tools (draw, paint, delete, mute, slice, select, zoom), also in the arrangement. View > Keyboard layout switches back to the classic Music Studio keys (Help > Keyboard shortcuts lists the current set) |
| **Transport** | Play / stop (Space; playback stops by itself at the end of the last clip unless a loop runs past it), record (R), loop (L), metronome (M), go to start, drag the tempo or click it and type, choose the meter, position in bars and time, CPU and output meter |
| **Arrangement** | Tracks with pattern clips and audio clips. Move, trim either edge, Ctrl-drag to copy, Alt-drag to slip, Ctrl-drag the right edge to loop audio, drag the gain readout, Ctrl+D duplicate, Delete, double-click to place the selected pattern. Ruler: click to move the playhead, drag the top strip to set the loop. Tempo strip under the ruler: double-click to add or change a tempo change, drag to move it, right-click to remove. Ctrl + wheel zooms. Audio, MIDI, bus and folder tracks (badges; folders collapse and mute or solo their tracks; Ctrl+T, Ctrl+Shift+T). Bounce a MIDI track to audio from its menu. A new audio track gets its own mixer channel; deleting a track also removes the rack instruments and mixer channels only it used, and renaming it renames its channel (one undo step each). Track mute, solo (Ctrl-click: only this one), record arm, output channel, colour, rename. Drag a track header up or down (or use its menu) to reorder |
| **Arrangements and picker** | Several arrangements per song from the arrangement button (new, clone, rename, delete; all share the patterns, rack and mixer). Shift+G groups clips so they select, move and delete together (Alt+G ungroups). Ctrl+Alt+C consolidates the selected clips to one audio clip (with Shift, from the song start) and mutes them. Lock a track to a pattern or audio file and double-click to place it. Split a pattern clip by channel. Alt+P shows the picker panel: every pattern and audio file, with use counts, to click, drag, rename, colour or clean up (ADR-0072) |
| **Clip editing** | Split tool in the arrangement toolbar, or S to split the selected clip at the playhead. Fade in and out handles on audio clips, clip gain (+6 to -12 dB) and Remove fades in the clip menu. Ctrl+C, Ctrl+X, Ctrl+V, and "Paste here" on empty space. A split song sounds exactly like the unsplit one |
| **Track freeze** | "Freeze track" in a track's menu renders its pattern clips to audio and rests its instruments, saving CPU. The mixer channel stays live. Change anything the track plays and it plays live again until you refreeze, so it never sounds out of date |
| **Automation** | Lanes under the tracks that move a channel's volume, pan, any built-in effect parameter or any plugin parameter over the song ("+ Automation" in the arrangement). Click to add a point, drag to shape, double-click to delete, Shift for free timing. Alt-drag a segment to curve it, Ctrl-drag to draw, Shift-drag to select several. Write modes Read, Touch, Latch and Write record your fader, pan and knob moves while playing. Turn a lane off to hand the control back to its fader or knob. The demo song opens the keys with a high-cut sweep |
| **Instrument rack** | Patterns of 1 to 16 bars. Step sequencer with velocity (mouse wheel on a step), paint by dragging. Per-instrument volume, pan, mute, mixer channel. Melodic lanes show their notes and open the piano roll |
| **Piano roll** | Add, move, resize, delete notes (right-drag), area select (Ctrl-drag), cut, copy, paste, duplicate, transpose with the arrow keys, quantize (Q, or the Quantize button: fully, 50%, or starts and ends), swing, reverse, legato, humanize, snap from 1/32 to a bar with triplets, right-click note menu (add note here, paste here, transforms, show or hide other instruments' ghost notes), velocity and controller lanes, keyboard preview, musical typing (A to ' play, Z and X octave), step record (each note or chord at the red cursor, which moves on by the snap), program change lane (followed by General MIDI and plugin instruments unless turned off in the rack menu), MIDI channel per plugin instrument. Song key and scale (Scale button): the key's rows are lit and its tonic named, notes outside the key are marked, scale snap keeps new, dragged and arrow-moved notes in the key (Alt for any note), the note menu adds the key's chords (I to vii, triads and sevenths), and a key change can move the notes with it. Tools menu (ADR-0068): chop, glue, quick legato and chop, arpeggiate, strum, flam, limit, flip, rotate, randomize, scale levels, LFO, chord stamps, chord progression and riff generator, each previewed live; per-note pan, release, fine pitch and mod X/Y (double-click a note, or the lane under the roll), 16 note colours sent as MIDI channels, slide and portamento notes (built-in synth and sampler), double-right-click a ghost note to jump to it, Alt to place freely, and export the part as a MIDI file |
| **Mixer** | 125 channels plus master, FL-style clicks (left-click mute, Ctrl/Alt/right-click solo), multi-select faders that move together, F2 rename, Alt+arrows to move, dock left or right, a 3-band EQ, stereo separation, swap and polarity, track delay and automatic plugin delay compensation per channel, **Frequency view** with live spectrum, clash detector, Studio EQ curve and a read-only pitch-locked **Single-Cycle Scope** (4x cycle averaging, Before/After pre/post-FX overlay, explicit Unlocked readout for noise/polyphonic sources, off-audio-thread drawing, ADR-0162), and saved channel states (`.mschannel`). Up to 10 effects per channel (as many slots as the mixer height allows are shown, the rest behind "+N more"), picked from a host-bounded, scrollable **Add Effect** popup (pinned **Search effects** header, scrollable list of all 37 built-in `Mr ` effects and every eligible third-party plugin with no row cap, full keyboard/wheel/scrollbar navigation, and pinned **Plugin file...** footer working in both the docked mixer and floating channel strip, ADR-0167) covering all 37 built-in `Mr ` effects (including `Mr Studio EQ` with optional **Adaptive Resonance Control** for moving narrow peaks, transient protection, reduction cap, removed-signal listen and automatic delay compensation [ADR-0157], `Mr Vocal PitchTune`, `Mr Vocal Rider` with offline phrase analysis and zero-latency real-time sidechain riding, `Mr Spectral Delay` (zero-latency 3-region multiband spectral delay with draggable crossovers, independent Low/Mid/High ms or tempo-synced delay times, bounded feedback, region gain, smooth glide and Natural Decay / Clear on Stop tail policy, ADR-0163), `Mr Granular` (bounded 2 s ring / 16-voice live granular texture cloud with Capture Hold, persisted held buffer, explicit capture-missing warning and saved deterministic seed for bit-identical exports, ADR-0164), `Mr FET`, `Mr Opto`, `Mr Tape`, `Mr Amp` (4 built-in cabs plus User Cabinet IR A/B dual-WAV loader with sample-rate compensation, cross-correlation alignment, blend, trim, auto-bypass against double cabbing, and `.mszip` packaging, ADR-0159), `Mr Solid-EQ`, `Mr Denoise`, dynamics, delays, reverbs, modulation, utility and tuner, all with factory presets), or any VST3 / CLAP / AU / LV2 effect (instrument plugins are refused in effect slots). Sends from any channel to any other (pre or post fader, added from the destination's "from" cell), one switch to turn all of a channel's effects off, drag to reorder effects, output to the master, another channel as a bus, a device output pair past the master, or nowhere ("New bus" and "New effects bus" with Reverb, Delay, Chorus or Phaser fully wet in any send or output menu), send mute and polarity invert, sidechain keys for compressors, gate, vocal rider and ducked returns, loop-safe routing, solo-in-place (Ctrl-click for exclusive), fader in dB (double-click the number to type a level), "+ Channel" menu to add a channel, give each audio track its own, or remove unused ones, Mono and record-arm per strip, peak meters, gain-reduction bars, and EBU R 128 loudness on the master: click it for momentary, short-term, integrated, loudness range and true peak against a -14, -16 or -23 LUFS target |
| **Sound** | The General MIDI sound set: all 128 GM sounds (pianos, guitars, strings, brass, choirs, synths and more) and 13 drum kits, sampled (GeneralUser GS, bundled with the app). Add them from the rack's Instrument menu or the browser, change them from the instrument's Sound menu, or load any `.sf2` SoundFont. A built-in drum kit (kick, snare, clap, hats, tom), a polyphonic synth (bass, keys, lead, pad), and **Modeled Plucked Strings** (16-voice digital-waveguide acoustic/nylon/muted/bass/harp physical model with draggable bridge-to-neck excitation position, damping, velocity response, fractional-delay tuning, note release, acoustic body resonance, sustain pedal, MIDI panic, and direct Guitar Fretboard / Piano Roll integration, ADR-0165) synthesised in code. Any VST3 / CLAP / AU / LV2 instrument; plugin settings are saved in the song |
| **Recording** | One Record button records the audio input onto the armed track and, at the same time, MIDI played on the selected instrument as a new "Take N" pattern. Both are compensated for the latency the driver reports, and one take is one undo step. Silent audio takes are dropped. Recording options in the transport: count-in (1 or 2 beats, 1, 2 or 4 bars), punch in and out at the range (Loop and Punch exclude each other; audio inside the range is replaced) with 0 to 4 bars of pre-roll and post-roll, a recording offset in milliseconds, and opt-in **Retrospective input history** (P3-F01, ADR-0171 — off by default, bounded RAM per selected physical input, persistent `MIC` capture indicator even while stopped, gap detection without silent stitching, in-memory preview, and one-undo take recovery preserving your existing comp, kept strictly separate from the master audio logger and MIDI score log). I and O set the loop in and out at the playhead. The recording track shows the input waveform and played notes live, with the previous loop pass faint. Stopping part way through a loop pass keeps the last full pass playing. Takes: delete unused takes. Each track picks its input (a mono input or a stereo pair, by the device's names) for recording and monitoring. Input monitoring per track (off, auto when armed, always) plays that input through the track's channel and effects |
| **FL-style recording** | In Pattern mode, Record records notes into the selected pattern while it loops. The recording options menu has a record filter (audio, notes), input quantize (1/4 to 1/32 and triplets), Cancel recording (keeps nothing) and the score log: every note you play, even while stopped, is kept for 30 minutes and can be dumped into the selected pattern. The typing keyboard plays the selected instrument from every view, and Ctrl+E (FL keys) turns on step recording in the piano roll (ADR-0072) |
| **Takes and comping** | Record with Loop on and every pass becomes a take (audio and MIDI); recording the same range again adds more. The Takes tab (F8) shows them as lanes under a comp lane: drag across a take to use it there, double-click a take to use it everywhere, Flatten to keep the result as clips. Joins get short crossfades |
| **Controller lanes** | Under the piano roll, switch the lane from Velocity to the mod wheel, pitch bend, sustain pedal, expression or any CC and draw it (Shift-drag for a line, right-drag to erase). Controllers you play while recording, and those in MIDI files, are kept. Playback from anywhere picks up the right value. The built-in synth responds to them |
| **Export and Release Check** | Ctrl+R with FL keys (Ctrl+E with classic keys): WAV, FLAC, Ogg or MP3 (with LAME installed), 16/24/32-bit, 44.1/48/88.2/96 kHz, dither, whole song, loop or the range tool's time selection, stems per track or per bus (bus stems add up to the mix) with name tokens ({project} {n} {name} {kind} {bpm} {date}), master effects on or off separately for the mix and the stems, normalize to a peak or loudness target, and **Edit Song Info...** before exporting. Every choice is remembered. Embedded Song Info tags are independently read back and verified on every mix, alternate master and stem before replacing any existing file, with expandable per-file **Metadata details** and a **Save unverified copy...** fallback if a tag check fails (ADR-0170). The Release Check reports LUFS, loudness range, true peak and clipping against a delivery target in plain words |
| **Audio editor** | The Audio tab (F5, or double-click an audio clip): select part of the waveform, then cut, copy, paste, delete, silence, crop, fade in or out (four curves), normalize, change gain, reverse or flip polarity; Process adds insert silence, swap channels, mix to mono, DC removal, crossfade at the cursor, **Mr DeReverb (Room Tail Reduction)** (post-syllable decay/RT60 estimator with conservative default that leaves dry/uncertain takes untouched, Reduction, Dry Blend and exact Removed-sound audition, ADR-0155), and **Mouth Click & Plosive Repair** (separate `CLK` mouth-click and `PLO` P/B-plosive markers, per-event Skip/Accept review, before/after & Removed preview, localized impulse interpolation and zero-phase LF attenuation preserving breaths and pick attacks, with 1-step group Undo, ADR-0156); Clip adds clip-gain normalize, bake gain or fades, loop, **Open in Mr Vocal PitchTune...**, **Harmony Builder...** (key- and chord-aware 1–4 voice vocal harmonies with editable MIDI guides and separate backing vocal audio tracks that follow Song Info → Key automatically, ADR-0154), and tempo matching that keeps the pitch; **Spectral** switches to a zoomable time/frequency spectrogram (Ctrl+wheel zooms time, Shift+wheel zooms Hz) with rectangular and freehand selection, feathering, Attenuate, Isolate, Removed-sound monitoring and Repair by interpolation (ADR-0153). Snap to the grid, separate L/R lanes, a play button and a file info line. Edits write a new file, so the original recording is kept and Undo restores it exactly; a file shared by several clips asks whether to change all of them |
| **Looper** | The Looper tab (F4): 8 or 16 pads that record loops from the audio input (1 to 16 bars or free length, on the next bar after the count-in, with latency compensation), overdub layers you can undo and redo, or hold audio files dropped from the browser. The first loop can set the tempo. Pads start and stop on the next bar, beat, loop start or at once (a slightly late tap still counts), play in groups A to D or as one-shots, and play through any mixer channel. Hear Input monitors the input. When the transport stops, what the pads played is written to tracks (one undo step). Keys 1 to 9, 0 and Q to Y play the pads, Shift overdubs, Esc stops all |
| **Routing** | The Routing tab (F2): every channel, bus, the master and extra device outputs as a graph with output, send (with level) and sidechain cables. Drag from a jack to patch, drag a cable to re-plug, drop on empty space for a new bus or effects bus, scroll a send to change its level, group or batch-send a selection, move nodes (saved with the song), arrange automatically and zoom to fit. A matrix mode shows every output and send as a grid |
| **Sheet music** | The Score tab (F3): the selected instrument as piano sheet music on a grand staff, from one pattern or the whole song, with the key detected (or chosen), ties, beams, rests and accidentals, a playhead, note selection with sharp, flat and natural, articulations (staccato, accent, tenuto, marcato, fermata), zoom, and Export PDF or Print |
| **Hand split and chords** | Automatic left and right hand split in the Score tab and as a rack command, chord symbols per bar or beat, and co-producer note analysis (key, range, density, chords) |
| **Markers and recent songs** | Named song markers in the ruler (Ctrl+M, Ctrl+1..9, [ and ]), the last ten songs under Open, and MIDI panic (Ctrl+. or Stop twice) |
| **Menus and logs** | File, Edit, View, Transport, Setup and Help menus (the system menu bar on macOS), **Help > About Mr Music Studio** with version, build number, commit, package type and one-click **Copy build info** (ADR-0169), keyboard shortcut list, session logs with the previous session kept, crash notes, and an audio engine switch that frees the device |
| **Setup** | The Setup menu (also Ctrl+,) opens one window with five pages. Audio: driver (ASIO on Windows), output and input, sample rate, buffer length and resampling quality, reopened at the next start; MIDI: which inputs play the selected instrument (new inputs are switched on once) and an activity view; Files: the songs folder plus your own sample and plugin folders for the browser and plugin scan; Third-party plugins: scan, organize, disable, quarantine and remove VST3/CLAP/AU/LV2 plugins; Co-Producer: active AI connection profile switcher, live link to the shared AI Connections editor, and Ollama GPU usage check. Settings the page does not offer yet say so in the window |
| **Edit tools** | Smart, Range, Razor, Pen and Eraser tools (keys 1 to 5), range split, copy, paste and delete across tracks, ripple editing, multi-clip selection, nudge and duplicate |
| **MIDI files** | Import `.mid` files from the browser (double-click, or drag to the arrangement), from the desktop, or with Ctrl+I. Each part becomes a track playing the General MIDI sound its program asks for, and channel 10 plays a drum kit (without the General MIDI set, the built-in synth and drum voices play instead) |
| **Song info** | File > New song asks for the song's title, author, release type (Single, Album or EP), key, date recorded and every credit (songwriter's legal name, beat, lyrics, produced, mixed, mastered, recording engineer, vocal, background vocals, acoustic and electric guitar, keyboard), all required, then clears the project and starts an empty or demo song. Names are offered again next time, "Fill empty credits" puts the songwriter's name in every empty credit, and "None" marks a role nobody played (while a real song titled "None" is kept). File > Song info, or a click on the song title, edits it any time and saves what is filled in (one undo step). The key is also in the top bar (KEY, after Tempo and Meter): change it there or in the form and both follow. Saved in the song, embedded into exported WAV (trailing RIFF `LIST/INFO` with `ICMT` for Windows Explorer and players), FLAC (`VORBIS_COMMENT`), Ogg (`Vorbis Comment`) and MP3 (`ID3v2` UTF-16 via LAME) with full credits in comments where formats lack dedicated fields, and independently verified on every export (ADR-0170) |
| **Files** | Save and open songs (`.mssong`, readable JSON, written safely through a temporary file), zipped packages with samples (`.mszip`), and editable cross-DAW **DAWproject (`.dawproject`)** export/import (`File > Export DAWproject...` / `Import DAWproject...` mapping tracks, audio clips/fades/media, MIDI notes, tempo changes, levels and pan with explicit compatibility reports, optional rendered audio fallbacks for unsupported inserts, archive security validation, and explicit confirmation before replacing the open song, ADR-0160). Export the song or its loop to a 24-bit WAV (Ctrl+R with FL keys, Ctrl+E with classic keys). Unlimited undo / redo (200 steps). Autosave every 30 seconds while there are unsaved changes; after a crash the next start offers the work back (Recover, Discard or Later). Autosaves stay on your computer |
| **Co-producer** | Describe a change ("8-bar lo-fi beat at 82 BPM", "pan the keys left") and the co-producer makes it: instruments, patterns, steps, notes, tracks (including solo and order), clips, mixer, effects, sends, buses, automation and clip edits (split, fades, gain). One request is one undo step. It can also arm tracks, pick inputs, run the transport, save and undo, measure the song (levels, loudness, frequency balance, stereo image, transients, masking between two tracks), and work toward mix goals (vocal clarity, tighter drums, reverb space, bus glue, streaming-ready master, role buses, a peak target) in stages you can revert. It can list the installed plugins and add one as an instrument or effect. Named **AI Connection Profiles** (ADR-0168) let you configure and switch between **Anthropic Claude**, **Google Gemini**, **Ollama**, **LM Studio**, **llama.cpp** and **other OpenAI-compatible servers** from one shared editor (Co-Producer → Settings or Setup → Co-Producer) or the panel header switcher. Every provider supports searchable model discovery (**Browse models**) and verbatim manual model ID entry (**Enter model ID manually**) that is never silently overwritten, plus separate **Refresh models**, **Test connection**, and synthetic isolated **Test model & tools** verification (zero song data sent during tests). Replies stream in, tool calls can be shown, removals ask first, credentials are encrypted at rest (or kept session-only / read from `ANTHROPIC_API_KEY` and `GEMINI_API_KEY`), and each song keeps its chats ([connections & local models guide](docs/LOCAL-MODELS.md)). Ctrl+Shift+Space |
| **Video** | File > Import video (MP4, MOV, MKV, AVI, WebM, WMV and anything else your FFmpeg reads): a video lane with thumbnails under the ruler and a player window with timecode and frame number that follows the playhead. Move the video's start to the playhead from the lane menu, replace or remove it, hide the lane or player. Needs `ffmpeg` and `ffprobe` installed on your computer (nothing is bundled) |
| **Browser** | FL-style browser (ADR-0066): tabs for everything, this song (patterns, rack, audio it plays), samples, plugins and starred items; Ctrl+F search with wildcards and AND, OR, NOT (`kick* -loop OR snare`); click an audio file to hear it (the first 10 s, Alt-click for all of it), Up/Down to move and preview, Shift+Up/Down to send the next or previous sample to the selected instrument (a sampler channel); right-click any local audio file for **Find similar sounds...** (gain- and filename-invariant acoustic ranking by duration, attack, brightness and 5-band energy in a cancellable background job with persisted cache, category filter, `%` match badges, audition and drag-to-project while keeping all stars and tags, ADR-0158); star and tag anything, starred items and tags kept between songs. F8 opens a plugin picker grid, starred first. Plugin windows get a preset bar: save and load presets (listed in the browser), store a spare state and swap with it to compare. Scanned plugins are each probed once in a separate process and cached; failed ones are listed with the reason. Drag into the rack, the arrangement or a mixer slot, or double-click |

### In progress

These are being built in open pull requests and are not in the downloads yet:

- **Chord pad** (ADR-0070): a chord lane in the arrangement, a Chords tab and a harmony model, followed by a key wheel, tap tempo and a lyrics lane.
- **Guided workflows** (planned after the chord pad): the Afterglow look, step-by-step guides, Stage view, a frequency guide with a studio EQ, a Master tab, a studio synth and a beatmaking guide.

### Not yet (planned)

Automation of sends, plugins running in their own process while playing (they are scanned in one, ADR-0050), a keyboard-shortcut editor, a command palette, the Song Map from the concept, and signed and notarised downloads.

## Install

Every push to main publishes the apps as the [latest release](https://github.com/dcvizcayno/music-studio-daw/releases/latest) (no sign-in needed; the last five builds are kept). Each GitHub Actions run (Actions > CI > a run > Artifacts) carries them too. The window title, `--version`, session logs and **Help > About Mr Music Studio** (with **Copy build info**) all show the semantic version, CI build number (or `Local build`), Git commit and package type (ADR-0169).

**macOS, no Open Anyway:** paste this into Terminal to install or update to the newest build:

```bash
curl -fsSL https://raw.githubusercontent.com/dcvizcayno/music-studio-daw/main/packaging/macos/install.sh | bash
```

It downloads the disk image with curl, checks its checksum and signature, replaces `/Applications/Music Studio.app` and opens it. A disk image you already downloaded works too: `bash install.sh ~/Downloads/MusicStudio-macOS.dmg`. Why: the app is ad-hoc signed but not notarised (that needs a paid Apple account), and macOS only asks for Open Anyway when the file carries the quarantine flag that browsers add. curl does not add it and the script clears it (ADR-0067).

| System | Package | Notes |
| --- | --- | --- |
| Windows 10 and 11 (64-bit) | `MusicStudio-Windows-Setup.exe` | Installs for all users with a Start menu entry and opens `.mssong` songs. Uninstall removes the app only, never your songs, settings or logs. Not code-signed yet, so SmartScreen asks once (More info > Run anyway) |
| Windows, no install | `MusicStudio-Windows-Portable.zip` | Unzip anywhere and run `Music Studio.exe`. Logs stay in a `Logs` folder next to it |
| macOS 11 and later | `MusicStudio-macOS.dmg` | Best installed with the Terminal command above. Dragged from a browser download, macOS asks for Open Anyway (System Settings > Privacy & Security) once per new build |
| Linux x86_64 | `MusicStudio-Linux-x86_64.AppImage` | `chmod +x` it and run it. Needs ALSA (and an X11 session or XWayland) and glibc 2.39 or later (Ubuntu 24.04, Fedora 40, Debian 13 or newer). Without FUSE, run it with `--appimage-extract-and-run` |

Video import needs `ffmpeg` and `ffprobe` installed separately (ADR-0051).

## Build

**One command per machine:** `bash tools/build/build-macos.sh` on a Mac, or
`powershell -ExecutionPolicy Bypass -File tools\build\build-windows.ps1` on Windows, updates to the
newest main, builds only what changed and installs the app. What to install first, timings and
options: [docs/BUILDING.md](docs/BUILDING.md).

The manual steps below build everything, tests included. Add `-DMS_LTO=OFF` to the first command
for much faster links (tagged releases keep link-time optimisation on).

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
  libxrandr-dev libxrender-dev libgl1-mesa-dev libcurl4-openssl-dev
cmake --preset default && cmake --build --preset default && ctest --preset default
"./build/src/app/MusicStudio_artefacts/Release/Music Studio"
```

## Layout

| Path | Contents |
| --- | --- |
| `src/core` | Pure C++ utilities (time, paths, latency detector). No JUCE. |
| `src/engine-api` | The engine interface the rest of the product depends on |
| `src/engine-juce` | The audio engine on JUCE audio devices, plugin hosting (our CLAP host and JUCE's VST3 / AU / LV2 hosting) |
| `src/dsp` | Built-in effects (EQ, filter, compressor, gate, limiter, reverb, delay, chorus, phaser, saturator, pitch shifter) and the EBU R 128 loudness meter. Pure C++ |
| `src/model` | The song document: tracks, clips, patterns, notes, mixer. Pure C++ |
| `src/engine-juce/src/project` | Song player (scheduling, mixer, meters, metronome) and built-in instruments |
| `src/assistant` | The co-producer: song tools, the tool-use loop, and the Claude, Gemini and local-model providers |
| `src/app` | The studio app: design system (`Theme`, `ui/`), views (`views/`), app state and undo (`Studio`), song files |
| `resources/fonts` | Inter, JetBrains Mono and Instrument Serif (SIL Open Font License 1.1) |
| `tests` | Core, model, song file, engine, song player and plugin hosting tests (no audio device needed) |
| `tests/fixtures` | Test-only CLAP and VST3 instruments built in CI (never shipped) |
| `docs/DECISIONS.md` | Architecture decisions and dependency licence register |
| `docs/DESIGN.md` | Design system: principles, looks, tokens, contrast rules |
| `tools/design` | WCAG contrast check for every look |
| `.claude`, `team`, `scripts` | Agent team pack (multi-agent-claude) with a Design Director role; see CLAUDE.md |
| `docs/planning` | Feature map, product concept, architecture, roadmap |

## Command line

- `--screenshots <folder>` saves a PNG of each view and quits (used by CI).
- `[song.mssong] --render <file.wav>` renders the demo song (or the given `.mssong` file) offline with verified Song Info tags and quits.
- `--version [file]` prints (or writes to a file) the semantic version, build number/attempt (or `Local build`), Git commit and package kind, and quits.
- `--crash-test` crashes on purpose shortly after starting, to check the crash notes (and the Windows minidump) in the logs folder.

## Principles

Original work, built with JUCE. Local-first and private (no telemetry; the only network use is the opt-in co-producer, which can also run on a local model), real-time safe audio thread, never lose a take, original design. Research uses public sources only; no proprietary software is reverse engineered.

## Licence

Copyright (C) 2026 Daniel Vizcayno.

Music Studio is free software: you can redistribute it and/or modify it under the terms of the
[GNU Affero General Public License, version 3](LICENSE) (AGPL-3.0-only). It comes with no warranty.

In plain words: you may use, study, change and share it. If you share a build, or a changed version,
you must share its complete source under the same licence. Why this licence, and how it fits JUCE and
the VST3 SDK, is in ADR-0054 in `docs/DECISIONS.md`.

Third-party components keep their own licences, all compatible with AGPLv3; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Every build carries these texts in a `Licences` folder
next to the app.
