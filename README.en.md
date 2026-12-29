# libvgmplay

[日本語](README.md)

[Changelog](CHANGELOG.en.md)

libvgmplay converts VGM, VGZ, [PSF1 and MiniPSF (limited BIOS services)](docs/player-api.en.md), [standalone SPC v0.30](docs/player-api.en.md), [KSS (MSX PSG, SCC, SCC+, FMPAC)](docs/player-api.en.md), [NSF v1 (internal APU with any combination of VRC6, VRC7, FDS, MMC5, N163 and 5B)](docs/player-api.en.md), [HES (built-in PSG)](docs/player-api.en.md) and [uncompressed S98 files (V3 and a subset of V1)](docs/player-api.en.md) to stereo PCM. The C++20 engine exposes a Player C API and a C++20 wrapper for both shared and static linking. Your application handles audio devices. Use `vgmplay` and `vgmplay-static` to play and inspect files.

Using a prebuilt package? Skip the source build instructions and start with the [quickstart](docs/quickstart.en.md) or [Player API](docs/player-api.en.md).

Player supports ABI 1.6, 1.5, 1.4, 1.3, 1.2, 1.1 and 1.0. Plugin uses ABI 1.0. When upgrading from a development build, rebuild with matching headers and binaries. The library registers 41 chip IDs through VGM 1.71 and seven additions from the 1.72 family. See the [core matrix](docs/core-matrix.csv) and [limitations](docs/open-issues.en.md).

For a YMF278B song without embedded wave ROM, supply your own 2 MiB image with `vgmplay play song.vgz --opl4-rom wave.rom`. See [Yamaha memory](docs/yamaha.en.md).

Compatibility mode is the default. Check warnings for corrections and skipped chips. For strict processing pass `--strict` to info / play / render or `VGM_PLAYER_STRICT` to C++ `Player::probe`. Playback cannot start if all requested chips are skipped.

## Build

For this candidate, use `find_package(libvgmplay CONFIG REQUIRED)` and point `libvgmplay_DIR` to `lib/cmake/libvgmplay` under the extracted prefix. Versioned searches exclude release candidates. Check that `VERSION.txt` in the prefix reads `1.2.0-rc.1`.

Use CMake 3.24 or later, Ninja and C11/C++20 compilers. On Windows use x64 Developer PowerShell. Run these commands offline from the source root.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
cmake --install build --prefix runtime
./runtime/bin/vgmplay cores --json
```

Try the [quick start](docs/quickstart.en.md) without a music file. Run its commands from the parent of `runtime`. Pass `-DVGM_ENABLE_AUDIO=OFF` if you do not need device output.

- [Integrate Player](docs/player-api.en.md) · [API reference](docs/player-reference.en.md) · [WAV, seeking, monitoring and external instruments](docs/player-guide.en.md)
- [Plugin SDK](docs/plugin-sdk.en.md) · [Format and timing](docs/format.en.md) · [Yamaha chips](docs/yamaha.en.md) · [Design and regeneration](docs/design.en.md)
- [Deployment and redistribution](docs/distribution.en.md) · [MIT license for original code](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md) · [Pinned components](third_party/manifest.toml)

## Test

Only tests require [GoogleTest v1.17.0](https://github.com/google/googletest/tree/52eb8108c5bdec04579160ae17225d66034bd723). Supply commit `52eb8108c5bdec04579160ae17225d66034bd723` separately. Place its root CMake file at `third_party/googletest/CMakeLists.txt`. CMake checks the inputs locally without downloading them.

```sh
cmake -S . -B build/tests-on -G Ninja -DCMAKE_BUILD_TYPE=Release -DVGM_BUILD_TESTS=ON
cmake --build build/tests-on --parallel 4
ctest --test-dir build/tests-on --output-on-failure --no-tests=error
```

## Versions and upgrades

Check `--version` on both CLIs against the installed VERSION.txt. Extract updates to a fresh location and verify them before switching. CMake version searches accept stable releases at or above the requested version within the same major. The Plugin SDK package version, ABI versions, SOVERSION and core versions are independent of the product version.

## Supported platforms

| Target minimum | CI runner | Build and runtime |
|---|---|---|
| Windows 10 22H2 x64 | windows-2025 | MSVC x64, matching Visual C++ runtime, WASAPI |
| Ubuntu 24.04 x64 | ubuntu-24.04 | GCC, glibc, libstdc++, ALSA |
| macOS 15 ARM64 | macos-26 | Apple Clang, libc++, CoreAudio |

To target the same minimum version when rebuilding on macOS, add `-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0` to the initial CMake configuration. CI builds and tests on macOS 26 and checks that the packaged binaries target macOS 15.0. Tests on macOS 26 and Windows Server cannot establish runtime compatibility with macOS 15 and Windows 10 respectively. CLI playback needs a device. Packages use Ninja Release, `VGM_DISTRIBUTION=ON`, all standard cores and device output. See `VERSION.txt` for the product version and `sbom.cdx.json` for configuration and dependencies.

Pushes to main and manual CI runs retain the source ZIP, Windows ZIP, Linux and macOS tar.gz archives and SHA256SUMS for 14 days. Put all five files together. Check the archives with `sha256sum -c SHA256SUMS` on Linux, `shasum -a 256 -c SHA256SUMS` on macOS or `Get-FileHash -Algorithm SHA256` on Windows.

Version 1.2.0-rc.1 has no distribution signature or notarization. Your OS may warn you or restrict execution. Checksums from the same source cannot establish the publisher’s identity.

Pushing a tag matching the product version creates a GitHub Release using verified artifacts from that commit. The candidate tag is `v1.2.0-rc.1`. Missing run history or expired artifacts trigger a rebuild. Missing or duplicate artifacts within the retention period and mixed run attempts block publication. Rerun all jobs on the same commit to obtain a complete set. Existing releases are never overwritten.

## Support and contributions

Open an issue with the version, OS, settings, reproduction steps, diagnostics and expected outcome. Only attach music and ROMs you have permission to share. Discuss changes in an issue before opening a PR. Identify sources and licenses and confirm you can contribute original work under MIT. We retain attribution and applicable terms.
