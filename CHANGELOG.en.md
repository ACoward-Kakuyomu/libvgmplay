# Changelog

[日本語](CHANGELOG.md)

Changes appear newest first. See the [README](README.en.md) for installation and upgrades.

## 1.3.0-rc.2

Changes since 1.3.0-rc.1. Player ABI advances to 1.7. Plugin ABI remains at 1.0.

- **Device IDs.** Player 1.7 assigns 0x100–0x103 to S-DSP, SPU, PCM8 and PPZ8 respectively. Applications requesting 1.6 retain 0xF0–0xF3. Review [saved ID migration](docs/player-api.en.md) before rebuilding.

- **FMP** now supports eight PPZ8 voices and extended PDZF with named PVI2 banks. YM2608 and PPZ8 can use separate banks. Compatibility mode accepts some PVI1 files. Fixes cover sample selection, SSG mixer settings and FM retriggering. See [supported features and limits](docs/open-issues.en.md).
- **Playback duration** now comes from the MDX, FMP or ZMD score when measurable. Every looping part completes at least two passes. To retain the previous 180-second limit, [set the duration explicitly](docs/render.en.md).
- **MDX** adds multiple PCM8 banks, 16-bit PCM, declarations at the start of part P and additional LFO commands. The player also handles more compressed and shortened PDX endings and empty sample slots.
- **Volume** in compatibility mode now uses a system-dependent SSG gain for YM2203 and YM2608. VGM and S98 use 25% of the main gain for PC-98 or unknown systems and 50% for other systems including PC-88. FMP uses 25%. See [gain rules](docs/yamaha.en.md).
- **CLI** fixes cover Unicode paths and resource names, fractional time limits and repeated WAV format options.
- **Integration** adds the VGM_PLAYER_PPZ8 track identifier and the VGM_TIME_MEASURED duration source. Check how your application handles these values and use [matching headers and libraries](docs/player-api.en.md).

## 1.3.0-rc.1

This release candidate includes the following changes since 1.2.0. Player ABI 1.6 and Plugin ABI 1.0 are unchanged.

- **MDX** now supports X68000 YM2151 playback, single-channel ADPCM and up to eight PCM8 voices. External PDX banks can contain long samples or use LZX 0.42 compression. Per-voice peaks and mute, volume commands and score fades are supported. [Adjust the master gain](docs/render.en.md) if the mix exceeds full scale.
- **FMP and Z-MUSIC** support PC-98 FMC formats 1–3 with PVI2 and a subset of X68000 ZMD Ver.2 and Ver.3 with internal FM and single-channel ADPCM. Testing of FMC 1 and 3 and ZMD Ver.3 used synthetic inputs only. PMD playback is excluded. See [supported features and limitations](docs/open-issues.en.md).
- **PSF1 and MiniPSF** process CPU idle loops faster and reuse saved playback states for seeking. Unrendered sections still require execution. Snapshots use up to 64 MiB of additional memory within the existing budget.
- **S98** compatibility mode corrects temporary volume spikes during YM2608 instrument changes.
- **Integration** adds identifiers for the new formats and the PCM8 track. The 1.2.0 library uses the same ABI but cannot play these formats. Update both headers and libraries as described in the [Player API guide](docs/player-api.en.md).

## 1.2.0

Highlights since 1.1.0. See the [Player API guide](docs/player-api.en.md) for format limitations and migration details.

- **Playback and song selection** — Added S98, KSS, HES, NSF v1, SPC, PSF1 and MiniPSF playback and M3U/M3U8 playlists. NSF supports six expansion chips. PSF1 BIOS support is partial. Register MiniPSF dependencies explicitly.
- **Voice controls** — Added per-voice monitoring and muting for NSF, SPC and PSF1, muting for PSG, SCC/SCC+ and HuC6280, and peak readings for NES APU and FDS in VGM. Shared effects may remain audible after muting.
- **Compatibility** — Player ABI 1.6 supports earlier tables. Plugin ABI remains at 1.0. Use the bundled library with the new C++ headers. The CLI accepts custom 120-byte tables via `--opll-melody` and `--vrc7-melody`. It rejects known wrong-chip tables but cannot detect general corruption. The API retains fixed CRC checks in reference mode.
- **Fixes since the second candidate** — Fixed simultaneous VBlank and timer 2 interrupts in PSF1 (including guest acknowledgement of both sources), stale sample information on SPC retriggers, playlist range checks and diagnostics. The seek instruction budget now accounts for CPU clock speed. Seeking in CPU-driven formats still replays from the start to targets up to 600 seconds and can take time.

## 1.2.0-rc.2

Changes since the first candidate. Player ABI 1.6 and Plugin ABI 1.0 are unchanged.

