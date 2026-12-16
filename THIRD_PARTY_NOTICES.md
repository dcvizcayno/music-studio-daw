# Third-party notices

Music Studio is Copyright (C) 2026 Daniel Vizcayno and is licensed under the GNU Affero General Public
License, version 3 only (AGPL-3.0-only). The full text is in `LICENSE` (`LICENSE.txt` next to the app).

**Source code.** The complete source code of every build, including the build scripts, is at
<https://github.com/dcvizcayno/music-studio-daw>. Each build reports its commit with `--version` and in
Help > About; check out that commit to get the exact source of the build you have.

The parts below are made by others and keep their own licences. All of them allow use in an AGPLv3
program. Licence texts that the licences require to travel with the app are in the `Licences` folder next
to it (inside the app bundle on macOS).

## Compiled into the app

| Component | Version | Copyright | Licence | Licence text |
| --- | --- | --- | --- | --- |
| JUCE framework modules | 8.0.15 | Raw Material Software Limited | AGPLv3 (used under AGPLv3, not the JUCE 8 EULA) | `JUCE-LICENSE.md` |
| Libraries bundled inside JUCE: FLAC, Ogg Vorbis, GLEW, jpeglib, CHOC, QuickJS, LV2 / lilv, pslextensions, pnglib, zlib, HarfBuzz, SheenBidi | as shipped with JUCE 8.0.15 | their authors, listed in `JUCE-LICENSE.md` | BSD, MIT, ISC, IJG, zlib, Apache 2.0, public domain (per library, in `JUCE-LICENSE.md`) | `JUCE-LICENSE.md` and the JUCE source tree |
| VST3 SDK (bundled with JUCE, used for VST3 hosting) | 3.8.x, as shipped with JUCE 8.0.15 | Steinberg Media Technologies GmbH | MIT (from VST3 SDK 3.8) | `VST3-SDK-LICENSE.txt` |
| CLAP headers | 1.2.11 | Alexandre Bique | MIT | `CLAP-LICENSE.txt` |
| ASIO SDK headers (Windows builds only, for ASIO driver support) | 2.3.4 (2025-10-15) | Steinberg Media Technologies GmbH | Used under GPLv3 (the SDK is GPLv3 or Steinberg's proprietary licence); GPLv3 code may be combined with AGPLv3 code (section 13 of both licences). ASIO is a trademark of Steinberg Media Technologies GmbH. | `ASIO-SDK-LICENSE.txt` (Windows builds) |
| TinySoundFont | 0.9 (a3621a1) | Bernhard Schelling; based on SFZero by Steve Folta | MIT | in `third_party/tinysoundfont/tsf.h` |
| Inter typeface | 4.1 | The Inter Project Authors | SIL Open Font License 1.1 | `Inter-OFL.txt` |
| JetBrains Mono typeface | 2.304 | The JetBrains Mono Project Authors | SIL Open Font License 1.1 | `JetBrainsMono-OFL.txt` |
| Instrument Serif typeface | 2022 release | The Instrument Serif Project Authors | SIL Open Font License 1.1 | `InstrumentSerif-OFL.txt` |
| Bravura music font | upstream master (37b1943) | Steinberg Media Technologies GmbH | SIL Open Font License 1.1 | `Bravura-OFL.txt` |
| Tabler Icons (outline SVG geometry subset) | 3.29.0 | Paweł Kuna & Tabler contributors (<https://github.com/tabler/tabler-icons>) | MIT | Embedded outline SVG path data in `src/app/ui/TablerIcons.cpp` under the MIT License |

## Shipped next to the app

| Component | Version | Copyright | Licence | Licence text |
| --- | --- | --- | --- | --- |
| GeneralUser GS SoundFont | 2.0.3 (684543d) | S. Christian Collins | GeneralUser GS License v2.0: free use in software and in music, private or commercial | `Sounds/GeneralUser-GS-LICENSE.txt` |
| AppImage type 2 runtime (Linux AppImage only) | continuous | AppImage project contributors | MIT | <https://github.com/AppImage/type2-runtime> |
| Inno Setup setup and uninstall stubs (Windows setup only) | 6 | Jordan Russell and Martijn Laan | Inno Setup License | <https://jrsoftware.org/files/is/license.txt> |

## Used by the app, not shipped with it

| Component | Licence | How it is used |
| --- | --- | --- |
| libcurl (Linux) | curl licence (MIT style) | System library loaded at run time for the opt-in co-producer |
| FFmpeg (ffmpeg, ffprobe) | LGPL or GPL, depending on the build | Separate programs the user installs; run as separate processes for video |
| LAME | LGPL | Separate program the user installs; run as a separate process for MP3 export |
| Plugins (VST3, CLAP, LV2, AU) | their own | Loaded by the user; not part of Music Studio |

## Build and test only

| Component | Version | Licence |
| --- | --- | --- |
| Catch2 | 3.8.1 | Boost Software License 1.0 |
| appimagetool | continuous | MIT |

The dependency register in `docs/DECISIONS.md` is the maintained record; update both when a dependency
changes.
