# Mr. Vocal Studio Desktop Edition - User Manual

- Version: `1.0.0`
- Publisher: `Danyel OZ`
- Identity Manifest: `resources/manifests/mr_vocal_studio_desktop_manifest.json`
- License: GNU Affero General Public License v3.0 only (`AGPL-3.0-only`, see `LICENSE` and `docs/MR_VOCAL_STUDIO_LICENSING.md`)

---

## 1. Overview: Five Outputs, Two Installers, Zero DAW Dependency

**Mr. Vocal Studio Desktop Edition** packages the native Mr. Vocal Studio DSP rack (`ms_dsp`) into a standalone desktop vocal recorder and cross-DAW audio plug-in suite. It installs cleanly side-by-side with **Mr Music Studio** (or completely without it) and has zero runtime dependency on the Mr Music Studio DAW executable, project files, or bundled soundfonts.

| Output | Platform | Format | Default Install Path | Bundle / App ID |
| --- | --- | --- | --- | --- |
| Standalone App | Windows 10/11 (x64) | `.exe` | `C:\Program Files\Danyel OZ\Mr. Vocal Studio\Mr. Vocal Studio.exe` | `{8C4E2A91-5D13-4F7A-B2E0-9A61D3C4E802}` |
| VST3 Plug-In | Windows 10/11 (x64) | `.vst3` | `C:\Program Files\Common Files\VST3\Mr. Vocal Studio.vst3` | `com.danyeloz.mrvocalstudio.vst3` |
| Standalone App | macOS (Universal arm64 + x86_64) | `.app` | `/Applications/Mr. Vocal Studio.app` | `com.danyeloz.mrvocalstudio` |
| VST3 Plug-In | macOS (Universal arm64 + x86_64) | `.vst3` | `/Library/Audio/Plug-Ins/VST3/Mr. Vocal Studio.vst3` | `com.danyeloz.mrvocalstudio.vst3` |
| AUv2 Plug-In | macOS (Universal arm64 + x86_64) | `.component` | `/Library/Audio/Plug-Ins/Components/Mr. Vocal Studio.component` | `com.danyeloz.mrvocalstudio.au` |

The five outputs are delivered via two native installers:

1. **Windows Installer (`.exe`, Inno Setup 6):** Installs the Windows Standalone App and the Windows VST3 Plug-In, registers the application in Windows Installed Apps under AppId `{8C4E2A91-5D13-4F7A-B2E0-9A61D3C4E802}`, and places license texts in the `Licences` folder beside the app.
2. **macOS Installer (`.pkg`, Universal Component Package):** Installs the macOS Standalone App, macOS VST3 Plug-In, and macOS AUv2 Plug-In with three independent component receipts (`com.danyeloz.mrvocalstudio.pkg.app`, `com.danyeloz.mrvocalstudio.pkg.vst3`, `com.danyeloz.mrvocalstudio.pkg.au`), allowing users to select or deselect individual components during installation.

Both the Standalone App and the VST3/AUv2 plug-ins share the exact same DSP engine, factory preset bank, Mr. Soother child preset bank, Vocal Moment actions, and portable `.mvpreset` exchange format.

---

## 2. Signal Flow and Architecture

Mr. Vocal Studio runs a **16-slot reorderable internal rack** inside a single vocal workspace:

- **12 Core Stages** (bypassed by default on `Init` for a unity-gain dry baseline):
  1. `01 PitchTune` (`mrAutoPitch`) - pitch correction and formant/register handling
  2. `02 Gate` (`gate`) - noise gate and background suppression
  3. `03 Studio EQ` (`studioEq`) - surgical and tonal equalization
  4. `04 Mr FET` (`fetCompressor`) - fast FET vocal compression
  5. `05 De-esser` (`deEsser`) - sibilance control
  6. `06 Drive` (`saturator`) - harmonic warmth and saturation
  7. `07 Double` (`mrDoubler`) - stereo vocal doubling
  8. `08 Chorus` (`chorus`) - modulation and ensemble width
  9. `09 Echo` (`echoDelay`) - tempo-synced or free vocal delay
  10. `10 Space` (`spaceReverb`) - room, hall, and plate ambience
  11. `11 Reverse Swell` (`reverseSwell`) - causal live reverse swell and tempo-grid stutter
  12. `12 Limit` (`limiter`) - peak control and output ceiling
