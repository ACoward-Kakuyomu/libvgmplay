# libvgmplay

[日本語](README.md)

[Changelog](CHANGELOG.en.md)

libvgmplay is a cross-platform C++20 library for chiptune playback and stereo PCM rendering. The same Player API handles register logs such as VGM and S98, CPU-based formats such as NSF and PSF1, and compiled scores in MDX, FMP and ZMD formats.

Your application uses the C API or C++20 wrapper to retrieve PCM and handles audio device output. The library supports shared and static linking. You can switch chip emulation backends and add your own with the [Plugin SDK](docs/plugin-sdk.en.md).

## Features

- Seek, loop, fade, and render to WAV.
- Read song metadata, select songs in multi-song files, and use M3U and M3U8 playlists.
- Capture per-chip PCM, adjust gain, mute or solo tracks, and monitor register events.
- Inspect voice activity, reference pitch, and output peaks, and mute individual voices.
- Identify PCM samples, estimate pitch, and reuse analysis results saved by your application.

Available controls and measurements depend on the format, chip backend, and voice type. See the [Player API support tables](docs/player-api.en.md).

## Supported formats

| Format | Typical systems | Support in the standard build |
|---|---|---|
| VGM / VGZ | Consoles, arcade systems, and PCs | VGM 1.00–1.71, selected 1.72 extensions, and gzip-compressed VGM |
| S98 | Japanese retro PCs and others | Uncompressed V3 and a subset of uncompressed V1 |
| FMP | PC-98 | FMC formats 1–3, YM2608 and PVI2, with limited PVI1 support in compatibility mode. Named PVI2 banks support PPZ8 and extended PDZF. |
| Z-MUSIC (ZMD) | X68000 | Ver.2 and a subset of Ver.3. YM2151 and single-channel ADPCM with ZPD banks. |
| MDX | X68000 | YM2151 and PDX banks with one ADPCM voice or up to eight via PCM8 |
| KSS | MSX | PSG, SCC, SCC+, and FMPAC (YM2413) |
| HES | PC Engine / TurboGrafx-16 | Built-in PSG |
| NSF | Famicom / NES | NSF v1 with the internal APU and six expansions |
| SPC | Super Famicom / SNES | Standalone SPC v0.30 |
| PSF1 / MiniPSF | PlayStation | Limited BIOS services. Supply MiniPSF dependencies explicitly. |

NSF supports any combination of VRC6, VRC7, FDS, MMC5, N163, and Sunsoft 5B. For VGM, the standard build includes 51 backends covering 41 chip IDs through 1.71 and seven more from the 1.72 family. See the [core matrix](docs/core-matrix.csv) and [known limitations](docs/open-issues.en.md).

## Quick start

