# Changelog

[日本語](CHANGELOG.md)

Changes appear newest first. See the [README](README.en.md) for installation and upgrades.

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