- **Voice monitoring and control** – Inspect activity, read dry stereo peaks and mute individual voices on SPC (8 voices) and PSF1 or MiniPSF (24 voices). Shared effect tails may remain audible. Stable BRR and ADPCM samples can be used for [PCM pitch analysis](docs/player-api.en.md). Some sounds have no reliable pitch estimate.
- **PSF1** – Compatibility mode now handles a specific null call during interrupt dispatch. Strict mode reports its origin. Fixed simultaneous VBlank, DMA4 and timer 2 interrupts and isolated timer 2 requests with notifications disabled. Corrected SPU addressing in eight-byte units, noise phase and signed ADSR volume handling.
- **HES and SPC** – Corrected indirect zero-page wrapping in HES, BRR decoding and SPC tag parsing. More tracks with missing duration can use xid6 loop timing. Some files may sound different or play for a different length of time.
- **Input and reporting** – Improved peak reporting near the end of KSS playback, playlist and other input checks, CLI information and C++ Song API errors. Updated the [README](README.en.md) and distribution guide.

## 1.2.0-rc.1

This candidate adds six formats alongside VGM and VGZ. See the [Player API](docs/player-api.en.md) for supported subsets and limits.

- **Formats** — Play uncompressed S98 V3 and a subset of V1, MSX KSS, HES with the built-in PSG, NSF v1, standalone SPC v0.30, and PSF1 including MiniPSF. PSF1 emulates a limited set of BIOS services. Register MiniPSF dependencies explicitly.
- **Song selection** — Query song metadata and use M3U and M3U8 playlists. Playlist positions are independent of song numbers in the original file.
- **Audio** — Combine VRC6, VRC7, FDS, MMC5, N163 and Sunsoft 5B in NSF. Monitor and control NSF voices, mute individual PSG, SCC/SCC+ and HuC6280 voices, and read per-voice peaks for NES APU and FDS in VGM. Triangle peak normalization has been corrected.
- **Upgrading** — Player ABI 1.5 adds S98. Version 1.6 adds CPU-driven formats and song selection. Earlier tables and Plugin ABI 1.0 remain available. Use the new C++ headers with the matching library.
- **External presets** — The CLI accepts custom 120-byte melody banks with `--opll-melody` and `--vrc7-melody`. It rejects known banks for the opposite chip but cannot detect arbitrary corruption. The old custom aliases remain available. The API still checks the fixed CRC in reference mode.

## 1.1.0

This release adds per-voice pitch and peak monitoring and support for external YMF278B wave ROMs. The following changes apply when upgrading from 1.0.1.