- **Optional Stage `03b Mr. Soother` (`mrSoother`):** Placed after `03 Studio EQ` and bypassed by default. Provides adaptive resonance suppression with standalone parity and its own **44 Mr. Soother child presets** (kept independent from the parent chain presets). Can be moved after `04 Mr FET` to tame compressor bite.
- **3 Spare Slots:** Up to 16 total stages may be populated, reordered (drag-and-drop or keyboard Move Up/Down), duplicated, replaced, locked, or soloed click-free.

### Additional Signal-Path Features

- **Vocal Stabilizer & Adaptive Breath Control:** Global pre/post tonal stabilization (`stabilizerStrength`, `stabilizerSpeed`) and smooth inhale/tail attenuation (`breathAttenDb`, `breathSens`) that operate independently of narrow Mr. Soother cuts.
- **8-Voice Harmony Builder:** Generates up to 8 independent harmony voices beyond the dry lead with per-voice interval, level, pan, timing, formant, mute, and solo controls, driven by MIDI chord input or manual key/scale/chord selection.
- **111 Factory Parent Presets:** `Init` (1 unity-gain dry baseline) + **110 sounds** (98 vocal presets `mrVocalStudioV01..V98` + 12 instrument presets `mrVocalStudioI01..I12` with voice-specific pitch/formant/harmony tools off), organized into 5 Signature Collections (*Small Room*, *Midnight*, *Modern Pop*, *Vocal Restoration*, *Instrument Studio*).
- **12 Vocal Moment Actions:** Non-destructive phrase treatments (`Last Word Echo`, `Emotional Bloom`, `Whisper Shadow`, `Reverse Entrance`, `Telephone Word`, `Stutter`, `Octave Drop`, `Octave Lift`, `Stereo Throw`, `Tape Stop`, `Underwater`, `Choir Bloom`).
- **6 Linked Workspaces:** `Vocal Desk`, `Quick Mix`, `Signal Rack`, `Reference Match`, `Moments`, and `Preset Library`, all operating on one canonical rack state and single-step undo history.
- **14 Built-In Looks & Zoom:** All 14 WCAG 2.2 AA Looks (including *Paper Atelier Soft*, *Gallery Soft*, and *Linen Soft*) with continuous UI zoom from **50% to 200%** via the bottom-right resize grip (double-click to reset to 100%).

---

## 3. Standalone Recorder Workflow

The Standalone App is designed for singers, podcasters, and songwriters who want to record, monitor, audition vocal chains, and export finished WAV stems without opening a DAW.

### 3.1 First Launch and Microphone Permission

1. Launch **Mr. Vocal Studio** from the Windows Start Menu or macOS `/Applications`.
2. **macOS:** Grant microphone access when macOS prompts for `NSMicrophoneUsageDescription`. If denied, enable it later in *System Settings > Privacy & Security > Microphone* and restart the app.
3. **Windows:** Ensure *Settings > Privacy & security > Microphone* allows desktop apps to access your microphone.
4. Open **Audio Settings** (top toolbar gear icon) and verify your input and output devices before arming a track.

### 3.2 Audio Driver Setup (WASAPI, ASIO, Core Audio)

- **Windows (ASIO - Recommended for Live Tracking):** Select your audio interface's native ASIO driver, choose your microphone input channel (mono) and headphone output pair (stereo), and set buffer size to `64` or `128` samples at `48 kHz` for minimal round-trip latency.
- **Windows (WASAPI):** Use *Windows Audio (Exclusive Mode)* or *Windows Audio (Low Latency Mode)* when no ASIO interface is connected. Avoid routing monitoring to open speakers while a microphone is live to prevent feedback.
- **macOS (Core Audio):** Select your USB/Thunderbolt interface or built-in audio device. Buffer sizes of `64` to `128` samples at `48 kHz` are recommended for live vocal monitoring.

### 3.3 Dry Recording Safety

