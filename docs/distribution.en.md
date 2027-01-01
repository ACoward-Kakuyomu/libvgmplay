# Deployment and redistribution

[日本語](distribution.md)

For applications using [Player 1.7](player-reference.en.md). The package includes original MIT presets and excludes external reference melodies. Version 1.3.0-rc.2 has no distribution signature or notarization.

## Runtime layout

| Target | Files and checks |
|---|---|
| Windows x64 | Place `bin/vgmplay.dll` beside the app. Use the import library `lib/vgmplay.lib` at build time. Supply the matching MSVC runtime and check with `dumpbin /dependents`. |
| Linux x64 | The CLI in `bin` finds `libvgmplay.so.1` under `$ORIGIN/../lib`. Match the install RPATH to your layout. Inspect NEEDED and RUNPATH or RPATH with `readelf -d`. |
| macOS ARM64 | Built on macOS 26 with a deployment target of 15.0. The CLI finds `libvgmplay.1.dylib` under `@loader_path/../lib`. Inspect dependencies and LC_RPATH with `otool -L` and `otool -l`. |
| Static | `libvgmplay::static` transitively links vgmplay_static, vgm_engine, vgm_format, vgm_samplerate and vgm_zlib. You can omit the Player shared library. Retain OS and C++ runtimes and license notices. |

For development keep `include/vgm`, `lib/cmake/libvgmplay`, the associated library files and the Windows DLL under one prefix. On Unix keep both the unversioned linker names (libvgmplay.so or libvgmplay.dylib) and their targets. Choose one linkage per application. Avoid mixing static dependencies such as zlib with other versions in your app.

## Licensing scope

[MIT](../LICENSE) covers original work. Project policy for both bundled Shared and integrated Static builds is to retain [third-party notices](../THIRD_PARTY_NOTICES.md), full applicable terms and copyright notices. Specific filenames and paths are project conventions.

| Component | Checks |
|---|---|
| MIT and two- or three-clause BSD | Include MIT copyright and permission notices, and BSD copyright, conditions and disclaimer. Observe BSD-3-Clause restrictions on endorsement and promotion. |
| Zlib | Represent origin accurately, mark altered sources and retain the original notice in source distributions. |
| tetorica-nes | Check full Apache-2.0 terms and attribution for JSNES, change notices on modified files and MIT notices for FDS. The generated nes_core.cpp also describes changes at the top. Includes NSF adaptation in nsf_apu.cpp and NsfApu.cmake. |
| ICU 79.1 (Unicode-3.0) | Keep the copyright and permission notices for the conversion data in both Shared and Static distributions. Do not use copyright holders’ names for promotion without prior written authorization. |
| CLI and converter | Both players use miniaudio (MIT-0). vgm-rhythm-rom uses ace88 (MIT and BSD-3-Clause). Player itself links neither. |

### GPL-2.0-only applications

The [Apache Software Foundation](https://www.apache.org/licenses/GPL-compatibility.html) describes Apache-2.0 as incompatible with GPLv2. Consider excluding NES APU and FDS before distributing a combined work under GPL-2.0-only. Dynamic linking alone may not resolve this. Review remaining code, assets and distribution arrangements separately. Disabling NES does not guarantee GPL compatibility.

### Build without NES

Disabling the NES core also disables NSF execution. NSF metadata remains readable.

Run from the source root.

```sh
cmake -S . -B build/no-nes -G Ninja -DCMAKE_BUILD_TYPE=Release -DVGM_CORE_NES=OFF
cmake --build build/no-nes --parallel 4
cmake --install build/no-nes --prefix stage-no-nes
./stage-no-nes/bin/vgmplay cores --json
./stage-no-nes/bin/vgmplay-static cores --json
```

Install to an empty prefix, keeping the standard installation separate. Both linkage options lose the two NES APU and FDS registrations, leaving 47 IDs, 50 cores and 59 registrations. The parser still recognizes ID 0x14. With built-in cores alone, strict mode rejects songs that require NES. The default compatibility mode skips NES with a warning if another chip can play. If all requested chips are skipped, including when NES is the only chip, Player open returns VGM_UNSUPPORTED and the CLI play and render commands exit with code 3.

The sources and terms for NES remain in the source package. Verify the actual linked components before distribution.

## Assets and notices

1. Keep the four banks (YM2413 melody, rhythm and combined, plus VRC7 melody) with their MIT LICENSE under `share/libvgmplay/instruments/original`. Built-in playback requires no file access. Retain the license when sharing patches separately. See [overrides](player-guide.en.md).
2. Reference melodies and rhythm patches are excluded. Check terms for user-supplied assets.
3. The package excludes YM2608 rhythm.rom, input WAVs, user music and ROMs. Conversion does not change the terms. Check provenance, licensing and trust for each external plugin.
4. Cross-check [LICENSE](../LICENSE), [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md), [the manifest](../third_party/manifest.toml) and individual licenses, attribution and change notices, including static builds. Keep miniaudio notices with the CLIs and ace88 notices with the converter. The headless Player contains no device implementation.

[Known limitations](open-issues.en.md)

### Upstream ace88 notices

The [original notices](../third_party/ace88/THIRD_PARTY_NOTICES.md) cover the full emulator. The converter does not use Z80, so the referenced `third_party/ace88/third_party/chips/LICENSE` is absent. KSS uses Z80 separately and includes `third_party/chips/LICENSE`. See [this product's notices](../THIRD_PARTY_NOTICES.md) for the applicable terms.