- **Check your mix.** In default compatibility mode, the built-in YM2203 and YM2608 cores set SSG gain to 50% of main gain when both are nonzero. An explicit SSG mute is preserved. Zero main gain retains the previous attenuation. `--strict` applies the file multipliers without built-in attenuation. If your app also adjusts levels, check the [gain rules](docs/yamaha.en.md) and per-chip levels in `vgmplay info`.
- **Updating applications.** Player ABI 1.4 also accepts requests for 1.0 through 1.3. The new C++ headers require 1.4, so update the library with them. CMake supports `find_package(libvgmplay 1.1.0 CONFIG REQUIRED)`. Plugin ABI remains at 1.0 with optional PCM Voice and Voice Peak extensions. See the [API reference](docs/player-reference.en.md).
- [Voice](docs/player-api.en.md) state coverage grows from 4 to 25 built-in cores. Convert reference frequencies to note names, MIDI numbers and cents. Per-voice mute remains available on four cores. [Voice Peak](docs/player-api.en.md#voice-peak) reports peaks by voice and output bus on 49 of 51 cores. It is off by default and excludes NES, PWM and some mixed signal paths.
- Identify samples and reuse saved pitch estimates across songs for single-pitch material on the C140 family and MultiPCM. RF5C68 and RF5C164 support position, speed and range copies. See the [examples](docs/player-guide.en.md).
- For YMF278B songs without embedded wave ROM, supply your own 2 MiB image with `--opl4-rom` and optionally verify it with `--opl4-crc32`. No ROM is bundled. See the [CLI guide](docs/render.en.md).
- Compatibility mode fixes noise in some OKIM6258 DAC streams and accepts certain overlapping second clock and volume tables with a warning. Fixes also cover X1-010, YMZ280B, ADPCM-B uploads on YM2608 and Y8950, and DAC stream loops after repositioning. See [format and limitations](docs/format.en.md).
- Since RC.3, the CLI returns exit code 4 when it cannot measure an external instrument or ROM file. Documentation clarifies external ROM requirements and peak operations.

## 1.1.0-rc.3

This third release candidate for 1.1.0 includes the following changes since RC.2.

- For YMF278B songs without embedded wave ROM, supply your own 2 MiB image with `--opl4-rom` and optionally verify it with `--opl4-crc32`. Embedded and external ROMs cannot be combined. No ROM is bundled. See [usage requirements](docs/yamaha.en.md).
- Player ABI 1.4 adds `open_with_opl4_rom` and a C++ `open` overload. The library still accepts requests for 1.0 through 1.3. The new C++ headers require 1.4, so update the library with them. Plugin ABI remains at 1.0. See the [Player reference](docs/player-reference.en.md).
- Fixed noise during playback of some OKIM6258 DAC streams in compatibility mode. Strict mode retains its previous decoding timing.
- Fixed observation state restoration after seeking and validation of Voice, PCM and Peak results. Improved diagnostics for invalid clocks and missing end commands, parallel builds of Windows examples and SDK documentation in both languages.

## 1.1.0-rc.2

This second release candidate for 1.1.0 includes the following changes since RC.1.

- [Voice Peak](docs/player-api.en.md#voice-peak) reports peak amplitude by voice and output bus on 49 of 51 built-in cores. Monitoring is off by default and independent of the LEVEL setting. NES, PWM and some mixed signal paths are excluded.
- Player ABI 1.3 also accepts requests for 1.0 through 1.2. Update headers and libraries together to use the new features. Plugin ABI stays at 1.0 with an optional peak extension. See the [examples](docs/player-guide.en.md).
- Fixed invalid voice handling on X1-010, start and end handling on YMZ280B, ADPCM-B register uploads on YM2608 and Y8950, and DAC stream loops after repositioning. Affected tracks may sound different.
- Improved PCM monitoring reset on seek, input and voice ID validation, and CLI error handling.

## 1.1.0-rc.1

This is a release candidate for 1.1.0. Please check existing applications, audio balance and note displays.

- **Mix change** – In default compatibility mode, built-in YM2203 and YM2608 now set SSG gain to 50% of the main gain when both are nonzero. Explicit SSG mutes are preserved. A zero main gain keeps the previous attenuation. With `--strict`, file gains apply without built-in attenuation. Review any additional compensation in your app. [Gain details](docs/yamaha.en.md)
- Compatibility mode now warns and accepts a validated volume table sharing its extra-header offset with the second clock table when no second chip is declared. Both text and JSON output from `vgmplay info` include per-chip gain details.
- The [Player API](docs/player-api.en.md) now reports voice state for 25 built-in cores, up from four. Four still support per-voice mute. Convert reference frequencies to note names, MIDI numbers and cents.
- Identify C140-family and MultiPCM samples, estimate representative pitch for single notes on request and reuse results across songs. RF5C68/164 support position, speed and range copies. [Limitations](docs/open-issues.en.md)
- **Upgrading** – Player ABI 1.2 also accepts 1.0 and 1.1 requests. Pair new C++ headers with matching libraries. Plugin ABI remains at 1.0 with an optional PCM Voice extension. For this RC, omit the version in CMake package searches and select the installation with `libvgmplay_DIR`.

## 1.0.1

- Moved macOS ARM64 builds and tests to macOS 26 while keeping the deployment target at 15.0.
- Adjusted the mix in the built-in [Yamaha cores](docs/yamaha.en.md). SSG amplitude is now 25% of its 1.0.0 level on YM2203 and 50% on YM2608. FM, ADPCM, rhythm, YM2610/B and external core levels are unchanged.
- **Upgrade note** – PCM output changes for songs using these SSG buses. VGM volume settings still apply. If your application already attenuates these buses, review that adjustment to avoid reducing the level twice.
- Clarified Player and Plugin ABI 1.0 compatibility and improved third-party credits. Removed notices for test-only dependencies absent from the distribution. No API or ABI changes.

## 1.0.0

- Initial version with VGM/VGZ playback and stereo PCM rendering, shared and static libraries, Player C API 1.0, a C++20 wrapper and Plugin SDK 1.0.
- Supports 41 chip IDs through VGM 1.71 and seven more from the 1.72 family. See [chip-specific limitations](docs/open-issues.en.md).
- Includes command-line tools for playback, WAV output and YM2608 rhythm ROM conversion.
- Built-in MIT presets cover YM2413 melodies and percussion and VRC7 melodies. You can [supply external instruments](docs/player-guide.en.md).
- C++ `Player::probe` and CLI info / play / render default to compatibility mode. Use `VGM_PLAYER_STRICT` or `--strict` for strict parsing. The C API requires an explicit mode.
- Playback continues with warnings when some chips are skipped. If all requested chips are excluded, Player open returns VGM_UNSUPPORTED and play / render exit with code 3.