The Standalone Recorder **always captures the raw, dry microphone signal to disk** before the Mr. Vocal Studio rack:

- You hear the full processed vocal chain in your headphones (use **Tracking** mode for ~2.0 ms causal latency at 48 kHz).
- After recording, you can switch to **Mixing** mode, swap presets, adjust macros, reorder stages, or re-run Analyze non-destructively without re-singing the take.
- Input Trim (`inputTrimDb`) and hardware preamp gain should be set so loud peaks sit around `-12` to `-6 dBFS` with zero hardware clipping.

### 3.4 Backing Track Import and Transport

1. Click **Import Backing** (or drag a WAV/AIFF/FLAC/OGG file onto the backing lane).
2. Set the session **Tempo (BPM)** and **Key / Scale** (or run Smart Key Finder on the backing track).
3. Use the Backing Level trim to balance the instrumental behind your vocal in headphones.
4. Enable Count-In or Metronome if desired, press **Record**, and capture takes non-destructively.

### 3.5 Saving and Opening Sessions (`.mvsession`)

Save your standalone work as a `.mvsession` file. A `.mvsession` stores:

- Dry vocal take audio references (or embedded/co-located take audio),
- Backing track reference and alignment/gain,
- Tempo, key, scale, and transport loop markers,
- The full Mr. Vocal Studio rack state (all 16 slots, outer parameters, nested Mr. Soother state, A/B snapshots, and active preset metadata).

### 3.6 Offline WAV Export

Open **Export WAV** to render your vocal offline at full **Mixing** quality (temporary Solo, Delta, and Listen monitor modes are automatically cleared prior to export):

- **Bit Depth:** `16-bit PCM`, `24-bit PCM`, or `32-bit IEEE Float`.
- **Dither:** Optional TPDF dither (recommended when exporting to `16-bit PCM`; disabled for `32-bit Float`).
- **Tails:** Configurable tail length (e.g., `0 s` to `10 s`) so `09 Echo`, `10 Space`, and `11 Reverse Swell` decays finish cleanly without abrupt truncation.
- **Render Scope:** Processed Vocal Stem, Dry Vocal Stem, or Full Mix (Vocal + Backing).
- **Metadata:** Optional RIFF INFO / BWF tags (Title, Artist, Tempo, Key, Software version).

---

## 4. Plug-In Workflow (VST3 and AUv2)

Insert **Mr. Vocal Studio** on a vocal channel or vocal bus in your DAW.

- **Plug-in Identity:** Manufacturer Code `Dnoz`, Plug-In Code `Mvst`, AU Type `aumf` (`kAudioUnitType_MusicEffect`).
- **Why `aumf` on macOS:** Registering as a Music Effect allows Logic Pro, GarageBand, and other AU hosts to route both audio and MIDI (for real-time MIDI-driven Harmony Builder chords) into the plug-in.

### 4.1 Bus Layouts and Sidechain Routing

Mr. Vocal Studio supports:

- **Mono -> Mono** (dry mono vocal tracking or mono vocal channel),
- **Mono -> Stereo** (mono vocal input feeding stereo `07 Double`, `08 Chorus`, `09 Echo`, `10 Space`, and 8-voice Harmony),
- **Stereo -> Stereo** (stereo vocal bus or double-tracked vocal group),
- **Optional Sidechain Input** (mono or stereo): Used by `03b Mr. Soother` external key detection and `Reference Match` sidechain comparison. When no sidechain is connected, Mr. Soother never self-keys falsely; it falls back cleanly to internal detection or displays `Choose a key` when External Key mode is selected.

### 4.2 MIDI Harmony vs. Manual Chord Fallback

- **MIDI-Driven Harmony:** Route a MIDI track (chords or guide notes) into the Mr. Vocal Studio plug-in input. The 8-voice Harmony Builder tracks incoming MIDI notes in real time.
- **Manual Key/Scale Fallback:** When no MIDI input is connected (or in hosts that do not route MIDI to audio effects), set `Follow Song Key` off and select `Key` (`C..B`) and `Scale` (`Chromatic..Pentatonic Minor`), or select chords manually inside the Harmony Builder panel. If no key is provided, Mr. Vocal Studio never silently assumes C major; it remains in Chromatic/manual state until you set a key.

