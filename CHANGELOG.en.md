# Changelog

[日本語](CHANGELOG.md)

Changes appear newest first. See the [README](README.en.md) for installation and upgrades.

## 1.0.1

- Moved macOS ARM64 builds and tests to macOS 26 while keeping the deployment target at 15.0.
- Adjusted the mix in the built-in [Yamaha cores](docs/yamaha.en.md). SSG amplitude is now 25% of its 1.0.0 level on YM2203 and 50% on YM2608. FM, ADPCM, rhythm, YM2610/B and external core levels are unchanged.
- **Upgrade note** PCM output changes for songs using these SSG buses. VGM volume settings still apply. If your application already attenuates these buses, review that adjustment to avoid reducing the level twice.
- Clarified Player and Plugin ABI 1.0 compatibility and improved third-party credits. Removed notices for test-only dependencies absent from the distribution. No API or ABI changes.

## 1.0.0

- Initial version with VGM/VGZ playback and stereo PCM rendering, shared and static libraries, Player C API 1.0, a C++20 wrapper and Plugin SDK 1.0.
- Supports 41 chip IDs through VGM 1.71 and seven more from the 1.72 family. See [chip-specific limitations](docs/open-issues.en.md).
- Includes command-line tools for playback, WAV output and YM2608 rhythm ROM conversion.
- Built-in MIT presets cover YM2413 melodies and percussion and VRC7 melodies. You can [supply external instruments](docs/player-guide.en.md).
- C++ `Player::probe` and CLI info / play / render default to compatibility mode. Use `VGM_PLAYER_STRICT` or `--strict` for strict parsing. The C API requires an explicit mode.
- Playback continues with warnings when some chips are skipped. If all requested chips are excluded, Player open returns VGM_UNSUPPORTED and play / render exit with code 3.
