# Design and regeneration

[日本語](design.md)

Player returns mixed PCM on demand. The application manages buffers and devices. Explicitly select only plugins you trust. The file clock runs at 44,100 ticks per second. Each core's output is resampled before mixing. Seeking resets and replays the song, so later positions can take longer. C++ Player and the CLI default to compatibility mode. Check warnings for corrections and skipped chips.

## Included sources

The `cmake/`, `generated/` and `assets/original/` paths below refer to the source archive. In binary packages, instruments are in `share/libvgmplay/instruments/original/`.

The `files` arrays in the [component manifest](../third_party/manifest.toml) list the paths supplied for each component. Check individual notices and [third-party terms](../THIRD_PARTY_NOTICES.md) for adapters and upstream code. Supply GoogleTest separately for tests. `cmake/Inputs.cmake` records hashes of pinned build inputs. Review origin, terms and changes before updating dependencies.

- In `generated/emu2413.c`, a single zero-initialized bank replaces the section from the upstream `OPLL_TONE_NUM` definition to just before the phase-counter comment. Multiplication by two replaces a signed left shift. AM phase wraps modulo 64 times the table length.
- `generated/opl.cpp` replaces the default YM2413 array in the pinned `ymfm_opl.cpp` with 144 zero bytes. It omits the section from YM2423 up to the explicit instantiation of `opl_registers_base<4>`. It explicitly instantiates `operator_map` for OPL revisions 1 through 3 for Voice queries. See `cmake/FilterBanks.cmake` to regenerate both files. The upstream instrument tables are excluded.
- Regular builds use the processed code. CMake generates `original_opll.hpp` from the MIT banks in `assets/original`. YM2413 has 120 melody bytes followed by 24 rhythm bytes. VRC7 has 120 melody bytes. These are original sounds, not reconstructions of the hardware presets. See the [guide](player-guide.en.md) for overrides.
- `cmake/Nes.cmake` processes pinned NES inputs and adds change notices. The ace88 converter uses a different CLI display name. Check each package for OS and configuration details.

For MSVC distribution checks, `-DVGM_DISTRIBUTION=ON` enables experimental deterministic build options and path mapping in Release mode. It defaults to OFF. Inspect paths in the results before distributing them.

## Reusing release artifacts

Pushes to main and manual CI runs retain five files for 14 days. These are the source ZIP, Windows ZIP, Linux and macOS tar.gz archives, and SHA256SUMS from one commit. Pushing a tag that matches the product version creates a GitHub Release using verified artifacts from that commit. Missing run history or expired artifacts trigger a rebuild.

Missing or duplicate artifacts within the retention period and mixed run attempts block publication. Rerun all jobs on the same commit to obtain a complete set. Existing releases are never overwritten.