### 4.3 Tracking vs. Mixing Latency

Switch between **Tracking** and **Mixing** via the header toggle (`trackingMode`, parameter index 4):

| Mode | Behaviour | Measured Latency @ 48 kHz |
| --- | --- | --- |
| **Tracking** | Causal low-latency PitchTune path; Mr. Soother switches to `lowLatency=1` (0 samples); lookahead limiter and non-causal reverse swell substitute cleanly and indicate active substitutions in the header. | `0` samples (`0.00 ms`) unity / Soother; `96` samples (`2.00 ms`) with PitchTune active |
| **Mixing** | Full-quality spectral Mr. Soother, lookahead limiting, full-precision pitch correction, and phase-aligned parallel Mix with exact host delay compensation (PDC). | `1024` samples (`21.33 ms`) with spectral Mr. Soother; up to `1856` samples (`38.67 ms`) with PitchTune + Soother + Limiter |

Always record in **Tracking** mode and switch to **Mixing** mode before final EQ, reverb balancing, and offline bounce.

### 4.4 Bounded Pre-Rack Analyze and Moments

Inside a DAW plug-in host, Mr. Vocal Studio does not have direct random-access timeline editing over the host's audio clips. Instead:

- **Bounded Pre-Rack Analyze:** Captures a bounded real-time audio window during DAW playback to measure active vocal level, register, sibilance band, and tonal balance, then proposes rack edits scaled by `Analyzer Mix` (`0%..100%`) without stacking duplicate EQ bands.
- **Live / Automated Moments:** Trigger any of the 12 Vocal Moment actions directly from the `Moments` workspace or automate parameter index 31 (`mvs_moment_trigger`, values `0 = Off`, `1..12 = Moment Actions`) on a DAW automation lane.

### 4.5 Frozen 48 Host Automation Parameters

To guarantee long-term DAW project compatibility across updates, Mr. Vocal Studio exposes **48 frozen host parameters** (see `resources/manifests/mr_vocal_studio_desktop_manifest.json` for exact ranges and defaults):

- **Indices `0..17`:** Global controls (`inputTrimDb`, `outputTrimDb`, `ceilingEnabled`, `ceilingDb`, `trackingMode`, `analyzerMix`, `matchStrength`, `levelMatchAudition`, `voiceRegister`, `followSongKey`, `manualKey`, `manualScale`, `stabilizerStrength`, `stabilizerSpeed`, `breathAttenDb`, `breathSens`, `swellAmount`, `stutterRate`).
- **Indices `18..23`:** Primary Macro Bank (`macroWarmth`, `macroPresence`, `macroAir`, `macroComp`, `macroDeEsser`, `macroDrive`).
- **Indices `24..29`:** Creative Macro Bank (`macroTune`, `macroWidth`, `macroSpace`, `macroPunch`, `macroMotion`, `macroMix`).
- **Index `30`:** `mvs_bypass` (host-synchronized plug-in bypass).
- **Index `31`:** `mvs_moment_trigger` (`0 = Off`, `1..12 = 12 Vocal Moment actions`).
- **Indices `32..47`:** `mvs_assign_01` through `mvs_assign_16` - 16 assignable host automation slots that can be bound to any internal child stage parameter (bound by stable `childId` + `paramId`, so reordering rack stages never breaks DAW automation).

---

## 5. Worked Examples

### 5.1 Tracking a 72 BPM D Minor Lead (Standalone)

1. Open **Mr. Vocal Studio** Standalone, set your audio driver to ASIO (Windows) or Core Audio (macOS) at `48 kHz / 128 samples`.
2. In the top bar, set **Tempo** to `72 BPM`, **Key** to `D`, and **Scale** to `Minor`.
3. Click **Mode: Tracking** in the header (PitchTune runs at `2.00 ms` causal latency; header shows active Tracking substitutions).
4. In **Preset Library**, load **Small Bar Performance** (from *Small Room*) or **Midnight Lead** (from *Midnight*) as a starting point.
5. Sing a loud chorus line and set your interface preamp so input peaks hit `-10 dBFS`. Adjust `Input Trim` if needed.
6. Press **Record** and sing your take. The dry mic signal is written safely to disk while you monitor through the rack.
7. Stop recording, switch **Mode** to **Mixing**, and use **A/B** with **Level Match** enabled to refine `Warmth`, `Presence`, and `Space`.

