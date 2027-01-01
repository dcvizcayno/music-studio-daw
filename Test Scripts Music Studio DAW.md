Manual QA test scripts for Music Studio: feature-coverage checklist · 7 December 2026 · **Execution status: Not run**

> **What this file is.** A checklist of user-facing features, written from the public repository and documentation of OpenDAW v0.1.31 (a GPL DAW) and cross-checked against the FL Studio and REAPER manuals, then run against Music Studio to measure feature coverage. Music Studio is not based on OpenDAW: no OpenDAW code was copied into it or used to write it. Where a case names the reference app's files or labels (for example `OpenDaw.log`), use Music Studio's equivalent. The scope section below describes the reference build the checklist was written from.

![Download Music-Studio-DAW.md](visualize\:fde1_bGliZmlsZV9sanN3cGEwQlBNSkl0WXNvVnVRT253_FileDrive_798a1023d218819186b0591bbfe3ef97)

Start with **SYS-01** for a single record-to-delivery smoke test. For a build qualification, run the P0 cases first, followed by P1 functional regression and P2 extended coverage. Each case has a starting condition, ordered actions and an observable pass condition. Log a separate result for each named variant, including each OS, format, effect, tool or driver exercised.

## Scope and references

The acceptance target is the glenwrhodes desktop application at commit `43f6f378dafe8f137f28049d19655207a4109adf`. The suite covers the user-facing features documented for that build and additional controls found in its source. Use the menus and shortcuts displayed by the target build. FL Studio and REAPER provide comparisons for musical behavior such as a comp boundary, a routed signal or a rendered range. Their product-specific commands and roadmap-only OpenDAW proposals carry no acceptance requirement. [OpenDAW repository](https://github.com/glenwrhodes/OpenDaw) · [Release v0.1.31](https://github.com/glenwrhodes/OpenDaw/releases/tag/v0.1.31) · [Pinned feature inventory](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/README.md)

The FL Studio cross-checks focus on arranging a clip, quantizing a note, arming an input, hearing a send and selecting an export format. [FL Studio Online Manual](https://www.image-line.com/fl-studio-learning/fl-studio-online-manual) · [Playlist](https://www.image-line.com/fl-studio-learning-content/fl-studio-online-manual/html/playlist.htm) · [Piano roll](https://www.image-line.com/fl-studio-learning-content/fl-studio-online-manual/html/pianoroll.htm) · [Recording Audio](https://www.image-line.com/fl-studio-learning-content/fl-studio-online-manual/html/recording_audio.htm) · [Mixer](https://www.image-line.com/fl-studio-learning-content/fl-studio-online-manual/html/mixer.htm) · [Export](https://www.image-line.com/fl-studio-learning-content/fl-studio-online-manual/html/fformats_save_export.htm)

The supplied REAPER PDF did not render during preparation. The publisher's HTML edition identifies itself as the same **User Guide v7.86, November 2026**. Sections 2.17–2.23 cover selections and routing, chapter 8 covers takes, §14.2 introduces notation, §18.5 covers writing automation and §21.3 covers rendering. [Requested PDF](https://dlx.reaper.fm/userguide/ReaperUserGuide786c.pdf) · [Official HTML edition](https://dlx.reaper.fm/userguide/html/)

## Test setup

Use a fresh QA profile, a writable project folder and **copies** of the audio fixtures. Save an untouched baseline before each destructive test. Use bar 1, beat 1 as time zero. A range “bars 2–4” starts at bar 2 and ends at the start of bar 4. At 120 BPM in 4/4 that range lasts four seconds. Keep the sample rate, pan law, monitoring path and render settings identical when comparing levels. Where instructions name a shortcut, use the platform binding shown in the menu.

| Fixture | How to prepare it |
| - | - |
| T • timing | Create an exactly 8 s, 48 kHz stereo PCM WAV. Put a short, distinct cue at every beat for four bars at 120 BPM. Vary the first cue of each bar and give the left/right channels distinct pitches. Keep peaks near −12 dBFS. Make MP3, FLAC, OGG and AIFF copies of the same performance. For sustained-tone variants use an 8 s 440 Hz tone at the same level. |
| W • waveform | Make an 8 s, 48 kHz stereo WAV. Use 440 Hz left and 880 Hz right, a unique transient between 1 s and 2 s, and a copy with a +0.05 full-scale DC bias. Keep a separate untouched master. For source comparisons decode both files to the same PCM representation before comparing. |
| M • MIDI | Prepare a two-bar fixture with MIDI pitches 60, 64, 67, 72 on channel 1 at quarter-note intervals, velocities 40, 64, 96, 112 and duration 0.5 beat each. Add percussion 36, 38 and 42 on channel 10 in bar 2. Include program and sustain changes. Save a multitrack Type 1 and an equivalent Type 0 file and list expected events in the run notes. |
| S • stems | Build tracks Kick, Bass, Guitar and Excluded. Route Kick and Bass to Band, Guitar straight to Master, and Excluded to None. Send Guitar and Bass to a shared return with a fixed linear delay, no modulation, and enough trailing silence to capture its decay. Use distinct sources. Give all paths headroom. |
| D • devices | Headphones, a loopback input or test interface and a MIDI controller or virtual MIDI source. For direct hardware routing use two independently measurable output pairs. Disable hardware direct monitoring unless a case calls for it. Measure round-trip timing first with five isolated pulses. |
| P • plugins | A known-good VST3 instrument and effect with preset recall and an automatable audible parameter. Record their versions and paths. Use the bundled Surge XT in its separate packaging test. |
| V • video | 10 s constant-frame-rate reference at 25 fps. Burn frame numbers into the image and flash at 2, 4 and 6 s (frames 50, 100 and 150 when numbered from zero). Put matching click cues on a separate guide-audio track. For format variants record the container and actual decoder/codec. |
| AI • online cases | A designated QA Anthropic key, supported model and synthetic project. Keep key values out of screenshots/log attachments. Record the model, prompt, visible tool names and state before/after. For offline handling use an invalid test credential or a disconnected QA session. |

### Measurement rules

- For same-rate, unprocessed PCM, compare decoded sample values and frame counts. For loopback alignment use the measured median latency and report the largest of the five calibration deviations as allowable device jitter. A one-frame stationary video seek tolerance at 25 fps is 40 ms.

- For a stem null test, add the aligned stems at unity, invert the reference and measure the residual peak. Use **−80 dBFS or lower** as this suite's proposed threshold for a deterministic float render with linear routing. Disable dynamics, saturation, normalization, dither, random modulation and duplicate Master processing for that comparison.

- Use **±0.2 dB** for static gains, **±0.5 LU** for integrated loudness and LRA, and **±0.3 dBTP** for true peak as QA comparison tolerances. Use identical start/stop times and meter settings. A time-varying reading needs synced capture. Record measured values on a miss.

- Mark an unmet result **Fail**, unavailable required hardware/service **Blocked**, and an inapplicable platform variant **N/A** with its reason. Keep **Not run** for unattempted cases. A blocked hardware variant does not invalidate completed software variants.

## Coverage index

| Script family | Cases | Baseline source | Workflow cross-check |
| - | -: | - | - |
| [ENV · Installation, projects and recovery](#env-installation-projects-and-recovery) | 8 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/README.md#project-management) | REAPER §§1.15, 1.18 and 2.1 |
| [ARR · Browser, timeline and editing](#arr-browser-timeline-and-editing) | 11 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/timeline/TimelineView.cpp) | FL Playlist · REAPER §§2.15–2.20 |
| [TRN · Transport, recording and comping](#trn-transport-recording-and-comping) | 7 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/README.md#recording-takes-and-comping) | FL Recording Audio · REAPER chs. 3 and 8 |
| [LOP · Live looper](#lop-live-looper) | 6 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/README.md#looper) | OpenDAW looper specification |
| [MID · Piano roll, MIDI and instruments](#mid-piano-roll-midi-and-instruments) | 10 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/pianoroll/NoteGrid.cpp) | FL Piano roll · REAPER MIDI editor |
| [SCO · Notation and score output](#sco-notation-and-score-output) | 4 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/sheetmusic/SheetMusicView.cpp) | REAPER §14.2 |
| [WAV · Waveform editor and source-file edits](#wav-waveform-editor-and-source-file-edits) | 5 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/audioclip/AudioClipEditor.cpp) | OpenDAW waveform editor |
| [MIX · Mixer, automation and meters](#mix-mixer-automation-and-meters) | 5 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/README.md#mixer-bottom-panel) | FL Mixer · REAPER §18.5 |
| [FX · Built-in effects](#fx-built-in-effects) | 5 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/effects/EffectSelectorDialog.cpp) | FL Mixer · REAPER §§2.10–2.14 |
| [RTE · Routing graph, matrix and sends](#rte-routing-graph-matrix-and-sends) | 6 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/routing/RoutingView.cpp) | FL Mixer · REAPER §§2.21–2.23 |
| [VID · Video timeline and preview](#vid-video-timeline-and-preview) | 2 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/timeline/VideoTrackLane.cpp) | OpenDAW video lane and player |
| [EXP · Mix, stems and export verification](#exp-mix-stems-and-export-verification) | 5 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ui/dialogs/ExportDialog.cpp) | FL Export · REAPER §21.3 |
| [AI · Assistant, analysis and hand splitting](#ai-assistant-analysis-and-hand-splitting) | 10 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ai/AiToolDefs.cpp) | OpenDAW assistant tool definitions |
| [SYS · End-to-end sessions and failure paths](#sys-end-to-end-sessions-and-failure-paths) | 4 | [OpenDAW](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/README.md#how-to-use-opendaw) | FL Recording Audio · REAPER chs. 3, 8 and 21 |

## ENV Installation, projects and recovery

### ENV-01 · Release packages

**P0 | Setup.** Clean OS profile for each package.

1. Install the Windows setup build and launch from Start. Separately extract and launch the portable ZIP. On macOS copy the app from the DMG. On Linux launch the executable x86_64 AppImage.

2. Open About, create a project and play a MIDI C4 on the default built-in piano.

3. Quit and relaunch. On Windows uninstall only the installer copy and reopen the saved project using the portable build.

**Pass when** Each package reports the intended build, opens the editor and produces sound. The saved project survives removal of the installed application.

### ENV-02 · Device selection and persistence

**P0 | Setup.** D with two supported buffer sizes and headphones.

1. Open Setup > Audio (Ctrl+,). On Windows repeat with each available WASAPI, ASIO and DirectSound backend. Select an output, 48 kHz and 256 samples where available.

2. Play T, change to a second supported buffer size, then restart the app. Compare displayed latency and saved settings.

**Pass when** Output is audible only at the chosen device. Rate and buffer are among that driver's options, displayed latency reflects the selected configuration, and the last supported configuration returns on restart.

### ENV-03 · Engine release and resume

**P1 | Setup.** D and T. Use an exclusive-capable driver to test device release.

1. Play T, stop, turn Engine off and let a second audio application open the device.

2. Close the second application, turn Engine on and replay the same clip.

**Pass when** The first app releases the device in exclusive mode. Transport resumes with the same project, clip and output, without requiring a relaunch.

### ENV-04 · New, Save, Save As and Open

**P0 | Setup.** Fresh launch, writable run folder.

1. Create a new project (Empty song). Add an audio track with + Track > Audio track, rename it Lead and import T at bar 2. Save As A.tracktionedit.

2. Change Lead to Double and Save As B.tracktionedit. Mute Double and use Save.

3. Close and reopen A and B in turn.

**Pass when** New (Empty song) starts with no tracks, no rack instruments and only the master channel, at 120 BPM and 4/4. A contains Lead at bar 2, unmuted. B contains Double at bar 2, muted. Both reference playable audio.

### ENV-05 · Recent list and failure to open

**P2 | Setup.** Eleven distinct disposable saved projects, numbered 01–11.

1. Open them in order. Reopen 05. Inspect File > Open Recent.

2. Move a disposable recently listed project outside its saved path and choose the old entry. Clear Recent Projects, then reopen an existing file normally.

**Pass when** The list holds at most ten distinct recent paths with the last used first. The missing file never opens an unrelated project. Clearing the menu leaves saved files intact.

### ENV-06 · Window layout and themes

**P2 | Setup.** Project with 12 tracks assigned distinct palette slots and one reversible clip move.

1. While playing, cycle all 12 themes listed in the baseline README. Inspect selected clips, record arm, meters, text and each palette slot.

2. Hide/show the View panels, undock and resize a panel, resize the window and restart. Undo the clip move before the restart.

**Pass when** Themes update immediately across the window, palette-based track colours stay coordinated and undo still targets the clip move. The selected theme and saved panel geometry return. View ticks match visibility.

### ENV-07 · Autosave and recovery

**P0 | Setup.** Disposable profile, two named projects. Keep an untouched saved baseline for each.

1. In A add a clip after the last manual save. Wait for a new autosave artifact with a later timestamp. End only this test instance without a normal quit.

2. Relaunch, inspect recovery names and times, restore A and play the clip. Repeat on B, choosing discard.

3. Reopen both manual baseline files separately.

**Pass when** Restored A includes the edit present at the autosave checkpoint. Discarded B no longer prompts for that recovery entry. Original manual files retain their last explicitly saved contents unless overwritten by the tester.

### ENV-08 · Run logs and crash diagnostics

**P2 | Setup.** Windows installed and portable builds in separate test locations. A genuine QA crash or a crash-enabled diagnostic build for the dump variant.

1. Launch, quit and relaunch. Compare current and previous log timestamps on each build.

2. After a controlled diagnostic crash, inspect the new dump and crash summary before starting another run.

**Pass when** OpenDaw\.log and OpenDaw\.prev.log identify successive sessions. Writable portable location uses the executable directory, protected install uses the per-user log directory. Crash produces OpenDaw-crash.dmp and a summary. Ordinary process termination alone does not qualify as the crash variant.

## ARR Browser, timeline and editing

### ARR-01 · Media browser and imports

**P0 | Setup.** T and M, plus a text file in a fixture directory.

1. Visit Home, Desktop, Documents and Music using browser shortcuts. Browse to the fixtures.

2. Drag each WAV, MP3, FLAC, OGG, AIFF, MID and MIDI variant to bar 2. Repeat a WAV and MID via File > Import. Play each solo.

**Pass when** The browser filters ordinary non-media files. Audio shows waveforms and MIDI shows a note preview. Each drag lands on the intended lane and snapped time. File import yields playable media of the expected type.

### ARR-02 · Smart tool and snap

**P1 | Setup.** Two tracks with separate copies of T.

1. Choose Smart using toolbar, Edit menu and key 1 with timeline focus. Move a clip across lanes and between bars under Off, Bar, 1/2, 1/4, 1/8, 1/16 and 1/32.

2. Trim both lower edges, then Alt-drag to slip an identifiable pulse inside a trimmed clip. Drag its gain readout down by 6 dB and double-click to reset.

**Pass when** Movement follows the chosen grid and lane. Trim and slip change the audible source window without changing the original file. Slip holds clip edges fixed. Gain changes peak and waveform height, then returns to its starting value.

### ARR-03 · Range splits, replacement and ripple

**P0 | Setup.** Three tracks of continuous four-bar material, plus a short clip at bar 6 on every track.

1. With Range (2), select bars 2–4 across the first two tracks. Split with S. Undo. Copy the range and paste at bar 5 on those tracks.

2. Restore the fixture before each variant. Cut, ordinary Delete, Shift+Delete, and Delete with Ripple Editing enabled. Press Esc to clear the range.

3. Right-click the range to set loop or punch bounds.

**Pass when** Splits land at both edges on the two selected tracks. Range paste replaces destination content for the copied duration. Ordinary deletion leaves the two-bar gap. Ripple moves later material on affected tracks two bars earlier. Track 3 remains a control. Ruler bounds match the range.

### ARR-04 · Razor, pen, eraser and history

**P1 | Setup.** Two overlaid-in-time audio tracks and an empty MIDI track.

1. Click one audio clip with Razor (3) at bar 2. Undo and Shift-click at the same point.

2. Draw a two-bar MIDI clip with Pen (4), erase it with Eraser (5), then undo and redo the erase.

3. Use Smart and the split toolbar button on a selected clip at a new playhead position.

**Pass when** Single cut splits one clip, Shift-cut splits all intersecting tracks. The MIDI clip takes the drawn extent. History restores and removes that clip. Toolbar split uses the playhead.

### ARR-05 · Clip clipboard and selection

**P1 | Setup.** Two identifiable clips after bar 3 and one before it.

1. Set cursor between the early clip and the later pair. Use Select Clips After Playhead, then copy and paste at bar 9.

2. Cut a pasted clip and paste at bar 12. Try Duplicate, custom clip colour, Select All, Delete and Backspace on separate passes.

**Pass when** Only later clips enter the first selection and their spacing survives paste. Cut moves the chosen material. Duplicate adds a playable copy. A custom colour identifies the chosen clip. Both delete keys remove exactly the selected scope.

### ARR-06 · Loop edges, fades, shapes and overlap

**P1 | Setup.** T with sharp attacks plus two different overlapping audio phrases.

1. Ctrl-drag a clip's right edge across three iterations. Separately extend a browser-dropped loop by its edge. On a non-looping instance extend its trim beyond the file.

2. Drag top-corner fades. Overlap two clips and audition each fade shape (linear, fast, slow, S-curve), then disable crossfading on one clip.

**Pass when** Loop iterations repeat the source on time. Non-loop trim ends at available audio. Fades follow their handles and shape. The overlap transition changes when crossfading is toggled. PCM of the source is unchanged.

### ARR-07 · Nudge, zoom and lane alignment

**P1 | Setup.** Many tracks and a project extending past the viewport.

1. Select two clips and nudge a full and quarter grid step in both directions. Clear clip selection and nudge a time range.

2. Zoom horizontally and vertically, scroll to the last track, collapse and expand alternate headers and reorder one from the header and one from the mixer.

**Pass when** Each movement equals its selected increment. Range-only nudge moves the range. Labels, clips, meters and mixer strips continue to identify the same track after scrolling and reordering.

### ARR-08 · Folders and collective controls

**P1 | Setup.** Three tracks with distinct sounds.

1. Create and rename a folder. Move two tracks into it. Collapse, expand and drag-reorder the folder.

2. Use folder mute and solo while the third track plays. Move one child back to Root Level. Delete the folder on a copy, leaving one track inside.

**Pass when** Visibility follows folder state. Mute/solo affects the intended members. The track moved to root keeps its media. Deleting the folder returns the remaining child to root level with its clips intact.

### ARR-09 · Markers and tempo map

**P1 | Setup.** Four bars of quarter-note MIDI at 120 BPM.

1. Show Marker/Tempo Lane, add and rename a marker at bar 2, then move it. Insert a tempo point at bar 3 and set 60 BPM.

2. Play across the point and measure the intervals. Save and reopen. Remove that tempo point and the marker.

**Pass when** Marker and tempo point retain their positions after reopening. Clicks are 0.5 s apart before the change and 1 s apart after it. Removing the extra tempo point restores uniform timing.

### ARR-10 · Freeze and bounce

**P1 | Setup.** M on an instrument with a fixed patch and an audible insert.

1. Render a reference. Freeze and replay the track, then unfreeze and change a MIDI note.

2. From the track context menu bounce the MIDI track to audio. Solo the resulting waveform and compare pitch, timing and duration with the edited performance.

**Pass when** Freeze preserves the performance. Unfreeze restores editable live processing. Bounced audio includes the changed note and follows the same arrangement without simultaneous doubling when soloed.

### ARR-11 · Track types and removal

**P1 | Setup.** A fresh session with one identifiable clip on each existing track.

1. Use the Edit menu and blank-lane context menu to add audio and MIDI tracks, then create a bus in Routing. Identify the AUDIO, MIDI and BUS header badges, default colours, nameplates and available inputs and outputs.

2. Remove a selected disposable track using Edit, reverse the edit and repeat via its context menu.

**Pass when** Each action adds the correct track type. Strip and lane identities agree. Only the chosen track disappears and undo restores its clips at their original positions.

## TRN Transport, recording and comping

### TRN-01 · Transport, meter and count-in

**P0 | Setup.** T and an armed loopback track on D.

1. Play, pause, resume, stop and return to start. Click the ruler with snap on, then drag between divisions to scrub.

2. Type and scroll the tempo at 20, 120 and 300 BPM and try an out-of-range entry. Set 3/4, then 4/4. Run each count-in choice (one beat, two beats, one bar and two bars) with the click audible.

3. At 120 BPM in 4/4 seek to bar 3, beat 1.

**Pass when** Counter shows 4.000 s at bar 3 in the constant-tempo example. Pausing holds position, scrubbing is continuous, click follows meter. Count-in delivers 1 or 2 beats, or 4 or 8 beats in 4/4, before capture. UI keeps manual tempo within its allowed range.

### TRN-02 · Audio and MIDI capture

**P0 | Setup.** D with isolated audio and MIDI inputs, headphones, and two unarmed control tracks.

1. Choose an audio input, arm one audio track and record four distinct pulses. Stop and disarm.

2. Arm only a MIDI track, play four pitches with differing velocities and release each note.

3. Watch live waveform/note previews, then reopen both recorded clips and replay from the start.

**Pass when** Only armed destinations acquire the intended media. Live previews grow with the playhead. Recorded audio has four pulses. MIDI has four matched note attacks/releases and their velocity ordering.

### TRN-03 · Monitoring and recording offset

**P1 | Setup.** D loopback with direct monitoring off. Use headphones and one isolated input path.

1. Cycle Off, Auto and Always with the track armed and unarmed.

2. Record the same loopback pulse at zero offset and again after a 20 ms offset change. Read onset times in a sample editor. Restore the initial offset.

**Pass when** Off is silent through the app, Auto follows arm and Always passes the selected input. The two recordings differ in placement by about 20 ms in the direction described by the control. Source spacing remains constant.

### TRN-04 · Loop takes and partial last pass

**P0 | Setup.** Loop bars 2–4, one armed audio track, input with spoken numbers.

1. Set in/out using I and O. Say one on pass 1, two on pass 2 and three during part of pass 3. Stop before pass 3 ends.

2. Inspect pass numbers, previous-pass ghost preview and automatically opened take lanes. Play the track and audition each take.

**Pass when** All three recordings remain accessible. The last full pass, two, plays by default. The short pass never silently replaces it. Bright lane regions correspond to audible material.

### TRN-05 · Comp selection and cleanup

**P1 | Setup.** Two full takes with distinguishable phrases on either side of bar 3.

1. Choose all of take 1 with its check mark. Drag the second half from take 2 onto the comp. Listen through the join.

2. Select all of take 2 by double-click. On independent copies delete a single unused take, then use delete-unused-takes.

**Pass when** The first comp plays 1 then 2 without a gap or sharp click. Full selection switches both halves. Cleanup only removes the intended take material and the remaining comp still plays.

### TRN-06 · Punch, pre-roll and post-roll

**P0 | Setup.** Existing four-bar clip, replacement input with a different tone.

1. Set ruler range to bars 2–3. Enable Loop and then Punch. Choose one bar of pre-roll and one of post-roll. Record through the entire cycle.

2. Listen before, inside and after the red range. Inspect previous take, then re-enable Loop.

**Pass when** Switching modes leaves only one enabled. Playback includes the rolls, replacement audio occupies exactly bar 2, and material outside that bar is preserved. The earlier recording remains available as a take.

### TRN-06b · Recording over a clip: Layer, Tape and Lanes

**P0 | Setup.** An eight-bar recording on one track, and an input that sounds different.

1. In Recording options choose Tape. Record over bars 3 to 4. Listen, press Undo, listen again, then Redo.

2. On a copy of the track choose Lanes. Record over bars 3 to 4, then over bars 4 to 6. Drag across each lane under the track, then press Play on one lane.

3. On another copy choose Layer and record over bars 3 to 4.

4. Save, reopen the song and restart the app.

**Pass when** Tape plays only the new sound in bars 3 to 4 and the old sound elsewhere, and Undo restores it. Lanes shows Original, Take 2 and Take 3 in one group, and each lane can be chosen where it has sound. Layer plays both. The song sounds the same after reopening and the mode is remembered.

### TRN-06c · Recording a MIDI keyboard

**P0 | Setup.** A MIDI keyboard, one instrument track and no armed audio track.

1. Select the instrument's track and open Piano. Play, press Record, play four bars and stop.

2. In Pattern mode, drag a one-bar pattern clip to eight bars. Then record past the end of a one-bar pattern and stop. Repeat with Pattern mode: keep recording until I stop turned off.

3. In Lanes, record twice over the same bars. Press Play on each lane.

4. Close Music Studio, open the keyboard in another program, then start Music Studio. Close the other program and wait ten seconds.

5. Switch one keyboard off in Setup > MIDI and restart the app.

**Pass when** the notes land on the instrument's own track and appear while playing, with no audio file made. The piano roll becomes eight bars long; recording runs on until Stop with no pass on top of another, and with the option off it loops and adds. The piano roll shows the notes of the lane that plays. The busy keyboard is named, then reconnects without a restart. The keyboard switched off stays off.

### ARR-AUT · Automation length and shapes

**P0 | Setup.** An eight-bar song with a volume automation lane and three points.

1. Add a clip that ends at bar 12. Drag the lane's right edge to bar 6, play past it, then drag it back out.

2. Drag the lane by its title bar. Undo. Choose Length follows the song in its menu.

3. Drag the ring on a segment. Right-click a point and try every shape. Type in a value.

4. Save, reopen and export the song.

**Pass when** the lane ends with the song and follows it to bar 12, resizing loses no points, the last value holds after its end, every shape is heard as drawn, and the reopened song and the export sound the same.

### TRN-07 · Metronome, panic and device interruption

**P1 | Setup.** Sustaining MIDI instrument with an independent audio clip.

1. Toggle click during playback, hold a MIDI note and use Transport > MIDI Panic or Ctrl+Shift+P.

2. With headphones at low level, stop, disconnect a removable test input, select an available device and replay.

**Pass when** Click follows the toggle. Stuck or sustained notes cease across active channels and subsequent notes sound normally. Loss of input does not corrupt existing audio or MIDI.

## LOP Live looper

### LOP-01 · Pad lifecycle and performance capture

**P0 | Setup.** D and headphones, empty project, fixed 120 BPM and 4/4.

1. Open View > Looper. Record two bars into pad 1, close its loop, bring in pad 2 a bar later and drop pad 1 for a bar. Stop without pressing the DAW Record button.

2. Compare live entry/exit times with the two timeline tracks. Play them, undo once, then redo.

**Pass when** Pad states and progress rings follow the performance. Two named tracks contain audio only in their sounding windows. Playback recreates that arrangement and one project undo removes the stopped take as a unit.

### LOP-02 · Free tempo and fixed lengths

**P1 | Setup.** D with an external click at 120 BPM.

1. Enable first-loop tempo, perform eight equally spaced beats over four seconds and close on the next downbeat. Record the next pad.

2. Switch to fixed project tempo with one-bar count-in, run automatic stops at 1 and 16 bars, then close a free-length recording by hand.

**Pass when** The inferred tempo and chosen beat/bar count reproduce the measured first-loop length. Later pads stay in phase. Fixed-tempo count-in precedes capture, and automatic stops match their selected lengths.

### LOP-03 · Beat, bar and loop launch

**P1 | Setup.** Two-bar reference loop and a stopped second pad.

1. In each Start/stop on mode queue pad 2 midway to the next boundary. Repeat a tap immediately after a beat and record the accepted boundary.

2. Repeat for stopping. Use the blinking pending indicator and compare timeline transients with the reference.

**Pass when** Mid-interval taps resolve at the chosen beat, bar or loop boundary. A tap inside the app's late-tap grace window counts at the intended beat. Stops follow the same quantization without accumulating phase error.

### LOP-04 · Overdub, history, groups and one-shots

**P1 | Setup.** Two populated pads and headphones.

1. Shift-click one playing pad, add a spoken layer and end the overdub. Use pad Undo Layer and Redo Layer, then repeat using looper-focused Ctrl+Z/Y.

2. Put two pads in group A and trigger them in turn. Repeat in groups B, C and D. Run one as a one-shot and clear a disposable pad.

**Pass when** Undo removes only the added layer and redo restores it. A group allows one member to play at a time. One-shot plays once. Clearing one pad leaves the others available.

### LOP-05 · Pad bank, hotkeys and recall

**P1 | Setup.** At least two populated pads and a free input.

1. Switch between 8 and 16 pads and record pad 16 with the mouse. Exercise keys 1–9, 0, Shift+number, Space and Esc with looper focus.

2. Rename a loop track, set its fader and add delay. Save/reopen. Compare pad playback, then timeline playback. Play unrecorded input during a pass, then repeat while recording it on a normal armed track.

**Pass when** Hidden-bank contents return. Keys target the indicated pad or transport action. Pad audio, track name, level and FX persist. A live input outside a pad appears in the arrangement only when explicitly recorded.

### LOP-06 · Hear input and alignment

**P1 | Setup.** D with no speaker-to-microphone path and direct monitoring off.

1. With track monitoring off, toggle Hear Input and observe the looper meter and headphone output.

2. Feed regular pulses, record one pad with known device latency and record again after a calibrated recording-offset change.

**Pass when** Meter shows the selected input, monitoring follows Hear Input, and rendered pad attacks align to the reference within the measured loopback tolerance. The offset change shifts capture predictably.

## MID Piano roll, MIDI and instruments

### MID-01 · MIDI import, channels and empty clips

**P0 | Setup.** M as both .mid and .midi, multi-track Type 1 and single-track Type 0.

1. Import each onto an empty MIDI track. Open the resulting imported material and inventory pitch, time, length and channel against M.

2. Create an empty clip via lane context menu, then draw a second with Pen and add one note to each.

**Pass when** Merged playback preserves all intended parts and their timing. Newly created clips start empty, and editing one leaves the other unchanged.

### MID-02 · Note entry, clipboard and focus

**P0 | Setup.** Fresh two-bar MIDI clip with Piano Roll focused.

1. Use Ctrl-click, double-click, pencil and Add Note Here to enter four notes. Drag one to another pitch, resize another, select two and copy, paste, duplicate and cut.

2. Select All, delete using both supported keys on separate passes and undo. Repeat a selection using the context menu. Audition the keyboard.

**Pass when** Displayed pitches, starts, lengths and counts match each action. Undo restores deleted notes. Shortcuts affect notes inside the editor and leave timeline clips in place.

### MID-03 · Grid, quantize and swing

**P1 | Setup.** Eight eighth notes, one deliberately late, fixed tempo and Piano Roll focus.

1. Try each available snap division, including triplets and Off. Zoom and verify placement on the same beat.

2. Apply quantize to selected late notes at 100% strength and then a partial strength on a fresh copy. Set Swing above neutral on a straight eighth-note phrase.

**Pass when** Grid positions follow each division. Full quantize lands on the selected grid, partial strength moves toward it. Swing changes the offbeat position while preserving downbeats and note order.

### MID-04 · Transforms and humanize

**P1 | Setup.** An asymmetric four-note phrase with gaps, plus one unselected control note.

1. Transpose by a semitone and an octave, including notes near MIDI limits. Reverse timing and try Legato on clean copies.

2. Apply Humanize with modest displayed bounds. Log original and resulting values, then undo.

**Pass when** Transposition preserves durations and valid pitches 0–127. Reverse reverses temporal order. Legato extends notes to following starts where applicable. Humanized timing/velocity stay within chosen ranges and the control note is unchanged.

### MID-05 · Velocity, CC and channel visibility

**P1 | Setup.** Two-channel MIDI fixture, notes at different velocities and a sustain-aware instrument.

1. Set two velocities to widely separated values and replay. Draw ramps/freehand in CC1, 7, 10, 11, 64 and an additional chosen CC.

2. Toggle channel eyes singly and together, rename a channel, switch editing channel and zoom. Verify note/CC ownership by isolating channels.

**Pass when** Velocity ordering is audible on the reference patch. Intended controller numbers, values and positions survive reopening. Visibility changes only the display. A new edit belongs to the selected channel.

### MID-06 · Step record and musical typing

**P1 | Setup.** Empty clip, instrument enabled, computer keyboard focus in the piano roll.

1. Enable Musical Typing, play and release adjacent mapped keys. Enable Step Record and enter three pitches at a fixed grid interval.

2. Disable both and type into a text field. Compare to a real-time MIDI recording in a separate clip.

**Pass when** Keys audition distinct pitches. Step-entered notes advance by the selected step. Typing into text after exit creates no notes and releases leave no hanging voice.

### MID-07 · Built-in sound set and drums

**P1 | Setup.** Default installation without user VSTs and one MIDI track.

1. Play a new track, then enumerate the instrument menu by family. Audition each of the 128 base GM programs, every listed variation and all 12 kits with the same phrase. Log missing or silent entries individually.

2. On each kit inspect piano-roll key labels for MIDI 36, 38 and 42. Reopen on a non-default patch.

**Pass when** New track sounds as Grand Piano. Selections produce the named family or kit and keep their identity on reload. Drum notes identify kick, snare and closed hi-hat in the kit range.

### MID-08 · GM program changes and output channel

**P1 | Setup.** M with two program changes and percussion on channel 10.

1. Enable Follow MIDI Program Changes, play both program changes and the channel-10 pattern.

2. Disable follow, choose one fixed patch, then select channels 1 and 16 independently from the mixer strip using a channel-aware test instrument.

**Pass when** Follow mode tracks the programmed timbres and treats channel 10 as drums. Fixed mode keeps the chosen patch. Channel selection directs outgoing MIDI to the chosen channel.

### MID-09 · VST3 scan, cache and native editors

**P0 | Setup.** P instrument and effect installed in a supported VST3 location.

1. Scan, search for the instrument, assign it to a MIDI track and open its native editor. Change preset. Add the VST3 effect beside a built-in insert.

2. Close/reopen editors, rescan and restart. On Windows inspect plugin-cache.xml in the application's AppData location. Remove a test-only plugin while closed and reopen a copy.

**Pass when** Cached entries return without duplicates. Instrument and effect perform their respective roles and restore saved state. An unavailable plugin leaves other tracks usable and its absence identifiable.

### MID-10 · Bundled Surge XT

**P1 | Setup.** Standard distribution with bundled content, no separate system installation of Surge XT.

1. Select Surge XT Synth from the instrument menu. Play a sustained chord, change patch using its browser and arrows, then alter a clearly audible parameter.

2. Save/reopen and open its VST editor from the track or mixer. Check the factory patch browser and packaged wavetables/skins.

**Pass when** Editor opens, selected presets produce different audio, and the saved patch/parameter returns. The bundled synth and its content can be used on a clean installation.

## SCO Notation and score output

### SCO-01 · Grand staff and durations

**P1 | Setup.** M plus notes below/above the staves, a chord, dotted rhythms and a silent beat.

1. Double-click the MIDI clip and select Sheet Music. Inspect treble/bass placement, beams, ledger lines, bar numbers and rests.

2. Use notes of whole, half, quarter, eighth and sixteenth duration and dotted examples. Zoom and drag-pan to later bars.

**Pass when** Symbols and rests account for each measure. Pitches and durations match the prepared score. Zoom/pan preserve the same musical content and both Piano Roll and Sheet Music refer to the selected clip.

### SCO-02 · Key spelling and editable markings

**P1 | Setup.** A C-major clip containing F, an accidental, and a sustained note.

1. Cycle through the 15 key-signature entries. In C toggle Prefer Flats, then select a note and apply Sharp, Flat and Natural on fresh copies.

2. Apply staccato, tenuto, accent, marcato, fermata and staccatissimo. Clear articulations, delete a selected note and inspect the piano roll. Save/reopen a marked copy.

**Pass when** The signature and enharmonic labels follow the selection. Accidental edits change the intended pitch. Markings are attached to the selected note and can be cleared. Deleting a note also removes it from MIDI.

### SCO-03 · Printing and PDF export

**P1 | Setup.** Long score with early and late identifiable notes, printer or virtual print queue.

1. Export sheet music to PDF and open it independently. Print the same score to a test queue or virtual printer.

2. Cancel each dialog on a second pass. Inspect every page at readable zoom.

**Pass when** First and last measures are present in order. Clefs, markings and noteheads remain legible without cropped staves. Canceled jobs produce no new completed output.

### SCO-04 · AI phrase generation and clearing

**P2 | Setup.** AI and a two-staff phrase with rests.

1. Use Generate Phrasing. Inspect returned marks against the clip extent and each staff. Save and reopen, then Clear Phrasing.

2. Repeat with an invalid QA key and inspect status.

**Pass when** Successful marks remain associated with the score across reload and disappear on Clear. MIDI notes survive both operations. An error returns control without partial spurious marks.

## WAV Waveform editor and source-file edits

### WAV-01 · Editor controls and source protection

**P0 | Setup.** Two timeline references to the same disposable stereo W file. Keep separate master PCM and hash.

1. Open Audio Clip by double-click. Try selection with Off, quarter-beat, half-beat, Beat and Bar. Toggle combined and separate L/R views, zoom, play from start, pause and stop.

2. Try destructive Silence, decline the warning and compare the working file. Accept on a fresh attempt, inspect both references, then use editor Undo and Redo.

**Pass when** Info bar identifies the file, format, BPM, beats and duration. Cursor and playback follow clip time. Decline preserves PCM. Accepted silence affects the shared source as disclosed. Undo restores original decoded samples and redo restores silence.

### WAV-02 · Clipboard and insert silence

**P1 | Setup.** W, 48 kHz, selection from 1.000 to 2.000 s with snap off.

1. Start from fresh W for each operation. Copy a second and paste at the end, cut that second, delete it, then insert 0.500 s of silence at 1.000 s.

2. Inspect durations, inserted samples and content immediately outside the edits. Undo each variant.

**Pass when** Copy alone leaves the source intact. Paste adds 48,000 frames, cut/delete remove 48,000 and insertion adds 24,000 silent frames. Unaffected material stays in the original order.

### WAV-03 · Selection processing

**P1 | Setup.** Fresh W for each operation. Select an interior region with a distinctive transient.

1. Run silence, fade in, fade out, normalize, reverse and a −6 dB volume change separately. Measure the region and samples immediately outside it.

2. Undo and redo each variant using the editor controls.

**Pass when** Duration is preserved. Respectively the region is silent, rises, falls, reaches the chosen normalization target, plays in reverse, or falls by 6 dB. Samples outside selection match the control apart from destination format rounding.

### WAV-04 · Channel processing, DC and crossfade

**P1 | Setup.** Stereo working source with 440 Hz left, 880 Hz right, a DC-biased region and an abrupt edit point.

1. Use Swap Channels and Mix to Mono on fresh copies. Remove DC offset on the biased material.

2. Use Crossfade at Point on the abrupt join and inspect it at sample zoom. Undo each operation.

**Pass when** Swapping exchanges spectral peaks. Mono combines the two signals. DC removal reduces the mean of the processed region toward zero. The crossfade smooths the join and editor undo recovers the prior audio.

### WAV-05 · Clip gain, bake, reverse and tempo

**P1 | Setup.** An uncompressed loop with known 120 BPM, source peak below −12 dBFS and countable attacks.

1. Set gain +6 dB, try clip normalize and inspect source before baking. Bake gain and separately bake timeline fade handles.

2. Toggle loop and reverse, enter source BPM then enable Auto with project at 100 BPM. Compare timing and info readouts.

**Pass when** Clip settings are audible before bake without changing source PCM. Baking commits the corresponding gain/fade once without doubling it on playback. Reversal flips attack order, loop repeats, and tempo matching aligns known beat spacing with the new tempo.

## MIX Mixer, automation and meters

### MIX-01 · Strip/header synchronization

**P0 | Setup.** Two tracks playing distinguishable tones, Master at unity.

1. Change volume in the header, type an exact −6 dB into the mixer readout and pan from hard left to right. Compare both views and Master L/R meters.

2. Toggle mono, mute, solo and arm in alternating views. Rename and recolour one track, collapse it and scroll to its mixer strip.

**Pass when** Both surfaces display the same state for the same track. Measured level falls by 6 dB from the same pan position. Stereo image follows pan/mono. Selected mute/solo combination determines audible tracks. Master controls the combined output.

### MIX-02 · Automation breakpoints, curves and bypass

**P0 | Setup.** A sustained T and a two-note M, distinct tracks.

1. Open a volume lane, double-click three breakpoints and drag its middle point. Resize the lane and bend one segment.

2. Draw a pan curve freehand. Box-select and move two points, switch parameters and bypass volume only.

3. Play and render twice, before and after bypass. Reopen both lanes.

**Pass when** Points and curves stay at their intended times. Bypassing volume suppresses only its envelope while pan still moves. Playback and render reproduce the active curves. Resizing or hiding a lane preserves its contents.

### MIX-03 · Read, Touch, Latch and Write

**P1 | Setup.** Saved four-bar fader ramp on a test track. Start with a fresh copy for each mode.

1. Play in Read. Then repeat in Touch and Latch, moving the fader during bar 2 and releasing before bar 3.

2. In Write move the control through bars 1–3, stop, change to Read and replay. Inspect recorded breakpoints before, during and after the gesture.

**Pass when** Read follows existing values. Touch writes during the gesture and returns to the prior envelope. Latch holds the released value until stopped. Write replaces the values in the written interval. Replay follows the new data.

### MIX-04 · Insert and VST parameter automation

**P1 | Setup.** A sustained tone, one built-in filter and P with an audible automatable parameter.

1. Select built-in cutoff, draw a low-to-high sweep and render. Select the VST parameter and draw the opposite sweep.

2. Bypass each lane in turn, then bypass its insert. Save/reopen and compare the dry and processed intervals.

**Pass when** Correct parameters move in the native/editor UI where exposed. Each sweep changes its intended frequency band. One bypass leaves the other active. Saved automation is still attributed to the original plugin instance.

### MIX-05 · Live loudness, targets and reset

**P1 | Setup.** At least 30 s of fixed non-silent programme with a loud section. Independent BS.1770 meter.

1. Play from start. Compare integrated, short-term, momentary, loudness range and true peak with the independent meter at matched windows.

2. Change target between −14, −16 and −23 LUFS, press Reset, stop/start and feed a near-full-scale peak above −1 dBTP.

**Pass when** Target change changes the displayed distance without changing PCM. Reset and new playback begin a fresh measurement. True-peak warning follows threshold. Use the meter tolerances below and do not read LRA on a short impulse.

## FX Built-in effects

### FX-01 · Chain controls and isolation

**P1 | Setup.** Two identical dry tracks, with only one selected for insert editing.

1. Search for each built-in in Add Effect. Add two serial inserts from the panel and one via a mixer FX slot. Adjust exposed controls, bypass one, remove another, then select the dry track and reopen the project.

**Pass when** The panel follows track selection. Only enabled inserts process their assigned track, and settings, bypass and remaining chain order survive reopening.

### FX-02 · Reverb and delay

**P1 | Setup.** A single impulse followed by several seconds of silence. Test each insert separately.

1. Increase reverb room size and wet mix, then alter damping.

2. In Delay use Free at 250 ms, then Sync at a quarter note. Compare repeats at 120 and 60 BPM, vary feedback and mix, and bypass.

**Pass when** Reverb produces a decaying tail whose level and high-frequency decay respond to controls. Delay taps are approximately 250 ms in Free and approximately 500/1000 ms for the two synced tempos. Increasing feedback extends repeats. Bypass restores the dry impulse.

### FX-03 · EQ and low-pass filter

**P1 | Setup.** Equal-level tone bank at 100, 500, 2000 and 8000 Hz.

1. Apply a boost then a cut in each EQ band, inspecting the spectrum at the band frequency.

2. On a fresh copy lower and raise the low-pass cutoff. Compare output with bypass at matched gain.

**Pass when** EQ changes the targeted bands in the selected direction. Lowering cutoff attenuates high tones more than lows and reopening cutoff restores highs.

### FX-04 · Compression and pitch shift

**P1 | Setup.** Alternating quiet/loud tone bursts plus a separate sustained 440 Hz tone.

1. Lower threshold and increase ratio on the bursts. Adjust attack and release and compare envelopes at matched output gain.

2. On 440 Hz select +12 and −12 semitones on fresh passes.

**Pass when** Compression reduces above-threshold level contrast, and the onset/recovery shape responds to attack/release. Shifted fundamentals are approximately 880 and 220 Hz, with the clip still at its arrangement position.

### FX-05 · Chorus and phaser

**P1 | Setup.** Sustained harmonic-rich chord and solo test track.

1. Apply Chorus, sweep rate, depth and mix and capture an A/B. Repeat for Phaser, changing rate, depth and feedback.

2. Set dry/bypass and inspect the same passage.

**Pass when** Chorus adds modulated doubling whose speed and depth follow controls. Phaser produces moving frequency notches, with stronger resonance/character as feedback changes. Dry or bypass returns the original passage.

## RTE Routing graph, matrix and sends

### RTE-01 · Nested buses and direct outputs

**P0 | Setup.** Two distinguishable sources, two buses and D with a second output pair for hardware variant.

1. Route both tracks into Bus A, Bus A into Bus B and Bus B into Master. Lower Bus A by 6 dB.

2. Route one source directly to hardware pair 2, then to None, then back to Master. Inspect graph, matrix, meters and export.

**Pass when** Nested gain affects both sources once. Direct hardware audio reaches only its assigned pair and bypasses Master. Disconnected audio is silent. Both alternate paths are excluded from the Master render.

### RTE-02 · Aux levels, tap point and polarity

**P1 | Setup.** One source, dry Master path and an empty unity-gain bus return. Measure bus solo or capture its output.

1. Add an aux send using the mixer. Try −60, −6, 0 and +6 dB. Mute the send while the dry track plays.

2. Lower source fader 12 dB in pre- and post-fader modes. At unity with aligned identical dry/return paths, invert send polarity and compare to normal.

**Pass when** Send level changes only the return. Pre-fader return remains steady and post-fader follows the 12 dB change. Send mute leaves dry audio. Polarity flip reverses the return and reduces the aligned sum.

### RTE-03 · Graph patching and live indicators

**P1 | Setup.** Two audible tracks, an input and an existing bus.

1. Drag OUT and SEND cables to allowed and invalid jacks. Drop on empty space to create a bus or effects bus. Move one plugged end, then unplug it.

2. Scroll a send cable to adjust its label, double-click it, and compare its value with the mixer. Mute/solo a node while observing meters and cable animation.

**Pass when** Valid destinations highlight and preview describes the action. Changed endpoints carry the test signal to the new destination only. Dashed send labels agree across views. Muted or soloed-out nodes lose active signal indication.

### RTE-04 · Effects returns and batch routes

**P1 | Setup.** Three dry tracks.

1. Create each offered Reverb, Delay, Chorus and Phaser effects bus. Check its effect settings.

2. Multi-select two tracks in the graph. First route both into one new subgroup, then on a clean copy send both to an effects bus. Check the third track in each run.

**Pass when** Each effects bus starts with the named effect fully wet. Group routing replaces outputs, batch sends preserve dry outputs, and the unselected track remains independent.

### RTE-05 · Matrix, layout and node menus

**P1 | Setup.** Tracks A and B, bus FX, graph and matrix visible in turn.

1. Choose output cells, add a send in SEND TO and drag/scroll its gain. Open graph node menus to set input/output, rename, show effects and toggle mute/solo.

2. Rearrange nodes, Save, reopen, Auto Layout then Zoom to Fit. Delete a disposable bus from its menu.

**Pass when** Graph and matrix agree on the single primary output and separate sends. Saved node positions return. All active nodes fit after layout. Deleting a bus leaves no live connection addressed to a missing node.

### RTE-06 · Sidechain and feedback rejection

**P0 | Setup.** Sustained bass, isolated kick pulses, compressor on bass and two buses.

1. Route kick OUT to the compressor SC jack. Compare bass envelope with key on/off and primary kick routing unchanged.

2. Set Bus A to B, then try B to A through a direct route and a send. Try a self-send. Repeat via graph and matrix where offered.

**Pass when** Bass ducks in time with the kick only with sidechain active. Invalid cycles are unavailable or refused, existing valid routes remain and the meters stay stable.

## VID Video timeline and preview

### VID-01 · Import, thumbnails and synchronized seeking

**P1 | Setup.** V with numbered flashes at known seconds, matching independent guide audio on a normal track.

1. Import using File > Import Video. Show Video Track and Video Player. Seek to three cue times while stopped and play across the cues.

2. Resize the preview and timeline lane. Close/reopen the project and seek again.

**Pass when** Thumbnails follow the timeline. Preview and timecode refer to the selected frame within one frame at stationary seeks. Playback stays aligned with guide clicks and resizing preserves aspect ratio.

### VID-02 · Replace, remove and file variants

**P1 | Setup.** V plus a second distinguishable clip and a file with an unsupported stream.

1. Run positive variants for decodable MP4, MKV, AVI, MOV, WebM and WMV fixtures offered by the import filter. Use the video-lane context menu to replace and remove.

2. Try the unsupported file, toggle the video track/player off and on, and replay normal project audio.

**Pass when** Each valid input shows its own frames and duration. Replacement clears stale thumbnails, removal clears the lane and invalid input does not disrupt unrelated audio. Hiding and showing an intact video preserves its timeline position.

## EXP Mix, stems and export verification

### EXP-01 · Lossless mix and range accuracy

**P0 | Setup.** Four-bar T, single instance from bar 1 to bar 5, at 120 BPM in 4/4, 48 kHz. No tails or Master inserts. Set Master unity and normalize off.

1. Export whole song to WAV float, loop bars 2–4 to WAV 24-bit and a time selection of bar 3 to WAV 16-bit. Disable dither for frame comparisons.

2. Open each file independently and read sample rate, frame count, first/last cue and channel order.

**Pass when** Durations are 8, 4 and 2 s. At 48 kHz these are 384000, 192000 and 96000 frames. Every expected cue appears once in its range. Adjacent material stays outside.

### EXP-02 · Export format and rate matrix

**P1 | Setup.** T with sufficient headroom. Independent decoder and metadata reader.

1. Render WAV at 16/24/32-float, FLAC at 16/24, OGG at each quality 0–10 and MP3 at 128/192/256/320 kbps.

2. Repeat each lossless depth at 44.1, 48, 88.2 and 96 kHz. For lossy formats try each rate in the UI and record the encoder result. Reopen settings after restart.

**Pass when** Each supported combination decodes and has the requested container, sample rate and supported quality/depth. A rate the codec cannot represent is disabled or fails with a clear explanation. Flag any silent substitution and record the decoded rate. Lossy duration checks allow encoder delay/padding. Format, quality and destination preferences return.

### EXP-03 · Stem topology, names and sum

**P0 | Setup.** S with two routed sources, one direct-to-Master source, one shared linear return and an excluded track. Master at unity. Use deterministic linear processing.

1. Export the reference mix and stems per track at WAV float with the same range, Master FX off, normalize/dither off. Use {project}-{n}-{name}.

2. Export per bus. Import each complete stem set into a clean session at time zero with unity faders and no auto-normalize. Compare each sum against the reference by polarity inversion.

**Pass when** Per-track stems carry their contribution through the shared paths. Per-bus output groups member tracks, retains a separate direct-to-Master contribution and excludes disconnected/direct-hardware material. Names are unique and match tokens. Linear-fixture residual meets the null threshold below.

### EXP-04 · Master processing, normalization and dither

**P1 | Setup.** S with headroom. Use the same unprocessed reference each pass.

1. Put a recognizable Master effect or gain on the mix. Inspect the Include Master effects defaults for mix and stems, then switch explicitly and compare.

2. Normalize a quiet render, compare to off, and render a low-level fade with dither on/off for 16-bit WAV and FLAC. Inspect available dither settings at higher depths.

**Pass when** Fresh defaults include Master for mix and omit it for stems. Master toggle affects captured processing. Normalize raises peak without truncation or clipping. Sixteen-bit dither changes low-level quantization/noise, while higher-depth exports do not apply the 16-bit option.

### EXP-05 · Loudness report and failed exports

**P1 | Setup.** 30 s of varying programme, plus silence and a deliberately hot float test mix. Protected or unwritable QA destination.

1. Render the non-silent mix and compare its post-export integrated LUFS, LRA and true peak to an independent file meter. Render the hot and silent variants.

2. Cancel the dialog, try a denied destination, then retry to a fresh writable path. Try loop/time selection with no valid range.

**Pass when** Non-silent metrics agree within the declared tolerances. Hot mix triggers the corresponding warning, silence yields a meaningful no-signal result. Failed or canceled outputs never masquerade as completed renders. A valid retry plays normally.

## AI Assistant, analysis and hand splitting

### AI-01 · Preferences, quick prompt and chat state

**P1 | Setup.** AI, two disposable projects with different track names.

1. Open AI Preferences, enter the test key, choose a supported model, then submit a multiline question from the panel. Repeat via Ctrl+Shift+Space. Toggle tool details during a project query.

2. Start a new chat, switch between history entries, save/reopen A and then open B. Test invalid key and offline requests separately.

**Pass when** Replies stream, tool details follow the toggle and a failed request returns an actionable state. History is associated with the correct project. Fresh context reports B's tracks when B is open. The key does not appear in the project, transcript export or diagnostic evidence.

### AI-02 · Project inspection and track lifecycle

**P1 | Setup.** AI and a disposable project with a named control track.

1. Ask for project information, the track list and details of the control. Request one audio track, one MIDI track and a bus, each with a unique name, then rename the audio track.

2. Ask to mute, solo, arm, switch mono, pan and set volume on that track, verifying each change before issuing the next. Decline then accept deletion on a disposable track with confirmations on.

**Pass when** Reported project and track data match the UI. Exactly one object is created per request. The named track alone changes. Declining deletion preserves it, accepting removes it.

### AI-03 · Inputs, outputs and sends by request

**P1 | Setup.** AI, D and tracks Lead and Room.

1. Ask for available inputs, assign a named input to Lead and then clear it. Route Lead to a bus, disconnect and restore Master.

2. Add a post-fader send to Room, set its level to −6 dB, mute it, then remove it. Inspect matrix and mixer after each change.

**Pass when** Reported input matches the hardware selection. Cleared input/output states appear in the UI, send controls reflect the requested values and removing the send preserves the primary output.

### AI-04 · Effects and instruments by request

**P1 | Setup.** AI, M, installed test VST3 and bundled GM and Surge XT.

1. Request lists of available instruments and effects. Choose a GM bass, then Surge XT on the MIDI track. Add an EQ, list that track's inserts, change one exposed band and bypass it.

2. Decline then accept removal. On a disposable copy repeat deletion/removal with the optional confirmation disabled and restore it afterward.

**Pass when** Selected instruments play the requested patch family. EQ list, value and bypass agree with the UI. Confirmation preference is respected and only the named insert or track changes.

### AI-05 · Transport, save and history by request

**P1 | Setup.** AI, D, an armed test input and a previously saved, steady-tempo project.

1. Ask to set 90 BPM in 3/4, seek to the beginning of bar 2 and report transport state. Play, stop, record one short take and stop.

2. Ask to rename one track, undo, redo and save. Reopen the file using the normal menu.

**Pass when** Meter, tempo, time and transport state match. Exactly one intended take exists. Undo/redo affects the rename in order and save persists it.

### AI-06 · MIDI composition and surgical edits

**P1 | Setup.** AI, empty MIDI track and a control note on a separate clip.

1. Ask to set up channels 1 and 10, rename 10 to Kit and list channel names. Create a one-bar clip, add four specified notes with known start, duration, pitch, channel and velocity.

2. List clips and notes. Filter out just the second note, remove it, then change the clip-level channel and inspect the remaining per-note data. Finally clear only this clip's notes.

**Pass when** Counts progress 4, 3, 0. List and filtered results match the note editor. Clip channel changes lane/colour independently of per-note data. The control clip remains intact.

### AI-07 · Analysis with known signals

**P1 | Setup.** AI, S and an independent spectral/loudness meter.

1. Ask for individual track levels, live Master level and offline mix loudness. Compare a bass-heavy mono passage with a wide stereo passage.

2. Ask for frequency balance, stereo image, transient count/pattern and masking between two overlapping tones. Mute one of the masking sources and repeat.

**Pass when** Measurements are returned for the requested signal. Live results follow playback, offline analysis reflects the selected mix and independent meter. Mono material reads narrower, isolated impulses register as attacks and overlapping-band energy falls when one source is muted.

### AI-08 · Mix goals and semantic processing

**P1 | Setup.** AI, dry tracks named Kick, Bass, Lead Vocal and Keys plus a bus. Keep a dry reference.

1. Ask for vocal_clarity on Lead Vocal, a −12 dBFS peak target for Bass, tighter dynamics on Kick, roomy reverb at 0.25 on Keys, gentle bus glue at 0.25 and a streaming_balanced Master profile. Issue requests separately.

2. Inspect named target, insert settings and wet/dry level after each. Measure the peak-target result with a repeatable signal.

**Pass when** Each operation changes its intended destination or reports a specific unavailable condition. Actual level moves toward the peak target, dynamics and reverb controls change in the requested direction, and reference tracks outside the target keep their settings.

### AI-09 · Role routing and staged mix changes

**P1 | Setup.** AI, tracks named Kick, Snare, Lead Vocal and Guitar, with pre-run routing and fader values logged.

1. Ask for role grouping suggestions. Preview a mix plan before applying it. Create role buses and auto-route by names.

2. Commit one clearly identifiable stage, apply a separate single-change stage, then request reversion of the last stage. Compare state and tool history.

**Pass when** Suggestions and preview leave the session intact. Kick and Snare reach their designated drum bus and Lead Vocal its vocal bus. Checkpoint/revert reports the stage affected and rolls back the intended changes without losing prior work.

### AI-10 · Split piano hands, cancellation and undo

**P1 | Setup.** AI, a known two-hand performance with independent hand labels, crossed registers and overlapping notes, plus a long version.

1. Select the piano track and run Split Piano Hands from Edit and track context on clean copies. Compare RH/LH to reference hand labels and to the original combined note multiset.

2. Undo once. Repeat with the long version and cancel while progress is visible. Try with no key and an ineligible track.

**Pass when** Success yields the original track marked RH and a new LH below. Combined pitch, onset, duration and velocity match the input without duplication or loss. Score unambiguous hand assignments separately from musically ambiguous notes. Undo restores one original track. Cancel/error leaves no partial split.

## SYS End-to-end sessions and failure paths

### SYS-01 · Record a demo and deliver a mix

**P0 | Setup.** D, four-bar T backing, input for a lead line and one instrument track. Fresh session at 120 BPM.

1. Import backing, record two lead passes, comp one phrase from each and add a four-note piano part. Send the lead to a reverb bus, automate its final phrase and save.

2. Close, reopen, export full mix and bar-2-to-bar-4 excerpt. Audition both outside the app and compare with the timeline.

**Pass when** Full mix has the chosen take at each cue, all four piano attacks and the final level change. The excerpt starts at bar 2 and ends before bar 4. Reopened routing and arrangement match the saved session.

### SYS-02 · Invalid media, missing files and failed saves

**P1 | Setup.** A saved copy with two independent media files, an empty WAV, a non-media text file and a denied-write directory.

1. Try importing invalid files. Move one disposable source while the project is closed, reopen, then restore the file and reopen again.

2. Try Save As to the denied path and then to a valid path. Reopen the last good project and the recovered copy.

**Pass when** A failure never inserts playable garbage or substitutes another source. The unaffected track plays, restoring the missing path restores playback, and the last good project remains readable. Retry saves current edits to the valid path.

### SYS-03 · Load, repeatability and long playback

**P2 | Setup.** One saved 32-track test project, eight active inserts, a MIDI instrument and a 30-minute loop run on a declared test machine.

1. Record baseline CPU, memory and audio dropouts at a fixed sample rate and buffer. Play 30 minutes, switching mixer/routing views and resizing lanes every five minutes.

2. Stop, save/reopen, bounce one track and export twice using deterministic sources and settings.

**Pass when** Transport remains responsive, section transitions remain timed and the saved project reopens. Log observed dropouts, peak CPU and memory with environment details. Two deterministic lossless renders have matching decoded PCM within the defined tolerance.

### SYS-04 · Keyboard focus and destructive command isolation

**P1 | Setup.** Named audio clip, piano clip with notes, open looper and a text rename field.

1. Use 1–5 on the timeline, a number with looper focus and a marking shortcut in the score. Use Ctrl+A/Delete in a text field and in the piano roll on fresh copies.

2. Use File > Quit and the listed platform shortcut with edits pending. Exercise Cancel first, then Save if offered and reopen.

**Pass when** Each panel receives only its intended command. Editing a name cannot remove clips and a pitch/marking shortcut cannot change a loop. Cancel keeps the current session and saving retains its edits.

## VR Vocal Rider (F01)

### VR-01 · Offline analysis, backing bus exclusion, bounds, pause hold and breath guard

**P0 | Setup.** Stereo vocal track with a quiet verse (−24 dBFS), silent gap, unvoiced breath inhale and loud chorus (−12 dBFS), routed through a Vocal Bus, plus an Instrumental track on a separate bus. Open **Mr Vocal Rider** from the Mixer channel menu (`Vocal Rider...`) with defaults (`±3 dB`, Breath Guard ON).

1. Inspect the Backing Bus selector and confirm neither the lead vocal channel nor any bus fed by it is offered.
2. Run **Analyze** against `Auto Instrumental (excl. lead)`, then against `None (Solo voice)` and against a muted/silent backing bus.
3. Toggle individual phrase pills (`P1 ON/OFF`) and compare **Preview** against the unprocessed vocal and against **Cancel**.

**Pass when** Gain stays strictly within `[-maxDown, +maxUp]`, silent gaps and breaths receive no upward lift (`<= 0.05 dB`), voiced voice-to-music spread drops measurably, silent backing falls back cleanly to the solo anchor, skipping a phrase leaves it at `0.0 dB`, and **Cancel** restores the untouched song with zero leftover preview state.

### VR-02 · Preview-to-commit parity, overlap protection, undo and double-application prevention

**P0 | Setup.** Analyzed **Mr Vocal Rider** region from VR-01, plus pre-existing manual automation points outside and inside the region on the `Ride gain` lane. Switch **Mr Vocal Rider** to `Real-Time Ride` before committing.

1. Click **Apply** and verify the overlap prompt offers `Merge accepted phrases`, `Replace region` and `Cancel`. Choose `Cancel` first and confirm zero edits.
2. Click **Apply** again and choose `Merge accepted phrases`. Compare playback of the committed curve against the **Preview** render, verify manual points outside accepted phrases are preserved, verify **Mr Vocal Rider** switched automatically to `Written Curve (RT Off)`, and test `Ctrl+Z` / `Ctrl+Y` and save/reopen.
3. Draw a manual `+4 dB` ride on the `Ride gain` lane and render offline.

**Pass when** Preview and committed curve match (`< 1e-5` peak sample delta on isolated vocal), existing manual automation is never silently overwritten, RT riding is disabled on commit to prevent double application, one Undo reverts the entire commit, manually drawn rides render accurately, and `.mssong` save/reopen preserves all settings and curve points.

### VR-03 · Real-Time sidechain riding across sample rates

**P1 | Setup.** Vocal track with **Mr Vocal Rider** in `Real-Time Ride` mode keyed from a lead-free Instrumental bus across 44.1, 48 and 96 kHz sessions (small and large buffers, mono and stereo).

1. Play quiet verse, silent pause and loud chorus passages and observe the live Ride Meter, `PAUSE HOLD` / `BREATH GUARD` badges, and audio output.

**Pass when** Real-time riding stays bounded within `[-maxDown, +maxUp]`, settles cleanly without lifting gaps, produces zero latency (`0` samples), finite click-free output, and zero audio-thread dropouts.

## SR Spectral Repair (F02)

### SR-01 · Spectrogram navigation, injected whistle attenuation, isolate, removed-sound and interpolation repair

**P0 | Setup.** Stereo vocal-like clip (`44.1 / 48 / 96 kHz`) with a continuous 220 Hz tone and an injected short 3.5 kHz whistle at `0.80–1.20 s`. Open **Audio Editor** and click **Spectral**.

1. Verify time ruler, logarithmic frequency ruler (`50 Hz–16 kHz`), Ctrl+wheel time zoom, Shift+wheel frequency zoom, and **Fit** reset.
2. Draw a rectangular selection over the 3.5 kHz whistle (`Rect`) with `12 ms` feathering. Click **Preview** and **Removed** (removed-sound monitoring), then test **Attenuate (-30 dB)**, **Isolate**, and **Repair (Interpolate)** as distinct operations. Repeat with a **Freehand** polygon selection.
3. Measure whistle attenuation, 220 Hz fundamental preservation, change outside the feathered selection, and stereo L/R channel alignment.

**Pass when** Attenuate reduces the 3.5 kHz whistle by `> 24 dB` while leaving the 220 Hz base within `0.25 dB` and outside samples untouched (`<= -95 dBFS`), Removed sound equals `dry - processed` (`< 1e-5`), Isolate preserves the whistle and suppresses the base, Repair (Interpolate) reduces the whistle by `> 18 dB` from surrounding bins/frames, and stereo channels stay sample-aligned.

### SR-02 · Boundary selections, stale/empty rejection and repeated undo/redo

**P0 | Setup.** Same stereo fixture in **Audio Editor > Spectral**.

1. Apply attenuation to a selection touching sample `0` (`0.00–0.15 s`) and a selection touching the final sample (`end-0.15..end`).
2. Attempt apply with an empty selection and with a stale selection whose clip file/revision has changed.
3. Apply a spectral edit and cycle `Ctrl+Z` / `Ctrl+Y` three times, comparing the undone audio file against the original recording.

**Pass when** Boundary selections reconstruct cleanly with finite output and zero edge droop, empty and stale selections are rejected with clear messages, copy-on-write leaves the original WAV bit-for-bit untouched, and repeated Undo/Redo restores the exact original recording.

## HB Harmony Builder (F03)

### HB-01 · Chord-follow split, Song Info key sync and explicit fallback banners

**P0 | Setup.** Song in **C major** (`Song Info → Key = C`) with chord lane `C` (beats `0–2`) followed by `Am` (beats `2–4`) and a lead vocal holding **E4** across all 4 beats. Open **Harmony Builder...** from PitchTune Note Editor, Audio Editor `Clip` menu, or Arrangement clip menu.

1. Set Voice 1 to `Chord` mode, `+1` (next higher chord tone), and verify the preview splits the held E4 at beat 2 into **G4** over `C` and **A4** over `Am`.
2. Change `Song Info → Key` from `C` to `Cm` (mode-only change) and to `F#m`; verify Harmony Builder refreshes automatically (including via `Ctrl+Z` / `Ctrl+Y`).
3. Clear `Song Info → Key` (unset) and clear the chord lane; verify the explicit fallback banner states that Chromatic intervals are used and never invents C major.

**Pass when** Held E4 yields `G4` then `A4` across `C → Am`, mode-only and tonic changes refresh immediately, and unset key/chords display an explicit fallback banner without inventing C major.

### HB-02 · Two-step workflow (MIDI guides → 4 backing vocal tracks), chorus-only range and non-destructive lead

**P0 | Setup.** Lead vocal clip spanning verse (`0–2` beats) and chorus (`2–4` beats) without Mr Vocal PitchTune inserted (and separately with accepted PitchTune edits). Enable all 4 voices, mute Voice 2 independently, and restrict range to the Chorus loop (`2–4` beats).

1. Click **Build MIDI Guides** and verify 4 editable MIDI guide tracks/patterns are created (with Voice 2 mixer channel muted) and editable in Piano Roll.
2. Click **Render Backing Vocals** and verify 4 separate backing vocal audio tracks/WAVs + panned/leveled mixer channels are created, Voice 2 stays muted independently, verse (`0–2` beats) is silent on harmony tracks, and the original lead clip (and any accepted PitchTune edits) stays untouched.
3. Repeat the render with the same configuration/seed and verify identical deterministic output; test single-step `Ctrl+Z` undo.

**Pass when** Both PitchTune-present and PitchTune-absent leads work through the shared analyzer/renderer, MIDI guides and 4 backing vocal audio tracks match the plan, chorus-only range leaves verse silent, lead audio/PitchTune edits are untouched, and repeated renders match bit-for-bit.

### HB-03 · Ambiguous pitch, sibilants and silence handling

**P1 | Setup.** Lead vocal clip containing voiced notes, low-confidence ambiguous sections, unvoiced `'s'` sibilants, and silent pauses.

1. Open **Harmony Builder** and inspect generated notes and rendered backing vocal WAVs.

**Pass when** Ambiguous pitch, unvoiced sibilants and silent pauses are skipped cleanly without pitching noise bursts or leaving clicks at voiced boundaries.

## DR Room Tail Reduction - Mr DeReverb (F04)

### DR-01 · Decay estimation, late tail reduction, direct-sound preservation and removed-sound audition

**P0 | Setup.** Stereo vocal phrase (`44.1 / 48 / 96 kHz`) with a known simulated room tail (`RT60 ~ 0.70 s`). Open **Audio Editor** and click **DeReverb** (or **Process > Mr DeReverb...**).

1. Verify automatic decay estimation reports the room tail (`Est. RT60` in seconds and confidence percentage) without using stationary noise profiling.
2. Preview **Mr DeReverb** (`Reduction`, `Dry blend`) and click **Removed** to audition the isolated room tail. Measure late tail attenuation vs direct syllable change and verify `processed + removed == dry`.
3. Click **Apply** and cycle `Ctrl+Z` / `Ctrl+Y` three times.

**Pass when** Late room tail energy drops measurably (`> 5.5 dB` at high reduction) while direct syllables stay within `1.5 dB`, `processed + removed == dry` (`< 1e-5`), `Dry blend = 100%` is bit-identical to input, copy-on-write leaves the original WAV untouched, and Undo/Redo restores the exact original recording.

### DR-02 · Dry/uncertain invariance, held vowels, soft consonants and clipped boundaries

**P0 | Setup.** Four fixtures: (a) already-dry vocal phrase, (b) stationary broadband noise, (c) sustained held vowel + soft consonant burst, and (d) phrase with hard-clipped peaks touching sample `0` and end-of-file.

1. Run **Mr DeReverb** with conservative defaults on (a) and (b), and with active reduction on (c) and (d).
2. Listen for metallic or hollow artifacts on held vowels and consonants (human listening check recommended in addition to automated RMS/null metrics).

**Pass when** Already-dry takes and stationary noise are flagged `Dry / uncertain` and left unchanged (`0.0` delta), held vowels (`< 0.8 dB`) and soft consonants (`< 1.5 dB`) survive intact, clipped/boundary selections reconstruct cleanly with finite values, and samples outside a sub-range selection remain bit-identical.

## MC Mouth Click and Plosive Repair (F05)

### MC-01 · Separate click/plosive detection and negative-control preservation (FP/FN record)

**P0 | Setup.** Vocal/instrument test clip containing inserted mouth clicks (`1.4–1.6 ms` HF spikes), `'P'` and `'B'` plosive wind bursts (`60–72 Hz`, `65–70 ms`), `'T'` consonant fricatives (`35 ms`), vocal breaths (`220 ms`), guitar pick attacks followed by sustained chord body, and clean vowel passages. Open **Audio Editor** and click **Mouth** (or **Process > Mouth Click & Plosive Repair...**).

1. Click **Scan** and verify separate `CLK` (cyan) and `PLO` (amber) markers appear over each click and plosive.
2. Record False Negatives (missed clicks/plosives) and False Positives (any markers over `'T'`, breaths, pick attacks, or clean vowels).

**Pass when** Clicks and plosives are marked separately (`0` missed clicks/plosives on calibrated fixtures) and `'T'` sounds, breaths, guitar pick attacks, and clean vowels produce `0` false positives.

### MC-02 · Review, skip/reject preservation, before/after preview and 1-step group Undo

**P0 | Setup.** Same scanned clip with 2 clicks and 2 plosives marked in **Audio Editor > Mouth**.

1. Navigate markers with **Prev / Next**, click **Skip** on one click and one plosive (verify markers dim to `skip`), and toggle **Preview** and **Removed**.
2. Click **Apply (N)** to commit the accepted group; verify accepted clicks drop `> 16 dB` peak, accepted plosives drop `> 10 dB` sub-130 Hz RMS, and rejected markers remain bit-for-bit untouched.
3. Press `Ctrl+Z` once and confirm the entire accepted group reverts to the exact original recording in one Undo step.

**Pass when** Rejected events remain bit-for-bit untouched (`0.0` delta), `processed + removed == dry` (`< 1e-6`), single-event **Apply One** and group **Apply (N)** both work cleanly, and one `Ctrl+Z` undoes the entire accepted group.

## AR Adaptive Resonance Control - Mr Studio EQ (F06)

### AR-01 · Sweeping narrow resonance vs fixed notch, reduction cap and consonant/pick/vibrato survival

**P0 | Setup.** Vocal/guitar track with **Mr Studio EQ** inserted. Feed a signal containing a narrow harsh resonance sweeping `1.5 -> 4.5 kHz`, vocal vibrato (`240 Hz ± 5.5 Hz`), broadband `'s'` consonants, and guitar pick attacks.

1. Enable **Resonance** (`Low: 500 Hz`, `High: 10 kHz`, `Sens: 80%`, `Cap: 6 dB`, `Atk: 15 ms`, `Rel: 100 ms`, `Trans: 85%`) and compare attenuation of the sweeping peak against a static fixed notch at `1.8 kHz`.
2. Toggle **Listen Removed** to audition the isolated resonance energy (`dryDelayed - wet`).
3. Measure vocal vibrato, broadband consonant, and guitar pick attack preservation.

**Pass when** Adaptive mode tracks and suppresses the sweeping peak across `3.0–4.35 kHz` (`> 3 dB` more reduction than the fixed notch) without exceeding the `6 dB` cap, `Listen Removed` equals `dryDelayed - wet` (`< 1e-4`), live cyan reduction curve draws inside `[Low, High]`, and vocal vibrato (`< 0.5 dB`), broadband consonants (`< 1.5 dB`), and guitar pick transients (`< 2.0 dB`) survive intact.

### AR-02 · Legacy session inactivity and APDC on enable/bypass

**P0 | Setup.** Existing `.mssong` saved before F06 with **Mr Studio EQ** bands configured, plus a parallel dry/wet impulse test.

1. Open the legacy song and verify **Resonance** defaults to OFF, all existing EQ band IDs/curves recall identically, and reported latency is `0` samples (when Linear Phase is off).
2. Enable **Resonance**, verify `latencySamples()` reports `1024` samples (and `linearPhaseLatency + 1024` with Linear Phase on) and that an impulse lands at exact sample `1024`; disable/bypass **Resonance** and verify latency returns to `0`.

**Pass when** Legacy sessions open with Adaptive Resonance inactive and unchanged tone, and APDC matches actual impulse delay to the exact sample on enable and bypass.

## FS Find Similar Sounds (F08)

### FS-01 · Gain- and filename-invariant acoustic ranking, audition, category filter and drag-to-project

**P0 | Setup.** Sample folder containing randomized filenames (`p9x2_one.wav`, `k4m7_two.wav`, `r8n1_three.wav`, `v3b6_four.wav`) holding a reference snare, gain-scaled copies (`-9 dB` / `+3 dB`) of the same snare, kicks, and cymbals, with existing stars and tags on several files. Start transport playback in an open project.

1. Right-click the reference snare in the Sample Browser and choose **Find similar sounds...** while audio playback runs.
2. Inspect the ranked results (`%` similarity badges), audition rows by clicking, filter by category (`Snares`, `Kicks`, `All categories`), and drag a result onto the arrangement or rack.
3. Verify existing stars and tags on the sample files remain intact.

**Pass when** Playback continues without dropouts during background indexing, gain-scaled copies of the snare rank #1/#2 (`> 99%`) ahead of kicks and cymbals regardless of randomized filenames, category filtering narrows results immediately, audition and drag-to-project work directly from the ranked list, and all existing stars and tags are preserved.

### FS-02 · Persistent cache invalidation, missing files and cancellation

**P0 | Setup.** Completed FS-01 session with saved `sample-library.json`.

1. Reopen the app and run **Find similar sounds...** again to confirm cached descriptors return immediately without re-reading unchanged files.
2. Overwrite one cached snare file on disk with a kick (changing its content and timestamp), delete another candidate file, and rerun **Find similar sounds...**.
3. Start a scan over a large folder and click **Cancel** mid-scan; also trigger **Find similar sounds...** on a missing file path.

**Pass when** Unchanged files reuse cached descriptors across sessions, the overwritten file is invalidated and its similarity rank drops accordingly, deleted candidates are skipped cleanly, a missing target reports an explicit error without crashing, and cancelling leaves existing library entries, stars, and tags untouched.

## IR Cabinet IR A/B in Mr Amp (F07)

### IR-01 · Unit impulse, identical pair stability, shifted pair alignment, SR compensation and no double cab

**P0 | Setup.** Audio track with **Mr Amp** inserted. Prepare a unit impulse WAV (`[1, 0, ...]`), two identical cabinet IR captures, a `+27`-sample shifted copy of the capture, and a `44.1 kHz` IR loaded in `48 kHz` and `96 kHz` sessions.

1. Switch **Mr Amp** to **USER IR** and load the unit impulse WAV into Slot A (`Blend: 100% A`, `IR Trim: 0.0 dB`, `CAB: ON`). Compare against **CAB: OFF** (Cab Bypass).
2. Load two identical captures into Slot A and Slot B and sweep **A/B BLEND** across `0%`, `25%`, `50%`, `75%`, and `100%`.
3. Replace Slot B with the `+27`-sample shifted capture. Compare `50%` blend with **ALIGN: ON** (`SHIFT: +27 smp`) versus **ALIGN: OFF**.
4. Test **IR TRIM** (`+6 dB`), **CAB: OFF** bypass, and switching back to **BUILT-IN** across all 4 original cabinet models and existing factory presets.

**Pass when** The unit impulse matches Cab Bypass within `< 1e-5` (proving zero double cabinet processing and unity gain), identical captures stay within `±0.05 dB` across the entire blend sweep, **ALIGN: ON** removes comb cancellation on the shifted pair, `44.1 kHz` IRs hold passband unity within `< 0.35 dB` at `48/96 kHz`, and all 4 built-in cabs and factory presets recall identically.

### IR-02 · Packaging, missing IR safe reopen and relink

**P0 | Setup.** Song using **Mr Amp** in **USER IR** mode with two WAV IR files loaded in Slots A and B.

1. Export a zipped project (`.mszip`), remove the original IR folder, unpack the zip, and reopen the song.
2. On a separate copy, delete Slot A's WAV file from disk, reopen the song, start playback, then click Slot A (`MISSING - Relink...`) to relink a valid WAV file.

**Pass when** Both WAV IR files bundle into `Samples/` inside `.mszip` with relative paths and reload cleanly after relocation; reopening with a missing IR reports the missing file cleanly without crashing or producing non-finite audio; relinking restores Slot A and re-runs off-audio-thread alignment immediately.

## DP DAWproject Exchange (F10)

### DP-01 · Round-trip export/import of tempo map, MIDI parts, audio fades/media, levels, pan and unsupported inserts

**P0 | Setup.** Session with a tempo change (`120 -> 96 -> 128 BPM`), two MIDI tracks with distinct parts, an audio track with fade-in/fade-out, clip gain, non-center pan, non-unity volume, and an unsupported built-in or third-party insert (`Mr Studio EQ`).

1. Run **File > Export DAWproject (.dawproject)...** and choose **Export with rendered fallbacks**. Inspect the Compatibility Report and verify original song & WAV files on disk are unchanged.
2. Run **File > Import DAWproject (.dawproject)...** on the exported archive. Inspect the Compatibility Report first, click **Cancel**, and verify the current song stays untouched.
3. Re-run import and click **Replace current song**. Inspect imported tracks, tempo changes, MIDI notes, audio clip timing/fades/gain, channel volume/pan, rendered fallback stem, and Undo (`Ctrl+Z`).

**Pass when** Tempo points, MIDI parts/notes, audio positions/fades/gain, volume, and pan round-trip accurately, unsupported inserts are listed explicitly in both reports, rendered fallback audio is embedded cleanly, Cancel leaves the current song untouched, and Replace + Undo work cleanly.

### DP-02 · Missing media, malformed/unsafe archives and cancellation

**P0 | Setup.** Disposable `.dawproject` archives containing: (a) a missing audio file reference, (b) a path-traversal entry (`../escape.wav`), (c) malformed `project.xml`, (d) an entry exceeding archive size/count limits, and (e) an embedded script/executable entry (`scripts/payload.bat`).

1. Attempt to import each archive through **File > Import DAWproject (.dawproject)...** (or the `ms_export_tests "[f10]"` suite).
2. Verify missing media reports explicitly without crashing, unsafe/malformed/oversized archives are rejected before writing any files, and embedded scripts/executables are never extracted or launched and are flagged explicitly in the report.

**Pass when** Zero files are written outside the extraction directory, malformed/oversized archives fail cleanly with actionable errors, executable entries are never extracted or launched, missing media is explicitly listed, and cancelled operations leave no partial archives.

### DP-03 · Export progress, Cancel and a responsive window on a full song

**P0 | Setup.** A song of 3 minutes or more with at least 10 audio tracks, most with inserts.

1. Run **File > Export DAWproject (.dawproject)...** and choose **Export with rendered fallbacks**. Watch the window: file name, current track, bar and percentage.
2. Run it again and click **Cancel** half way.
3. Run it again with **Export editable XML/media only**.

**Pass when** the percentage only goes up, playback and the window never freeze, Cancel leaves no `.dawproject` file, and both exports end with the Compatibility Report.

## PI Create a Playable Instrument (F09)

### PI-01 · Multi-zone soft/hard layers, round robins, sustain, release trigger and portable package

**P0 | Setup.** Multi-zone sampler instrument mapped with soft (`vel 1..64`) + hard (`vel 65..127`) layers, two round-robin alternate takes (`RR Grp 1`), and a note-off release sample (`Release` enabled) over `C3..C5` (`48..72`).

1. Trigger notes outside the mapped key range (`C2`), repeated soft notes (`vel 45`), hard notes (`vel 110`), and notes held with sustain pedal (`CC 64`).
2. Click **Save .msinstrument...**, delete all original source WAV files from disk, and click **Load .msinstrument...** into a fresh empty song.

**Pass when** Out-of-range keys stay silent, soft notes strictly alternate `RR1 -> RR2 -> RR1`, hard notes trigger the hard layer, sustain holds main voices and fires the release sample only upon pedal lift (or direct note-off when pedal is up), and the reopened `.msinstrument` plays identically without any source plugin or original WAVs.

### PI-02 · Automatic instrument sampling estimate, progress, blocked-plugin guard and cancellation

**P0 | Setup.** Rack containing a permitted built-in instrument (`Studio Synth`) and a disabled/quarantined third-party plugin. Open **Create Playable Instrument / Mapping Editor...**.

1. Configure key range (`C3..C4`, step `12 st`), `2 Vel (Soft/Hard)`, `2 Round Robins`, and `Capture Release`. Verify live sample count and byte estimate update immediately.
2. Attempt capture on the disabled/quarantined plugin and verify explicit refusal.
3. Start capture on the permitted synth and click **Cancel** mid-capture; confirm existing instruments are untouched and no partial folder remains.
4. Run capture to completion and verify the new standalone sampler instrument plays across keys and saves cleanly as `.msinstrument`.

**Pass when** Size estimate matches captured files, blocked plugins are refused, Cancel leaves existing instruments untouched with zero leftover temporary files, and completed capture creates a playable standalone instrument.

## SC Single-Cycle Scope (F11)

### SC-01 · Pitch lock on 110 Hz, 440 Hz and driven bass, averaging and Before/After comparison

**P0 | Setup.** Audio/instrument channels playing a `110 Hz` sine (`A2`), a `440 Hz` sine (`A4`), and a saturated/driven bass note through `Mr Saturator`. Open **Mixer > Frequency** and click **Scope**.

1. Inspect the single-cycle trace and pitch readout on `110 Hz`, `440 Hz`, and the driven bass across `44.1 / 48 / 96 kHz`.
2. Toggle **Avg 4x** on a noisy periodic signal and verify waveform jitter decreases while harmonic wave shape stays intact.
3. Toggle **Before / After** on the driven bass channel and confirm the dashed pre-FX sine aligns in phase behind the solid post-FX saturated curve.

**Pass when** Pitch readout locks accurately (`110.0 Hz (A2)`, `440.0 Hz (A4)`, driven bass fundamental), waveform stays horizontally phase-stable across consecutive frames, **Avg 4x** reduces noise RMS error, and **Before / After** overlays pre-FX and post-FX traces cleanly without altering audio.

### SC-02 · Silence, noise and polyphonic unlock behavior and bit-identical audio invariance

**P0 | Setup.** Same **Frequency > Scope** view fed with (a) digital silence, (b) broadband white noise, and (c) a polyphonic triad (`C4 + E4 + G4`), plus an offline/live audio comparison with the Scope open versus closed.

1. Observe the status badge on silence (`Silent`), white noise (`Unlocked (noise / polyphonic)`), and the polyphonic chord (`Unlocked (noise / polyphonic)`).
2. Compare rendered channel audio with `Scope` open (`setSpectrumChannel(ch)`) against `Scope` closed (`setSpectrumChannel(-1)`).

**Pass when** Silence displays `Silent`, noise and polyphonic chords explicitly report `Unlocked`, drawing runs strictly off the audio thread, and audio output is bit-identical (`0.0` sample delta) with the view open and closed.

## SD Spectral Delay - Mr Spectral Delay (F12)

### SD-01 · Distinct frequency-region first-repeat times, crossovers, region gains and APDC

**P0 | Setup.** Audio channel with **Mr Spectral Delay** inserted (`Mix: 100%`, `Low/Mid: 250 Hz`, `Mid/High: 2.5 kHz`, `Low Time: 220 ms`, `Mid Time: 140 ms`, `High Time: 70 ms`, `Feedback: 0%`). Feed a simultaneous short burst containing `100 Hz` (Low) and `6000 Hz` (High).

1. Measure the arrival time of the first `6000 Hz` repeat and the first `100 Hz` repeat.
2. Drag the `Low / Mid` and `Mid / High` crossover dividers on the spectral canvas and verify smooth region splitting; test `0%` dry mix on an impulse for exact `0`-sample APDC.
3. Verify existing **Mr Delay** and **Mr Echo delay** still load and process unchanged.

**Pass when** The `6000 Hz` first repeat arrives at `70 ms ± 4 ms`, the `100 Hz` first repeat arrives at `220 ms ± 8 ms`, APDC reports `0` samples with exact sample-0 dry impulse alignment, and existing delays remain unaffected.

### SD-02 · Tempo sync changes, seek tail policy, bounded feedback decay, reset silence and live/offline parity

**P0 | Setup.** Channel with **Mr Spectral Delay** in **Tempo Sync** mode (`Low 1/8`, `Mid 1/8D`, `High 1/16`, feedback `80–85%`, `Glide: 40 ms`).

1. Trigger a burst across a live tempo change (`120 -> 160 BPM`) and measure finite monotonic feedback decay (`> 26 dB` drop by `3.5 s`), then trigger `reset()` and verify instant digital silence (`0.0`).
2. Compare a transport seek jump with **Tail: Natural Decay** versus **Tail: Clear on Stop**.
3. Compare live small-block (`64` samples) against offline large-block (`1024` samples) output across `44.1 / 48 / 96 kHz`.

**Pass when** Tempo changes glide click-free with finite bounded feedback decay, `reset()` produces exact `0.0` silence, `Clear on Stop` fades and clears stale echoes on stop/seek while `Natural Decay` lets them ring, and live vs offline renders match within `< 1e-5`.

## GR Live Granular Texture - Mr Granular (F13)

### GR-01 · Frozen vowel hold, muted input, persisted capture and bit-identical seeded exports

**P0 | Setup.** Vocal channel with **Mr Granular** inserted (`Grain Size: 95 ms`, `Density: 14 Hz`, `Pitch: +5 st`, `Position: 35%`, `Spread: 60%`, `Mix: 100%`, `Seed: 2026`).

1. Feed `1.2 s` of a sustained sung vowel, click **HOLD (Freeze)**, and mute the incoming vocal track.
2. Save the song, reopen it (including testing a `96 kHz` reopen), and render two lossless exports with the same held capture and seed (`2026`).
3. Change `Seed` to `7777` (or click **New Seed**) and compare.

**Pass when** The frozen granular texture continues playing cleanly with input muted, the held capture persists across save/reopen, both exports with seed `2026` match bit-for-bit (`0.0` max delta), and changing the seed produces a distinct deterministic texture.

### GR-02 · Buffer wrap, long playback, parameter extremes, transport restart and capture-missing warning

**P0 | Setup.** Channel with **Mr Granular** in live mode (`HOLD` off) and a fresh instance with `HOLD` enabled and no captured audio.

1. Stream `> 10 s` (`> 5×` the `2.0 s` ring buffer capacity) at parameter extremes (`400 ms` grain, `40 Hz` density, `+24 st` / `-24 st` pitch, `100%` spread/position) and verify finite bounded output with active voices strictly `<= 16`.
2. Restart transport (`reset()`) in live mode and verify clean buffer reset.
3. Open an instance with `HOLD` enabled and an empty/stripped capture state and verify the explicit **Capture missing** status warning appears cleanly without crashing or producing noise.

**Pass when** Long buffer wrap stays finite and bounded (`<= 16` voices), parameter extremes produce zero NaN/Inf or runaway gain, transport restart resets cleanly, and an uncaptured Hold state explicitly reports **Capture missing**.

## PS Modeled Plucked Strings (F14)

### PS-01 · Tuning accuracy, excitation position, velocity response and Fretboard / Piano Roll connection

**P0 | Setup.** Add **Modeled Plucked Strings (built-in) > Acoustic Steel** from the Instrument Rack or click **Plucked Strings** in the **Guitar Fretboard** dock.

1. Play single notes across the playable guitar and bass range (`E1` through `E5`) and verify measured pitch stays within `< 5 cents` (and `+50 ct` tuning shifts accurately).
2. Drag the pick marker along the string graphic from **Bridge (5–10%)** to **Neck (45–50%)** and confirm brighter harmonic attack near the bridge vs warmer hollow tone near the neck; compare soft (`vel 32`) vs hard (`vel 120`) plucks.
3. Strum an open E-major chord from the **Guitar Fretboard**, stamp it into the active pattern, and inspect/edit the resulting notes in the **Piano Roll**.

**Pass when** Max pitch error across `E1..E5` is `< 5 cents`, excitation position and velocity produce audible/measurable tonal contrast, and live MIDI, Guitar Fretboard strums, and Piano Roll playback all drive the modeled strings cleanly.

### PS-02 · Muted eighths, open chords, sustain pedal, voice stealing and MIDI panic

**P0 | Setup.** Same **Modeled Plucked Strings** instrument (`Palm-Muted Funk`, `Acoustic Steel`, `Concert Harp` presets).

1. Play muted eighth notes (`Palm-Muted Funk`, `35 ms` release) and confirm crisp damped silence between strikes.
2. Strum a 6-string open E-major chord (`Acoustic Steel`) and record natural decay and single-thread CPU load; test `CC 64` sustain pedal holding notes past note-off and releasing cleanly on pedal lift.
3. Trigger 32 rapid overlapping notes to stress 16-voice stealing, then trigger **MIDI Panic** (`CC 120` / `Ctrl+.`).
4. Listen against an authorized acoustic guitar reference (human listening check recommended in addition to automated pitch/CPU/decay metrics).

**Pass when** Muted eighths separate cleanly, open chords sustain and decay smoothly with bounded CPU, `CC 64` sustain holds and releases accurately, 32-note stress stays bounded (`<= 16` voices, finite, click-free), and MIDI Panic silences all voices within `< 25 ms`.

## CP Co-Producer Reliable AI Connections & Providers (ADR-0166, ADR-0168)

### CP-01 · Manual model IDs for Claude & Gemini, prefix normalization, and Provider-default options

**P0 | Setup.** Open **Co-Producer → Settings** (or **Setup → Co-Producer → Manage AI connections...**). Automated offline coverage: `ms_ai_connections_tests "[cp01]"` and `ms_assistant_tests "[connections]"`.

1. Enter a custom/future Claude model ID absent from compiled lists (e.g. `claude-future-2027-preview`) with **Effort = Provider default**, save, restart, and verify the exact ID persists and outgoing requests omit `output_config`, `fallbacks`, and `anthropic-beta`.
2. Enter a custom Gemini model ID with a leading `models/` prefix (e.g. `models/gemini-future-ultra-001`) with **Thinking level = Provider default**, save, restart, and verify single-prefix normalization (`gemini-future-ultra-001`) and omitted `thinkingConfig`. Confirm double `models/models/...` is rejected clearly.

**Pass when** Manual Claude and Gemini IDs survive restart verbatim (with single `models/` normalization for Gemini), and Provider-default optional flags are omitted from wire payloads.

### CP-02 · Refresh models failure modes, catalog parsing, and manual-ID preservation

**P0 | Setup.** Mock/custom server scenarios in `ms_ai_connections_tests "[cp02]"` and `"[acceptance]"`.

1. Test **Refresh models** against endpoints returning: empty catalog (`{"data":[]}`), HTTP `404`, malformed JSON, HTTP `200` HTML portal, multi-page pagination, and interrupted pagination.
2. Verify each case displays a distinct, accurate diagnostic summary and recovery hint, while the user's manually entered model ID (`studio/voice:v2`) remains editable, preserved, saveable, and testable.

**Pass when** Failed or empty discovery never clears or replaces the user's manual model ID, and `/models 404` still allows saving and running **Test model & tools** against `/chat/completions`.

### CP-03 · Async race safety & stale-response protection

**P0 | Setup.** Two saved profiles (Profile A slow refresh, Profile B fast switch) in `ms_ai_connections_tests "[cp03]"`.

1. Start **Refresh models** on Profile A, immediately switch to Profile B before A completes, and confirm A's slow request is cancelled and late responses cannot overwrite B's model list, status, or manual model ID.
2. Close the AI Connections dialog while a background refresh/test is in flight.

**Pass when** Stale responses are discarded via `(profileId, draftRevision, requestGen)` guards and closing mid-I/O never crashes or leaks.

### CP-04 · Separated verification states (`Reachable` vs `Text only` vs `Tools verified`)

**P0 | Setup.** Isolated synthetic probe verification in `ms_ai_connections_tests "[cp04]"`.

1. Run **Test connection** and **Test model & tools** against: (a) a server where `/models` returns `200` but `/chat/completions` returns `500`, (b) a model returning plain text without tool calls, and (c) a model completing the synthetic `ping_tool` round trip.
2. Inspect outbound test payloads and verify only `ping_tool` is declared—zero live song tools, project metadata, or chat history.

**Pass when** Reachability, `Text only`, and `Tools verified` are reported distinctly and zero song data or live tools are touched during testing.

### CP-05 · Secret isolation, origin binding, environment precedence, and safe diagnostics

**P0 | Setup.** Multiple custom server profiles + `ANTHROPIC_API_KEY` / `GEMINI_API_KEY` checks in `ms_ai_connections_tests "[cp05]"`.

1. Store distinct keys for two custom servers; change Server 1's host/port origin and verify sending the prior key is blocked until re-confirmed/replaced.
2. Click **Remove key** on Server 1 and verify Server 2's key stays intact. Duplicate Server 2 and verify no stored or session secret is copied.
3. Verify environment-backed keys work without being persisted to `assistant.settings` on disk, and verify **Copy diagnostics** outputs strictly allowlisted fields with zero API keys, hosts, file paths, or song names.

**Pass when** Credentials stay isolated per profile and origin, env keys never hit disk, and diagnostics contain zero sensitive data.

### CP-06 · Idempotent legacy v1 → v2 migration, disk write rollback, and Cancel safety

**P0 | Setup.** Legacy v1 `assistant.settings` fixture + failing-save hook in `ms_ai_connections_tests "[cp06]"`.

1. Load a legacy v1 file twice and verify schema v2 produces 3 named profiles with zero duplicates while preserving `confirmRemovals`, `showToolDetails`, and legacy encrypted secret references.
2. Simulate a disk write failure on save and verify an explicit error is shown, unsaved draft edits stay intact, and on-disk config is preserved. Confirm **Cancel** discards edits cleanly.

**Pass when** Migration is idempotent, failed saves never corrupt prior settings, and Cancel leaves persisted state unchanged.

### CP-07 · HTTP/network failure classification and recovery guidance

**P0 | Setup.** Scripted transport responses in `ms_ai_connections_tests "[cp07]"`.

1. Verify distinct classification and actionable recovery text for HTTP `401`, `403`, `429` (honoring `Retry-After`), `503`, TLS errors, timeouts, and cross-origin redirect blocks.

**Pass when** Every failure class yields clear recovery guidance, Stop cancels promptly, and the app never auto-switches providers or replays edits.

### CP-08 · Responsive AI Connections UI & 1,000-model scale at 1280 × 720 and high DPI

**P0 | Setup.** `ms_ai_connections_tests "[cp08]"` + headless screenshots (`27-co-producer-local-model.png`, `28-co-producer-claude.png`, `125-ai-connections-{studio-night,paper-atelier}.png`).

1. Populate `1,000` models including very long IDs and duplicate display labels, resize to compact (`640 × 520`), standard (`760 × 620`), and wide (`960 × 680`) viewports, filter by search, select a row, type an unlisted manual ID, and verify pinned header/footer controls remain visible and non-overlapping.

**Pass when** All controls stay within bounds at `1280 × 720` and high DPI, 1,000-entry search/selection works smoothly, and screenshots show zero credentials.

### CP-09 · Shared entry points (`Co-Producer → Settings` & `Setup → Co-Producer`) and audio non-interference

**P1 | Setup.** Open both **Co-Producer** panel and **Setup → Co-Producer** during playback.

1. Switch active profile or edit settings from either entry point and verify the other entry point updates live via `AssistantConnectionsStore::Listener`.
2. Verify connection edits and tests perform zero audio-thread work and never alter the active song.

**Pass when** Both entry points stay live-synchronized without restart and playback remains glitch-free.

### CP-10 · End-to-end reversible song edit with verified profile + single-step Undo

**P0 | Setup.** Disposable song at `120 BPM` with verified mock profile (`studio/voice:v2`, `ms_ai_connections_tests "[cp10]"` and `"[acceptance]"`), plus optional live provider check when user credentials are available.

1. Send a small reversible edit (`"Set tempo to 128 BPM"`), verify the outgoing request uses exact `studio/voice:v2`, confirm `set_song` executes exactly once (`128 BPM`), and verify single-step Undo (`Ctrl+Z`) restores `120 BPM`.
2. Switch back to Profile A in one selection and verify Profile A's original configuration is unchanged and zero prior chat/song data went to Profile B during setup.

**Pass when** Verified profile executes the edit once with exact model ID, Undo restores the original song cleanly, and profile switching isolates conversation wire state.

## EP Add Effect Picker (ADR-0167)

### EP-01 · Full reachability, scrolling, keyboard navigation and single-insertion accuracy

**P0 | Setup.** Session at `1280 × 720` with a test catalog containing at least `10` eligible third-party effect plugins plus hidden, disabled, quarantined, failed, and instrument entries. Test in **both** the docked **Mixer** (empty insert slot near the bottom) and a **Floating Channel Strip** (`232 × 360`, then resized to `232 × 260`).

1. Open **Add Effect** with **Search effects** empty. Verify the popup stays fully within the host bounds, **Search effects** stays pinned at the top, **Plugin file...** stays pinned at the bottom, and the center list shows a vertical scrollbar.
2. Scroll with mouse wheel, trackpad, and scrollbar thumb to the final built-in effect (`Mr Granular`), the 7th eligible third-party plugin, and the final eligible plugin. Click the final result and confirm exact single insertion on the intended channel.
3. Reopen, press `Tab` into the list, press `End` (verify selection moves and scrolls onscreen without inserting), then press `Enter` and confirm exact single insertion on the intended channel. Repeat in the floating channel strip.
4. Confirm restricted entries (hidden, disabled, quarantined, failed, instruments) never appear even when searched by name, and activating **Plugin file...** via click or `Tab` + `Enter`/`Space` opens the file browser independently.

**Pass when** Every built-in and eligible third-party effect (including `#7` and the final entry) is reachable without typing, clicks and `End`+`Enter` insert exactly once on the intended channel in both views, restricted entries stay absent, and `Plugin file...` works independently.

### EP-02 · Filter transitions, zero-match safety, scaling/edges, host resize and cancellation

**P0 | Setup.** Same session across `0`, `1`, `6`, `7`, `10`, `50`, `100`, `500`, and `1,000` eligible matches, and across `1280 × 720`, `1920 × 1080`, and `4K` at `100%`, `125%`, `150%`, and `200%` display scaling (automated geometry verified across all logical viewports; live hardware DPI/trackpad checks noted separately).

1. Scroll to the bottom of a long list, type a query matching `1` item (verify no blank viewport and stale hover cleared), clear the query (verify stable selection remains visible), then type a nonexistent query (verify **No effects found** appears and pressing `Enter` does **nothing**—no accidental file browser).
2. Open near all four window edges, resize the host window while the popup is open (including down to a small floating strip `232 × 260`), and verify the popup clamps width/height and falls back to compact repositioned layout when neither side fits header + 1 row + footer.
3. Verify duplicate display names keep distinct identities, long names ellipsize cleanly without overflowing, rapid reopen does not leak or crash, and `Escape`, clicking outside, or closing the host window leaves the session unchanged.

**Pass when** All filter transitions stay visually intact with zero accidental insertions or file dialogs, popup chrome stays inside host bounds across all edges/sizes/scales, and cancellation makes zero changes to the session.

## VER Build Identification & Release Proposals (ADR-0169)

### VER-01 · Consistent build identification across title bar, About, CLI `--version`, logs & upgrades

**P0 | Setup.** Two packaged builds sharing the same semantic version (`0.1.0`) with distinct CI build numbers (e.g. `Build 901, attempt 1` and `Build 902, attempt 2`), plus a local incremental build.

1. Launch Build 1, verify startup and post-song window titles (`<Song> [*] | Mr Music Studio v0.1.0 (Build 901)`), run `--version`, open **Help → About Mr Music Studio**, click **Copy build info**, and inspect the session log.
2. Verify **Copy build info** includes version, build number, attempt, commit, build kind, package type, OS, and architecture, and contains **zero** local user paths, song data, or API credentials.
3. Install/open Build 2 (same semantic version `0.1.0`, higher build number `Build 902`) and verify all surfaces immediately show `Build 902`, `attempt 2` with zero settings/project loss.
4. Make a local commit and run an incremental build without re-running CMake configure; confirm `--version` automatically refreshes to the new short commit SHA. Also verify a `.git`-free source copy builds cleanly with commit `unknown`.

**Pass when** Every surface reports the exact build identity consistently from one shared formatter, two builds of the same semantic version are unambiguously distinguishable, incremental local builds refresh automatically, and no private data leaks into About/clipboard output.

### VER-02 · Reviewable release version proposal & tag-mismatch guard

**P1 | Setup.** `node --test scripts/tests/propose-release.test.mjs` and `node scripts/propose-release.mjs --check-tag ...`.

1. Run the automated fixture suite covering patch fixes, minor features, pre-1.0 breaking changes, docs-only no-bump commits, unclassified commits requiring review, source-vs-tag discrepancies, and idempotent reruns.
2. Run `node scripts/propose-release.mjs --check-tag v0.1.0` (must exit `0`) and `node scripts/propose-release.mjs --check-tag v0.2.0` (must exit non-zero explaining the mismatch).

**Pass when** All 10 proposal fixtures pass, mismatched tags are rejected in dry run, and no tag or GitHub release is ever published automatically.

## EXP-META Verified Song Info Export Metadata (ADR-0170)

### EXP-META-01 · Embedded & independently read-back Song Info across WAV, FLAC, Ogg, MP3, stems & alternate masters

**P0 | Setup.** Song with full Song Info including Unicode (`Slipping Like Sand` / `Danyel OZ` / `José Núñez` / `Single` / `Dm` / `2026-01-15`), plus edge-case songs titled `"None"`, quotes & trailing backslashes (`Don't Stop "Now" \`), modal keys (`D Dorian`), and blank Song Info.

1. In **Export**, verify **Edit Song Info...** opens the Song Info editor and blank Title/Author displays a clear warning before exporting.
2. Export WAV (16-bit, 24-bit, 32-bit float), FLAC (16/24-bit), Ogg, MP3 (when LAME is installed), alternate masters (**Master → Export versions**), and stems. Rename every exported file to an unrelated filename.
3. Inspect each renamed file with an independent container reader (`ms_export_tests`, `ffprobe` where installed) AND **Windows Explorer Properties → Details** on Windows.
4. Verify WAV places RIFF `LIST/INFO` (with `ICMT`, not `CMNT`) after `data` so Windows Explorer displays `Title`, `Contributing artists`, `Authors`, `Year`, and `Comments`. Confirm audio PCM remains bit-identical regardless of Song Info, overwriting an existing export updates its tags cleanly, and no Git SHA or build number ever appears in Song Info tags.

**Pass when** Independent readers and Windows Explorer confirm Title, Artist, Year, and Credits survive renaming across formats, `ExportDialog` and `MasterView` accurately report `Metadata verified` / `Some credits stored in Comments` with expandable field comparisons, and audio samples are unchanged.

### EXP-META-02 · Metadata verification failure safety & recovery (protecting existing masters)

**P0 | Setup.** Existing master file at destination path plus fault-injection tests in `ms_export_tests "[faults]"` (dropped Title/Artist, corrupt unreadable output, and a verified mix paired with a failed stem).

1. Run export with simulated verification failure over an existing destination file. Confirm export fails clearly, the existing destination file's bytes/hash remain **100% untouched**, and no claim of `"Tagged with the song info"` appears.
2. Verify that when a mix passes metadata verification but a stem fails, overall status reports failure and names the failing stem (the mix never masks a failed stem).
3. Exercise **Save unverified copy...** in the Export dialog and confirm it writes only to a separate chosen filename with explicit user confirmation.

**Pass when** Existing masters are never overwritten on failed/unreadable tag verification, per-file failure reporting is truthful across mix and stems, and recovery writes only to a new file.

## P3 Phase 3 · Recording and Alignment

### P3-F01 · Retrospective Record (ADR-0171)

**P0 | Setup.** Clean session and an older `.mssong` project with an existing vocal comp; audio input configured (44.1 / 48 / 96 kHz, mono and stereo; 64 / 256 / 1024 blocks).

1. Confirm microphone history starts **Off** (`0` bytes allocated, zero samples retained when speaking/playing). Open **Guides → Record, recover and refine takes** and confirm opening Help never enables capture or starts recording.
2. Enable **Retrospective input history** for Input 1 (mono), confirm the persistent `MIC` indicator stays visible even while transport is stopped, and verify bounded RAM estimate (`sampleRate × channels × seconds × 4 bytes`).
3. Keep track arm **Off** and input monitoring **Off**. Play backing audio and sing/feed a known vocal signal on Input 1. Open **Recover last…**, confirm **Preview** plays only Input 1 (zero backing bleed, zero disk write), then click **Cancel** and verify zero files were written and the project is unchanged.
4. Repeat across wraparound, stopped transport, loop wrap, tempo change, and a simulated device drop/restart. Confirm gaps are flagged with `GAP` markers and cross-gap selections are refused (never stitched silently).
5. Recover a clean continuous phrase at **Original timeline position** (latency compensated once) onto a track with an existing comp. Confirm a single undoable take is added while the existing comp stays intact, undo/redo restores cleanly, reopening `.mssong` keeps the take, and opting out / replacing device / closing project clears volatile RAM without ever silently re-enabling capture. Confirm master Audio Logger and MIDI Score Log remain independent.

**Pass when** Default-off holds, recovered audio contains only the selected physical input, gaps are visible and never stitched, latency is compensated once, existing comp survives, undo/reopen work cleanly, and master/MIDI loggers stay unaffected.

### P3-D02 + P3-F02 · Comp Assistant, Punch Assistant & Combined Release Test (ADR-0172)

**P0 | Setup.** Three vocal takes over a 4-bar verse (`[0, 16)`) containing a clipped word, a clean alternative, an expressive slide, and a spoken/rap line, plus a test fixture where all takes clip on one word (`44.1 / 48 / 96 kHz`).

1. Open **Takes (F8)** and click **Analyze takes**. Verify zero project mutation occurs from analysis alone, up to two concrete reasons are displayed per phrase, ties preserve the current take, expressive slides and spoken/rap lines are not penalized, and excluded takes are never recommended.
2. Adjust phrase boundaries in the `PHRASES` strip without stretching audio. **Lock** phrase 1 (`[0, 4)`), rerun **Analyze takes**, and confirm the lock survives.
3. Click **Audition A/B** to check both joins, then click **Use phrase** on phrase 2 (`[4, 8)`). Verify the previous comp is preserved in the alternate-comp switcher with click-free transitions and one-step Undo.
4. Click **Punch this phrase** on a clipped word in phrase 3 (`[10, 12)`), plus validate start-of-song (pre-roll clamped to `0.0`), middle, and end punch ranges. Confirm staging a punch **never** starts recording, empty ranges and locked-neighbor overlaps are blocked, and manual input confirmation + **Record punch** are required.
5. Record a replacement punch take: verify the previous comp stays active before **Keep**, test **Compare**, **Retry**, and **Cancel**, then click **Keep**. Compare old and new comp versions, undo, redo, save `.mssong`, and reopen.

**Pass when** Comp suggestions, explanations, slide/spoken protection, ties, exclusions, locks, alternate comps, and punch boundaries survive every step including undo/redo and save/reopen, and recording never starts automatically.

### P3-E03 · Phase Align (Two Microphones, ADR-0173)

**P0 | Setup.** Two audio tracks from the same performance (e.g., close + room guitar mics) with known positive (`+48` samples at 48 kHz = `+1.00 ms`), negative (`-73` samples), and zero (`0`) offsets with both normal and inverted polarity across `44.1 / 48 / 96 kHz`, plus silence, unrelated noise, and pure periodic sine fixtures.

1. Open **Phase Align (two mics)...** from the Mixer channel menu or **Edit > Phase Align (two mics)...**. Confirm Reference A (fixed), Target B (adjusted), representative window controls, and the explicit sign legend (`+` advances Target B earlier; `-` delays Target B later; Reference A fixed).
2. Click **Analyze** on known broadband offsets and inverted polarity. Confirm recovered shift is within `<= 1` sample, polarity is identified accurately, and confidence + before/after correlation update without mutating the song.
3. Repeat **Analyze** on silence, unrelated sources, and a pure periodic sine wave. Confirm explicit warning status and **zero** automatic shift or polarity change.
4. Audition **Play Original (A)** vs **Play Aligned (B)** in **Mono A/B** (default) and **Stereo A/B** at matched RMS levels; verify independent Shift B and Invert polarity controls.
5. Click **Apply** and verify one-step Undo/Redo, **Reset**, Reference A immutability, linked channel preservation, zero `delayMs` stacking, byte-identical source WAVs, `.mssong` save/reopen, track freeze, and offline mono-sum export body restoration.
6. Confirm `P3-D01 · Vocal Align` remains strictly separate from fixed two-mic Phase Align.

**Pass when** Broadband offsets recover within 1 sample with accurate polarity, uncertain material receives no automatic change, Mono A/B restores body at matched level, and Apply/Reset/Undo/Save/Reopen/Export keep Reference A and source WAVs untouched.

### P3-D01 · Vocal Align (Lead to Doubles, ADR-0174)

**P0 | Setup.** One mono Lead vocal track and one or more mono Double vocal tracks containing `30`, `70`, and `120 ms` phrase timing offsets, a natural inhalation breath, and one omitted word across `44.1 / 48 / 96 kHz`.

1. Open **Vocal Align...** from the **Takes** tab (confirming it preloads the active Takes beat range) or via **Edit > Vocal Align (lead to doubles)...**. Confirm it is strictly separate from **Phase Align (two mics)...**.
2. Click **Analyze**. Confirm phrase starts and consonants are matched, timing differences are displayed, the omitted word is flagged as **Missing word (unforced)**, and the breath is shaded as **Protected**.
3. Add and drag a manual anchor in the anchor lane (and attempt to drag across an adjacent anchor); confirm anchors never cross and right-click removes a manual anchor cleanly.
4. Set **Align strength** to `100%` and audition **Preview Original (A)** vs **Preview Aligned (B)** in memory (zero disk writes). Verify median timing residual is `<= 10 ms` on confident matched words, pitch stays preserved, missing word stays unforced, and breaths remain natural.
5. Click **Apply to checked** across one or multiple doubles. Verify one-step Undo/Redo, `.mssong` save/reopen, offline export, and that both the Lead track and all original raw Double WAV files stay byte-for-byte untouched.

**Pass when** `30 / 70 / 120 ms` offsets align to `<= 10 ms` median residual with preserved pitch and natural breaths, anchors never cross, missing words stay unforced, and Lead/raw WAVs survive Undo, reopen, and export untouched.

### UI-07 · Unfocused Hover-Wheel Editing Across All 47 Built-In Plug-Ins (v5.1)

**P0 | Setup.** Disposable project (never an active user mix). Confirm running build via `Help > About` and `--version` (`Build 520` / `ee03499` or newer). Place keyboard focus on an unrelated control outside the plug-in editor.

1. **Reference (`Mr Limiter`):** Open `Mr Limiter` with focus elsewhere. Hover `Ceiling`, `Input`, and `Release` one by one and turn the mouse wheel one notch up then one notch down with zero clicks. Confirm each knob edits only its own parameter on the first notch and focus stays elsewhere.
2. **Primary Target (`Mr Compressor` — all 10 dials + `LIMIT` Ratio):** Open `Mr Compressor` fresh in `COMP` mode (`Threshold = -30.0 dB`, `Attack = 20 ms`, `Mix = 50%`, all other dials away from endpoints). Hover `Threshold`, wheel up 1 notch (`-29.5 dB`), wheel down 1 notch (`-30.0 dB`). Move directly to `Attack` without clicking (`21 ms`), then directly to `Mix` without clicking (`51%`). Test all 10 dials (`Gain`, `Saturation`, `Threshold`, `Knee`, `Ratio`, `Attack`, `Release`, `Sustain`, `Makeup`, `Mix`) in both directions, with `Shift` fine step, and over blank background space (zero change). Switch to `LIMIT` mode and confirm `Ratio` ignores wheel input and preserves its stored `COMP` value when returning to `COMP`. Repeat at `100%` and `150%` display scale.
3. **All 47 Active Built-In Plug-Ins (`353` faceplate controls):** Run the automated Win32 `HWND` peer regression suites:
   - `ms_v51_plugins_ui_tests.exe "[compressor-dials]"` (`456` assertions)
   - `ms_v51_plugins_ui_tests.exe "[all-47-controls]"` (`1,621` assertions across all 47 plugins / `353` controls, including `Mr Vocal Rider` manual editable vs Real-Time Ride protected automatic Rider fader, `Mr De-esser` Lift/Tame, `Mr. Soother` zero-delta safety, `Mr Tuner` A4 `RefPill`, and `Mr Granular` skewed-knob zero-delta safety)
   - `ms_v51_plugins_ui_tests.exe "[hover-wheel]"` (`2,093` assertions across 3 test cases)
4. **Manual Desktop Spot-Check:** Verify ordinary scrolling over blank Controls drawer space and preset lists, Undo/Redo, double-click reset, drag, and typed inline entry on the installed Build 520+ package.

**Pass when** Every enabled faceplate knob/dial/fader/slider across all 47 built-in plug-ins responds on the first unfocused wheel notch without clicking or transferring focus, disabled controls remain protected, zero-delta events are ignored, and all automated + manual checks pass on the published `releases/latest` installer.

## Assistant tool coverage

The pinned source registers 69 tool names. With Tools visible, record the actual tool invoked for every corresponding operation. If a model takes an equivalent route, mark the functional outcome separately and leave the named tool variant unverified until observed. [Tool registry](https://github.com/glenwrhodes/OpenDaw/blob/43f6f378dafe8f137f28049d19655207a4109adf/src/ai/AiToolDefs.cpp)

| Script | Named operations to verify |
| - | - |
| AI-02 | `get_project_info`, `get_track_list`, `get_track_info`, `create_audio_track`, `create_midi_track`, `create_bus_track`, `delete_track`, `rename_track`, `set_track_mute`, `set_track_solo`, `set_track_volume`, `set_track_pan`, `set_track_mono`, `set_track_record_enabled` |
| AI-04 | `list_instruments`, `set_track_instrument`, `list_available_effects`, `get_track_effects`, `add_effect_to_track`, `remove_effect_from_track`, `set_effect_parameter`, `set_effect_bypass` |
| AI-03 | `get_available_inputs`, `assign_input_to_track`, `clear_track_input`, `set_track_output`, `clear_track_output`, `add_send`, `set_send`, `remove_send` |
| AI-05 | `play`, `stop`, `record`, `set_position`, `get_transport_state`, `set_tempo`, `set_time_signature`, `save_project`, `undo`, `redo` |
| AI-07 | `analyze_track_levels`, `analyze_master_levels`, `measure_mix_loudness`, `analyze_frequency_balance`, `analyze_stereo_image`, `analyze_transients`, `analyze_masking` |
| AI-08 | `apply_mix_preset`, `set_track_target_peak`, `set_track_dynamic_goal`, `set_reverb_character`, `set_bus_glue`, `set_master_target` |
| AI-09 | `create_mix_buses_from_roles`, `auto_route_by_name_patterns`, `group_tracks_by_inferred_role`, `preview_mix_plan`, `commit_last_mix_stage`, `revert_last_mix_stage` |
| AI-06 | `setup_midi_channels`, `set_channel_name`, `get_channel_names`, `create_midi_clip`, `add_midi_notes`, `get_clips_on_track`, `clear_midi_notes`, `set_clip_channel`, `get_midi_notes`, `remove_midi_notes` |

## Run record

Record one line per test variant. For a failure, include the first differing checkpoint, timecode or sample position, expected and measured values, and a link to the smallest reproducible test project. Capture the application build or commit, OS, package type, driver/device, sample rate, buffer size, plugin versions and AI model where applicable.

| Run / build | Case / variant | Status | Actual result or measurement | Evidence / defect | Tester / date |
| - | - | - | - | - | - |
| Build 514 (`d826a4a`, installed) | UI-07 · Mr Compressor hover-wheel | Failed | Unfocused wheel ignored on all 10 dials until clicked (`! hasKeyboardFocus` guard). Red-to-green proof failed `41/456` assertions in `[compressor-dials]`. | Fixed in PR #202 (`949d955`) | User recordings + Automated QA / 2026-12-19 |
| Build 516 (`949d955`, portable `17265010910`) | UI-07 · Release delivery & live launch | Blocked (publish) / Passed (launch) | Portable launch title confirmed `Build 516`; Windows CI passed `1,361` tests, but Linux `1021 - P3-F01: InputHistoryLog` (`42 < 200`) skipped `Publish latest build`. | Linux flake fixed in PR #204 (`ee03499`, zero weakened assertions) | Automated QA / 2026-12-19 |
| PR #203 (`93ab8e5`) & Build 520 (`ee03499`, published `releases/latest`) | UI-07 · Automated 47-plugin / 353-control Win32 peer suite | Passed (automated) | `[compressor-dials]` `456/456`, `[all-47-controls]` `1,621/1,621` (`47/47` plugins, `353/353` controls, `100%` + `150%` scale, `0` clicks, focus preserved), full `ms_v51_plugins_ui_tests` `4,703,864/92` passed; `main` CI run `50453235385` green and published `build-520-ee03499` (`HTTP 200`, SHA-256 `90e0719b...`). | `docs/QA_HOVER_WHEEL_AUDIT.md` | Automated QA / 2026-12-19 |
| Build 520 (`ee03499`, `releases/latest/download/MusicStudio-Windows-Setup.exe`) | UI-07 · Manual physical-mouse desktop sign-off | Pending | Awaiting owner interactive verification (Help > About `Build 520`, physical mouse wheel on Mr Limiter + Mr Compressor + drawer scroll). | `docs/QA_HOVER_WHEEL_AUDIT.md` | Owner / Pending |

### MID-08 · Piano Roll MIDI Import/Export & Arrangement Merge MIDI Clips (ADR-0198)

- **Fixtures:** Generate the 10 deterministic synthetic files once in a fresh folder via `node ./Mr-Music-Studio-MIDI-Fixtures.mjs ./midi-qa-01` (`01-Three-Parts.mid` through `10-Tempo-And-Meter.mid`).
- **Arrangement Import (`A01`–`A05`, `B01`–`B03`, `G01`–`G02`):** Import via File (`Ctrl+I`), Browser, or Arrangement drop. Verify `Separate tracks` (default), `One clip · Keep instruments` (`01-Three-Parts.mid` -> one 58-bar clip, `746` notes, piano bar 55, drums bar 58), `One clip · One instrument` (pitched target excludes 10 Ch 10 drum notes -> `736` notes by default, `746` when explicitly enabled, program/bank CCs stripped), All/None + track/channel filters preserving `MidiPartKey` mappings, tempo keep/adopt warnings, and clear rejection of 33 parts, SMPTE, truncated, and Type 2 files.
- **Piano Roll MIDI (`E01`–`E03`, `F01`–`F03`, `H01`–`H02`):** Use Piano Roll **MIDI ▾** (or Tools -> MIDI in narrow docks), external `.mid`/`.midi` drop, or Browser `midi:` drop onto the note grid. Verify zero Arrangement tracks created, song tempo/meter unchanged, `Blend`, `Replace instrument contents` (with explicit confirmation), `New pattern`, `Make independent copy` on shared patterns, `Align first note` common origin, single-instrument export (`Ctrl+Shift+M`), and whole-pattern Type 1 export (`480` PPQ, `111,360` end tick for 58 bars, safe sibling-temp write).
- **Arrangement Merge (`C01`–`C03`, `D01`–`D02`):** Select 2+ editable MIDI pattern clips and choose right-click **Merge MIDI Clips…** or **Edit > Merge MIDI Clips…**. Verify default `Keep instruments` on a new MIDI track with **Mute contributing originals** (mutes ONLY contributing clip IDs; source patterns and unselected occurrences remain untouched; 1-step Undo restores unmuted originals and removes merged track/clip/pattern), `Keep originals playing` double-playback warning, playback-equivalent trimmed offsets/repeats/carried CC64/swung steps, and rejection of invalid/frozen/comp/partial-group selections.

### RTG-01 · v5.1 Routing Workspace, CPU Isolation, Send Badges & Outputs Rack (ADR-0199)

- **Automated Verification (`ms_routing_workspace_tests`, `ms_model_tests [routing]`, `ms_songfile_tests [routing]`, `ms_engine_tests [routing]`, `ms_keys_tests`):**
  - Visual node moves (including negative coordinates), Output Rack moves, visual group create/collapse/expand, Arrange, Reset layout, and undo/redo/history jumps across layout-only steps trigger **0** `ProjectPlayer::setProject()` rebuilds.
  - Continuous send level drags and hover-wheel adjustments on already-active sends use lock-free `setLiveSendLevel()` with **0** `setProject()` rebuilds while preserving polarity inversion, pre/post tap, PDC delay, and automation priority; offline render before and after layout changes is bit-identical (`0.0f` max diff).
  - Non-destructive `readChannelPeak()` serves identical readings to concurrent Mixer, Routing, and FloatingStrip consumers without meter theft.
  - Matrix wheel burst keys use `(row, target)` pairs so `(1, 105)` and `(2, 5)` never collide into one undo step; pure horizontal wheel is ignored.
  - Send badge modes (`Auto` / `Always` / `On focus`): hidden badges never steal input; exposed badges respond to immediate unfocused hover-wheel; static `−∞` recovers upward to finite positive gain without unmuting muted sends; automated zero-base sends remain live.
  - Song format stays `version = 3`; negative coordinates, `routingView` camera/rack/destinations/missing hardware pairs/visual groups round-trip cleanly; malformed/future `routingView` falls back safely; `.mschannel` presets exclude `graphLayout`.
- **Release Benchmark Harness (`ms_routing_bench`, Windows x64 Release, `1675×681`, `48 kHz / 256 smp`):**
  - `B06` Matrix Loop p95: 26 ch `23.578 ms` -> `4.174 ms` (`5.6×`); 64 ch `159.736 ms` -> `4.258 ms` (`37.5×`); 125 ch `834.945 ms` -> `4.628 ms` (`180.4×`).
  - `B05` Graph Loop max spike (26 ch): `41.038 ms` -> `19.751 ms`.
  - `setProject()` rebuilds during `B09` MoveAndRelease (`12/12/6` -> `0/0/0`), `B10` DragSend (`48/48/24` -> `0/0/0`), `B17` FoldUnfold (`0/0/0`), and `B18` MoveRackUndo (`0/0/0`); `B14` real repatch (`3` -> `3`).
  - Full Before/After CSV archived at `E:\Projects\Music Studio\assets\QA\Routing-v51-Audit\Mr-Music-Studio-Routing-Benchmarks.csv` (unrun interactive desktop walkthrough rows marked `Not run` pending owner live desktop sign-off).

### TRN-01 · Monitor-Only Mr Translate in Mastering (`Master > Verify > Checks` & Control Room, ADR-0200)

- **Automated Verification (`ms_dsp_tests [translate]`, `ms_engine_tests [translate]`, `ms_setup_tests [translate]`, `ms_export_tests [translate]`, `ms_songfile_tests [guides]`, `ms_translate_view_tests`):**
  - `DSP01..06`: All 8 factory presets match exact spec table; audio transfer matches plotted response within `< 0.25 dB` at `44.1 / 48 / 96 kHz`; pre-fold correlation reads `+1.00` (identical), `-1.00` (inverted), and unavailable on silence; weighted `Match levels` clamps to `±12 dB` and holds through `-70 dBFS` quiet gaps; complementary crossfades avoid midpoint boost and bypass stays bit-exact.
  - `ISO01..13`: Control Room OFF/ON × Cue OFF/ON isolation keeps Cue (`Out 3-4`) bit-exact untouched; Cue and channel `directOut` pair collisions refuse audition cleanly; recording and round-trip latency probes disengage before block 0; offline WAV exports (`baseline-a.wav` vs `candidate-export.wav` verified via `Mr-Translate-WAV-Checks.cjs compare`) and `MasterAnalysis` loudness/true-peak remain bit-exact (`0` changed samples, `0.0` max delta).
  - `SRC01..06`: DAW-clock-synced Reference stays aligned within `1` sample after `100` fractional loop wraps with `44.1 kHz -> 48 kHz` resampling and fades smoothly back to Mix past EOF without independent looping.
  - `UX01..07`: Entry from `Master > Verify > Checks > Open Mr Translate` and `ControlRoomDialog` shares one editor; first unfocused hover-wheel edits all 7 dials immediately without stealing focus; tile clicks preserve `Match`/`Level` while factory preset loads reset both; `A`/`B` banks & directional copy persist without live `source`/`active`/paths/speakers; Escape/Back/dock switch disengages cleanly without dirtying the song or auto-ticking `verify`.
  - `UX08`: Opens `Off`; choosing a device tile or preset turns it `On`; the button switches it `Off`/`On`; when recording, a song change or an audio restart disengages the engine, the button shows `Off` (ADR-0229).
- **Release Offline Callback Benchmark Harness (`ms_translate_bench`, Windows x64 Release, 60 cells across `44.1/48/96 kHz` & `32..2048` frames):**
  - `48 kHz / 128 f` (`2666.7 us` budget): `B0` closed `7.48 us` (`0.28%`), `B1` open bypassed `10.25 us` (`0.38%`), `B4` Phone + Match + FFT `17.27 us` (`0.65%`), `B6` Reference resampled + Compare FFT `27.02 us` (`1.01%`), `B9` worst-case CR+Room-EQ+Cue+switching `30.49 us` (`1.14%`), `0` overruns across all 60 cells.
  - Full CSV archived at `E:\Projects\Music Studio\assets\QA\Translate-v51-Audit\Mr-Translate-Mastering-Benchmarks-Measured.csv` (live physical audio-interface ASIO/WASAPI walkthrough runs remain `NOT RUN` pending owner live desktop testing).

For retest, repeat the same fixture, settings and affected variant on the candidate build. Keep the original failure row and append the retest outcome.