Download the archive for your OS and CPU from [GitHub Releases](https://github.com/ACoward-Kakuyomu/libvgmplay/releases) and extract it. With a prebuilt package, you can skip building the library. [Play your first sound](docs/quickstart.en.md) walks you through playback and WAV export without a music file.

### Integrate the library

Include `<vgm/player.h>` in C11 or `<vgm/player.hpp>` in C++20. Set `libvgmplay_DIR` to the extracted `runtime/lib/cmake/libvgmplay` directory when configuring CMake. Add these lines after defining your application target.

```cmake
find_package(libvgmplay CONFIG REQUIRED)
target_link_libraries(my_player PRIVATE libvgmplay::shared)
```

Replace `my_player` with your target name. For static linking, use `libvgmplay::static` and a C++ linker. Check that `runtime/VERSION.txt` reads `1.3.0-rc.2`.

### Try the CLI

`vgmplay` and `vgmplay-static` are reference applications built with the library. Run these examples from the parent directory of `runtime`, substituting your own files.

```sh
./runtime/bin/vgmplay info music.vgz
./runtime/bin/vgmplay play music.s98
./runtime/bin/vgmplay play music.nsf --song 2
./runtime/bin/vgmplay play playlist.m3u --song 1
./runtime/bin/vgmplay render music.spc -o output.wav
```

The examples select the second NSF song and the first playlist entry. The CLI counts from 1 for `--song`.

The CLI and C++ wrapper default to compatibility mode. Check warnings for corrections and skipped chips. Playback cannot start if all requested chips are skipped. For strict processing, pass `--strict` to `info`, `play`, or `render`, or pass `VGM_PLAYER_STRICT` to C++ `Player::probe`. The C API requires an explicit mode.

### External data

- YM2413 and VRC7 use original MIT-licensed instruments by default. You can [supply your own instruments](docs/player-guide.en.md).
- Supply your own YM2608 rhythm ROM or YMF278B wave ROM when needed. For a YMF278B song without an embedded wave ROM, pass a 2 MiB image with `--opl4-rom wave.rom`. See [Yamaha memory](docs/yamaha.en.md).
- Your application loads and registers ZPD banks for ZMD, PVI banks for FMP, PDX banks for MDX and dependencies for MiniPSF. In the CLI, use `--resource name file`. See the [Player API](docs/player-api.en.md) for dependency resolution.

## Documentation

- [Integrate Player](docs/player-api.en.md) · [API reference](docs/player-reference.en.md) · [WAV, seeking, and monitoring examples](docs/player-guide.en.md)
- [Plugin SDK](docs/plugin-sdk.en.md) · [VGM format and timing](docs/format.en.md) · [Design and regeneration](docs/design.en.md)
- [CLI and playback options](docs/render.en.md) · [Deployment and redistribution](docs/distribution.en.md)

## Build from source

Use CMake 3.24 or later, Ninja and C11/C++20 compilers. On Windows use x64 Developer PowerShell. Run these commands offline from the source root.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
cmake --install build --prefix runtime
./runtime/bin/vgmplay cores --json
```

To disable CLI audio device output, add `-DVGM_ENABLE_AUDIO=OFF` when configuring CMake.

## Test

Only tests require [GoogleTest v1.17.0](https://github.com/google/googletest/tree/52eb8108c5bdec04579160ae17225d66034bd723). Supply commit `52eb8108c5bdec04579160ae17225d66034bd723` separately. Place its root CMake file at `third_party/googletest/CMakeLists.txt`. CMake checks the inputs locally without downloading them.

```sh
cmake -S . -B build/tests-on -G Ninja -DCMAKE_BUILD_TYPE=Release -DVGM_BUILD_TESTS=ON
cmake --build build/tests-on --parallel 4
ctest --test-dir build/tests-on --output-on-failure --no-tests=error
```

## Versions and upgrades

Player supports ABI versions 1.0 through 1.7. Plugin uses ABI 1.0. When upgrading from a development build, rebuild with matching headers and binaries.

Check `--version` on both CLIs against the installed VERSION.txt. Extract updates to a fresh location and verify them before switching. CMake version searches accept stable releases at or above the requested version within the same major. The Plugin SDK package version, ABI versions, SOVERSION and core versions are independent of the product version.

## Supported platforms

| Target minimum | CI runner | Build and runtime |
|---|---|---|
| Windows 10 22H2 x64 | windows-2025 | MSVC x64, matching Visual C++ runtime, WASAPI |
| Ubuntu 24.04 x64 | ubuntu-24.04 | GCC, glibc, libstdc++, ALSA |
| macOS 15 ARM64 | macos-26 | Apple Clang, libc++, CoreAudio |

To target the same minimum version when rebuilding on macOS, add `-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0` to the initial CMake configuration. CI builds and tests on macOS 26 and checks that the packaged binaries target macOS 15.0. Tests on macOS 26 and Windows Server cannot establish runtime compatibility with macOS 15 and Windows 10 respectively. CLI playback needs a device. Packages use Ninja Release, `VGM_DISTRIBUTION=ON`, all standard cores and device output. See `VERSION.txt` for the product version and `sbom.cdx.json` for configuration and dependencies.

To verify the full set, place all four archives and `SHA256SUMS` from the same release in one directory. Use `sha256sum -c SHA256SUMS` on Linux or `shasum -a 256 -c SHA256SUMS` on macOS. On Windows, compare `Get-FileHash -Algorithm SHA256 <filename>` with the corresponding entry.

Version 1.3.0-rc.2 has no distribution signature or notarization. Your OS may warn you or restrict execution. Checksums from the same source cannot establish the publisher’s identity.

## License

The project's original code and instruments use the [MIT license](LICENSE). Third-party code and data retain their own terms. See the [third-party notices](THIRD_PARTY_NOTICES.md) and [pinned components](third_party/manifest.toml).

## Support and contributions

Open an issue with the version, OS, settings, reproduction steps, diagnostics and expected outcome. Only attach music and ROMs you have permission to share. Discuss changes in an issue before opening a PR. Identify sources and licenses and confirm you can contribute original work under MIT. We retain attribution and applicable terms.