### 5.2 Importing a Backing Track (Standalone)

1. From the Standalone toolbar, click **Import Backing** and choose your 24-bit WAV instrumental.
2. Confirm the session BPM (`72 BPM`) matches the backing track so `09 Echo` and `11 Reverse Swell` lock to the beat.
3. Lower the Backing fader to `-6 dB` so your headphone monitor mix gives clear vocal intelligibility without pushing headphone volume too high.
4. Record your vocal pass, then save the project as `ballad_dmin_72bpm.mvsession`.
5. Open **Export WAV**, choose `24-bit PCM`, enable a `4.0 s` tail, and export both **Processed Vocal Stem** (for delivery) and **Full Mix** (for quick review).

### 5.3 Adding a Final-Word Echo Throw (Plug-In or Standalone)

1. In your DAW, insert **Mr. Vocal Studio** on your lead vocal track and set the track to **Mixing** mode.
2. Open the **Moments** workspace and audition **Last Word Echo** (`mvs_moment_trigger = 1`) while playing the end of a phrase.
3. Show the automation lane for `Moment Trigger` (`mvs_moment_trigger`, parameter index 31) on the vocal track.
4. Draw an automation step from `0 (Off)` to `1 (Last Word Echo)` on the final syllable of the chorus, then return to `0 (Off)` on the following beat.
5. The echo tail decays cleanly through `09 Echo` and `10 Space` without cutting off abruptly.

### 5.4 Transferring a `.mvpreset` from Windows Standalone to macOS AUv2

1. On Windows Standalone, dial in your vocal chain and click **Preset Library > Export `.mvpreset`**.
2. Save the file (e.g., `Lead_Dmin_Ballad.mvpreset`) to a shared drive, USB stick, or cloud folder.
3. On macOS, open Logic Pro or GarageBand, insert **Mr. Vocal Studio (AUv2)** on a vocal track, and click **Preset Library > Import `.mvpreset`**.
4. Select `Lead_Dmin_Ballad.mvpreset`. Mr. Vocal Studio validates the printable-ASCII JSON payload (rejecting malformed or oversized files atomically) and restores the exact rack topology, child IDs, outer macros, and nested `03b Mr. Soother` settings.
5. Note that temporary Solo/Delta/Listen states and local file paths are never written into `.mvpreset`, so the transfer is clean and self-contained.

---

## 6. State Formats Comparison: `.mvpreset` vs. `.mvsession` vs. DAW Host State

| Feature | Portable `.mvpreset` | Standalone `.mvsession` | DAW Host State (VST3 / AUv2 Chunk) |
| --- | --- | --- | --- |
| Scope | Single vocal rack sound | Complete standalone recording session | Single plug-in instance inside a DAW project |
| Cross-Platform / Cross-Format | Yes (Windows/macOS, Standalone/VST3/AUv2) | Yes (Standalone Windows/macOS; relative audio refs) | Host-managed (project file `.rpp`, `.flp`, `.als`, `.logicx`) |
| 16-Slot Rack & Child Params | Saved | Saved | Saved |
| Nested Mr. Soother State | Saved | Saved | Saved |
| Outer Macros & A/B Snapshots | Saved | Saved | Saved |
| Host Assign Bindings (`mvs_assign_01..16`) | Optional / preserved when present | N/A | Saved |
| Key / Scale | Preserved unless user enables Key-Preserve on load | Saved | Saved + synced with host where available |
| Dry Vocal Takes & Backing Audio | Never included | Included / referenced | Managed by DAW timeline |
| Temporary Solo / Delta / Listen | Never saved | Never saved | Never saved |
| Printable-ASCII Atomic Codec (`<= 64 KB` rack state) | Yes | Yes (metadata + rack state) | Yes (embedded in host state chunk) |

---

## 7. Installation, DAW Rescans, Rollback, and Removal

### 7.1 Windows Installation and Removal

- **Install:** Run the Mr. Vocal Studio Windows installer (`.exe`). By default it installs the Standalone App to `C:\Program Files\Danyel OZ\Mr. Vocal Studio\` and the VST3 plug-in to `C:\Program Files\Common Files\VST3\Mr. Vocal Studio.vst3`.
- **DAW Rescan:** Open your DAW's plug-in manager and trigger a VST3 scan of `C:\Program Files\Common Files\VST3\`.
- **Uninstall:** Open *Windows Settings > Apps > Installed apps*, locate **Mr. Vocal Studio**, and click **Uninstall**. This removes the Standalone App, the VST3 bundle, and Start Menu shortcuts while leaving user `.mvpreset` and `.mvsession` files untouched.

### 7.2 macOS Installation, AU Cache Refresh, and Removal

- **Install:** Double-click the Universal `.pkg` installer and follow the prompts (you may customize which of Standalone App, VST3, and AUv2 are installed).
- **DAW Rescan / AU Cache Refresh:** After installing or updating the AUv2 component, restart Logic Pro or GarageBand. If the AUv2 plug-in does not appear immediately, log out and back in (or run `killall -9 AudioComponentRegistrar` in Terminal) so macOS refreshes its Audio Unit cache, then rescan in your DAW's Plug-In Manager.
- **Uninstall:** Run the bundled `uninstall.sh` script (with `sudo`) to remove `/Applications/Mr. Vocal Studio.app`, `/Library/Audio/Plug-Ins/VST3/Mr. Vocal Studio.vst3`, `/Library/Audio/Plug-Ins/Components/Mr. Vocal Studio.component`, and forget the three `pkgutil` receipts (`com.danyeloz.mrvocalstudio.pkg.app`, `com.danyeloz.mrvocalstudio.pkg.vst3`, `com.danyeloz.mrvocalstudio.pkg.au`). User presets and sessions in your home folder are preserved.

### 7.3 Rollback

To roll back to a previous version:
1. Back up your user `.mvpreset` and `.mvsession` files.
2. Uninstall the current version using Windows Installed Apps or macOS `uninstall.sh`.
3. Run the previous version's installer and rescan plug-ins in your DAW.

---

## 8. Support Diagnostics and Known Limitations

### 8.1 Collecting Diagnostics

When reporting an issue, include:

- OS version and CPU architecture (e.g., Windows 11 24H2 x64, macOS 15.x arm64),
- Output format (Standalone, VST3, or AUv2) and DAW name + version if applicable,
- Audio interface, driver type (ASIO/WASAPI/Core Audio), sample rate, and buffer size,
- Build version and commit hash from **Help > About** (or `--version` on the Standalone CLI),
- Steps to reproduce and whether the issue occurs in **Tracking** mode, **Mixing** mode, or both.

### 8.2 Unsigned QA Builds vs. Signed Release Candidates

- **Unsigned QA / Development Builds:** Pre-release and CI-generated QA builds are **unsigned and un-notarized**. On Windows, Microsoft Defender SmartScreen may display an "Unknown publisher" warning; on macOS, Gatekeeper will block unsigned `.pkg` / `.app` / `.vst3` / `.component` bundles unless explicitly approved by a developer/tester. Unsigned builds are for internal testing only and are **not** production-ready for general distribution.
- **Signed Release Candidates:** Production releases require valid Authenticode code signing (Windows) and Apple Developer ID signing + notarization (macOS). Do not distribute unsigned QA artifacts to end users.

### 8.3 Known Limitations

- **Plug-In Timeline Access:** In VST3 and AUv2 hosts, `Analyze` and `Moments` operate on real-time pre-rack audio and host automation (`mvs_moment_trigger`) rather than offline DAW clip modification.
- **Remote Community Preset Sharing:** Intentionally disabled/unconfigured; all preset import/export is local-only via validated `.mvpreset` files.
- **Human Listening Sign-Off:** Factory preset and Moment ear review status is tracked separately from automated DSP verification; see `docs/MR_VOCAL_STUDIO_COMPATIBILITY.md` for current verification status across platforms and DAW hosts.
