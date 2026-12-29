# Native plugin SDK 1.0

[日本語](plugin-sdk.md)

The [public header](../include/vgm/plugin_api.h) requires neither VGM decoding nor host objects. Match OS, CPU, pointer width and calling convention. Use default C alignment, IEEE 754 binary32 PCM and NUL-terminated UTF-8 strings. On Windows use `VGM_CALL` (cdecl) and define `VGM_PLUGIN_EXPORTS` when compiling the module.

## Standalone build with the installed SDK

The diagnostic examples generate synthetic levels. The C11 level module contains example.level and example.inverted. C++20 example.table indexes RAM region 0 with the written value. Each of the 256 bytes initially equals its address. Reset restores this state after memory copies. Both examples accept standard PSG 8-bit writes and emit 44.1 kHz mono. Watch playback volume.

Set prefix to the absolute extraction path. Use CMake 3.24 or newer, Ninja and C11 / C++20 compilers. In your own project use `find_package(vgm_plugin_sdk 1.0 CONFIG REQUIRED)` and `target_link_libraries(my_module PRIVATE vgm::vgm_plugin_sdk)`. Do not link the host library.

```sh
cmake -S "$prefix/share/libvgmplay/examples/level" -B c-example -G Ninja -DCMAKE_PREFIX_PATH="$prefix"
cmake --build c-example
cmake -S "$prefix/share/libvgmplay/examples/table" -B cpp-example -G Ninja -DCMAKE_PREFIX_PATH="$prefix"
cmake --build cpp-example
"$prefix/bin/vgmplay" plugin inspect "$PWD/c-example/libvgm_level.so" --json
"$prefix/bin/vgmplay" render dual.vgm -o result.wav --plugin "$PWD/c-example/libvgm_level.so" --plugin "$PWD/cpp-example/libvgm_table.so" --core sn76489:0=example.inverted --core sn76489:1=example.table
```

Windows names are vgm_level.dll and vgm_table.dll. On macOS also use the actual CMake MODULE filenames. Specify trusted absolute paths only. There is no native code isolation or hot swapping during playback. Module providers and users must check third-party permissions, dependencies and asset rights separately. Explicit selection never falls back. Automatic selection considers only standard cores. See the [CLI](render.en.md) and [Player API](player-api.en.md) for playback, seeking, looping, fades, external ROM and strict or compatibility modes.

## Connection, sizes and ownership

1. The host calls `vgm_get_plugin_api` with the requested major, understood minor and known `vgm_host_api_v1` region. Match both version fields to the arguments. Accept only major 1, minor 0. Return NULL on mismatch. Development builds predating the first stable release may be incompatible even if the numbers match. When migrating, rebuild the host and plugins with the released headers.
2. `core_count` and `describe` provide stable core IDs and supported `(chip_id, variant, capabilities)` tuples. `core_id` identifies an implementation. A module can return multiple descriptors. The module owns strings and support arrays throughout its loaded lifetime. `version` identifies the implementation of that ID and `upstream_revision` the pinned upstream source. Original work without an upstream revision may use an empty string. Audit SPDX declarations separately. Built-ins start at 1.0.0 each. The [matrix](core-matrix.csv) records `core_version` as major.minor.patch. Bump only changed cores independently of product, ABI and upstream versions. External providers choose their versions.
3. `create` accepts the selected core and instance configuration. Return a non-NULL `vgm_instance*` on success and NULL output on failure. Check rate and roles via `get_pcm_format` before `advance_to`, `write` and, when needed, `write_memory`.
4. `reset` restores newly created state, time zero and PCM frame zero. The host replays all necessary operations from the start, including ROM/RAM writes made during playback. Restore internally configured initial data to creation state. In `destroy` the creator releases its resources. Drop all instances and function references before unloading.

Input `struct_size` gives the supplied size. On output it starts as caller capacity and ends as the known size supplied on success. Reject missing mandatory 1.0 fields. Never access unknown tails. `vgm_time_v1`, support elements and option elements have fixed layouts. Match option element size exactly to 1.0. Zero reserved fields and undefined flags. Borrow config, options, write and memory pointers only during calls. Copy retained data. Never directly free allocations from another module.

`write_memory` is required for advertised ROM, RAM or wavetable support. query_extension is optional. All other functions are mandatory. Ignore unknown advertised capabilities. Selection fails for unknown required capabilities. Each support row must specify exactly one of sample or cycle precision. Capabilities alone do not establish support for every chip-specific port, region or variant.

## Identifiers and configuration

| Field | Definition in 1.0 |
|---|---|
| chip_id, variant, instance_index | Hex 00–2F. Variant 0 is standard, others chip-specific. Use VGM_VARIANT_* where defined. Instance 0 or 1. |
| clock_hz, required_caps | Initial clock in positive integer Hz and required capability mask. |
| VGM_CONFIG_VGM_VERSION | Integer format version, e.g. 0x171 for VGM 1.71. |
| VGM_CONFIG_CHIP_FLAGS | Chip-specific header configuration separate from variant. |
| VGM_CONFIG_NATIVE_RATE_HINT_HZ | Initial native output in integer Hz. Optional hint. Fail if required but unavailable. |
| VGM_OPTION_REQUIRED | Unknown required keys give VGM_UNSUPPORTED. Ignore unknown optional keys. No duplicates. |
| VGM_WRITE_REG / PORT / MMIO | Register, port and memory-mapped writes. The chip contract defines port, address, value and width_bits. |
| VGM_WRITE_STEREO / BANK / CLOCK | Stereo mask, bank control and clock Hz. Zero unused fields. |
| VGM_REGION_ROM / RAM / WAVETABLE | Identify by kind and region_id. image_size and address count bytes. Supply data unless byte_count is zero. Stay within the region. The decoder owns DataBank separately. Handling of missing data depends on the chip. |
| Capability bits | REG8/16, PORT, PACKED, MMIO, memory types, BANK, RUNTIME_CLOCK, STEREO_MASK, STEREO, MULTI_OUTPUT, TIMING_SAMPLE/CYCLE. See VGM_CAP_* in the header. |
| channel_roles | Fill the first channels entries with MONO, LEFT, RIGHT, FM, SSG, ADPCM_A, ADPCM_B or AUX. Set the rest to UNUSED. The host validates only the first channels entries and ignores the rest. |

## PCM and errors

Use a fixed rational `rate_num/rate_den` with both terms nonzero and 1–16 channels. A core supporting clock changes must update timers and cycles while keeping its PCM rate fixed. `vgm_time_v1` uses 44,100 ticks/s plus `frac / 2^32` of a tick. `advance_to(t)` emits frames in `[previous frame count, floor(t × rate / 44100))`. Apply subsequent operations at the current time before the next affected sample. Preserve call order for simultaneous writes. Advancing to the current time emits nothing. Going backwards is an error.

`emit` is synchronous and non-reentrant. Never reenter the instance API. Interleave samples by frame. Pointers live only during the callback. Keep first_frame contiguous from zero. Hosts advance in small intervals and check sequence, capacity and finiteness. Preserve finite values above 1.0 before mixing. One render thread operates each instance. Do not share state between instances.

| Status | Meaning |
|---|---|
| VGM_OK | Success |
| VGM_INVALID_ARGUMENT | Invalid size, range, time or argument |
| VGM_UNSUPPORTED | Unsupported variant, requirement, command or output role |
| VGM_OVERFLOW | Unrepresentable time, frame or other value |
| VGM_OUT_OF_MEMORY | Allocation failure |
| VGM_CORE_ERROR | Internal instance failure |
| VGM_SINK_ERROR | PCM rejected |
| VGM_FAILED_INSTANCE | Earlier failure left the instance unusable |

An optional extension query or call rejecting input before mutation (VGM_INVALID_ARGUMENT or VGM_UNSUPPORTED) preserves state and allows continued use. This exception excludes ordinary write, write_memory and advance_to failures. If internal errors, exceptions or PCM sink failures leave uncertain state, only a successful reset or destroy is allowed. For instrument extensions, NULL or wrong length gives VGM_INVALID_ARGUMENT. A known wrong chip, duplicate registration or wrong order gives VGM_UNSUPPORTED. Existing instruments remain intact.

PCM already delivered cannot be withdrawn. For retries, reset and rebuild the playback and output origin instead of repeating the last advance. Convert C++ module and host callback exceptions to status at the boundary.

Inspect trusted absolute module paths with `vgmplay plugin inspect`. See [CLI usage](render.en.md).

## Standard adapters

`emu76489` accepts only the standard variant. VGM_CONFIG_CHIP_FLAGS packs feedback in the low 16 bits, shift in the next 8 and sn_flags in the next 8. Defaults are 9/16/0. Sega PSG uses feedback 9 and shift 16 with only flags 1 (invert output) and 2 (disable GG stereo, identical sides) by bit number. PSSJ-3 uses 0x05100022 (feedback 0x22, shift 16, flags 5), period zero as 1024 and identical sides. Use REG address and port 0 and STEREO port 6 for GG. Non-tone continuation bytes keep the latch and rewrite the low nibble to avoid upstream out-of-bounds frequency writes.

Additional feedback/shift pairs are 0x03/15, 0x06/16, 0x0C/17 and 0x22/16 with bit 4 set (white noise XNOR). Combine bits 0 (zero period means 1024), 1, 2 and 3 (disable internal divide-by-eight). Other bits are unsupported. Preserve feedback and width including 0x06/16. Advance once per clock/16 boundary (clock/2 with bit 3). Divide left and right integers by 32768. Timing is sample accurate.

Standard YM2413 prefers `emu2413` then `ymfm.opll`. Both use shared instruments, REG port 0 and clock/72. Sum melody and rhythm, divide by 32768 and duplicate mono in the host.

Both advertise VGM_CAP_ROM. For an explicitly selected known melody in Player mode 0, transfer `ym2413-melody.bin` once via write_memory after create and each reset, before register writes or advancing. Set region_kind to VGM_REGION_ROM, region_id, flags and address to 0, image_size and byte_count to 120. CRC32 is 0x24F644DD. No partial or duplicate transfers. The core copies the data and combines it with 24 supplied rhythm bytes. The host also transfers to dynamic versions with matching IDs and capabilities. Other IDs are exempt. Known melodies use CC BY-SA. Player sends its built-in MIT instruments via optional extensions below.

VRC7 (VGM_VARIANT_VRC7, 1) is available only with emu2413. For reference melodies in Player mode 0 use the same contract with `vrc7-melody.bin` (CRC32 0x939C2E88). Only six FM voices sound. Rhythm and voice 7–9 writes have no effect. Known melodies are excluded from the package. See [distribution terms](distribution.en.md) for external materials.

`ymfm.opn2` handles standard YM2612, PORT 0/1, clock/144 stereo, direct DAC and sample-boundary timers. Reset rebuilds the DAC latch too. Divide integer output by 32768. Preserve idle DAC DC (504/32768). Variant 1 (YM3438) uses dedicated generation with zero idle DC. The [pitch formula](https://jppass.jp/mdtracer/ym2612-technical-notes/) at multiplier 1 is `clock/144 × FNUM × 2^(block−1) / 2^20`.

AY type 0x00 is standard, 0x10 maps to VGM_VARIANT_YM2149 and others to 0x100 + type. emu2149 also handles AY8914 (type 04, variant 0x104). A0 follows AY8910 order. In 08–0A, bits 5–4 select fixed volume at 0 or right shifts of 2, 1 or 0 bits on the envelope index at 1–3.

## OKIM6258 and OKIM6295

CHIP_FLAGS carries header 0x94 for 6258 (standard core plays four bits regardless of bit 2) or pin 7 (0 or 1) for 6295. B7/B8 use REG8 port 0. Standard 6258 samples the latest 01 value when decoding the low nibble and retains it through the high nibble. 08–0B encode little-endian Hz committed at 0B. 0C selects 6258 division or 6295 pin 7. These require RUNTIME_CLOCK. Direct SDK CLOCK uses 32-bit Hz with port and address 0. 6295 registers 0E–13 require REG8 and BANK. Use ROM region 0.

- With 0E zero, 0F selects a normal 256 KiB bank. Otherwise NMK112 uses 10–13 to select 64 KiB pages for four windows.
- With bit 7 of 0E set, divide the first 1 KiB into 256-byte sections and read each table at the corresponding offset in its selected page. With 11 set to 0C, logical 0x108 maps to 0xC0108.
- Keep settings per instance and reset to zero. Apply changes from the next nibble read. Reject changes taking active logical ranges outside ROM.

MultiPCM B5 uses REG8. C3 uses BANK with port 0, window in address, width_bits 16 and offset in 64 KiB units in value.

uPD7759 B6 uses REG8 port 0. Variant 0 is master (ROM region 0, BANK for 128 KiB switching at 03). Variant 1 is slave (sequential data at 02). 00 resets. 01 starts on falling edges for master and rising edges for slave. Supply data within 21 clocks of DRQ or by next consumption, whichever comes first.

K054539 preserves the D3 15-bit address in REG8 address, port 0, width 8. Pass 0x95 as CHIP_FLAGS. ROM uses region 0. Access internal reverb RAM with bank selection at 0x22E and writes at 0x22D.

### C140 variants and addresses

Match 0x96 with System 2 = 0, System 21 = 1 and ASIC219 = 2. D4 stores the 15 bits excluding instance in REG8 address.

### C352

E1 uses a 15-bit register index excluding instance, port 0 and width_bits 16. Required CHIP_FLAGS is four times 0xD6 (multiples of four from 4 to 1020). Output front left, front right, rear left and rear right as LEFT / RIGHT / LEFT / RIGHT. The host adds front and rear at unity per side.

### ES5503

D5 uses REG8 port 0. Block E1 uses RAM region 0 (128 KiB). Required CHIP_FLAGS carries the output count from 0xD4. Standard support is 1 (MONO) or 2, 4 and 8 (LEFT / RIGHT pairs), fixed PCM at input / 24.

### ES5505 / ES5506

Hex ID 25 defaults to ES5505. Variant 1 is ES5506. Required CHIP_FLAGS gives stereo pairs (1–4 / 1–6). BE and D6 use REG port 0 with byte addresses and widths 8 and 16 respectively. D6 starts at an even address, high byte first. 0x40–7F sets per-voice offsets in 2 MiB units and also requires BANK. 0x90 targets ROM regions 0–1 / 0–3. The host expands 8-bit material into high bytes. Pass little-endian bytes.

## ABI 1.0 and VGM 1.72

IDs 0x29–0x2F map in order to Mikey, K007232, K005289, MSM5205, MSM5232, BSMT2000 and ICS2115. Values from 0x30 are out of range. One invalid row causes rejection of the entire module.

laoo.mikey uses standard variant, REG8 port 0, up to 16 MHz input and clock/16 stereo. Command 0x40 uses the high address bit for instance and the remaining seven for address. Supports odd timers in 00–1F, four voices in 20–3F, attenuation at 40–43 and stereo at 44 and 50. Even timers do not connect to audio. Other addresses are unsupported. Direct output writes and explicit DAC streams are supported.

## Querying extensions in ABI 1.0

- Hosts require the full vgm_plugin_api_v1 (96 bytes on 64-bit platforms). Include the trailing query_extension even without extensions and set it to NULL. Ordinary playback remains available.
- Core::query_extension(id, major, minor, out) queries the instance with the extension's ID and version. Unknown ID or unsupported major gives VGM_UNSUPPORTED. A NULL output argument gives VGM_INVALID_ARGUMENT. Set output to NULL on failure. The plugin owns successful tables for the instance lifetime. Check version, size and required functions. Keep extensions out of ordinary playback selection criteria.

## VGM_EXT_VOICE 1.0

Use vgm_voice_api_v1 only when `query_extension(instance, VGM_EXT_VOICE, 1, 0, &table)` returns VGM_OK. Require major 1, reserved zero and at least full 1.0 size. Ignore unknown tails. Require count and info. Indices range from zero to count exclusive. voice_id is unique per instance and stable across reset and mode changes. Voice IDs are independent of output buses. VGM_MAX_CHANNELS does not limit voice count. name is UTF-8 valid for the instance lifetime. group is core-local, normally 0 and 1 for NES FDS and OPN SSG. Enumeration indices can differ from IDs, as on YM2610. info.kind gives the basic type.

- State and mute are independent capabilities. A read-only voice may advertise only VGM_VOICE_INFO_STATE. Clear VGM_VOICE_FREQUENCY when there is no single reference pitch. Decide frequency, gate and key validity independently. When a period setting stops waveform progression as on SCC, clear frequency validity even if the key remains on. Player 1.1 [pitch](player-reference.en.md) converts positive valid Hz to a note. Keep IDs stable across pairing and clear only unavailable fields in valid_fields. A POKEY low channel in a joined pair or a HuC6280 modulator still reports gate and level without pitch. Use state.kind for the current role, including rhythm mode changes.
- VGM_VOICE_INFO_MUTE requires get_mute and set_mute with 0 or 1. The ABI carries effective mute after host solo processing. Preserve it across reset. Earlier successful changes survive a later rejection in a sequence. Discard playback if atomic updates are required.
- VGM_VOICE_INFO_STATE requires state. Set output struct_size first. time and kind are always valid. In valid_fields, ACTIVE and KEY_ON indicate gate state and key command as 0 or 1. FREQUENCY gives finite nonnegative reference Hz. PAN bits 0 and 1 mean left and right. INSTRUMENT is the patch number. See [units](player-api.en.md) for POSITION and LEVEL. Never infer missing values. Queries must neither advance the instance nor read registers with side effects.
- A missing or nonconforming extension alone does not disqualify ordinary playback. Missing capabilities give VGM_UNSUPPORTED. Invalid index or voice_id, NULL or insufficient capacity gives VGM_INVALID_ARGUMENT. Playback ownership, non-reentrancy and exception rules apply.

Starting with core version 1.3.0, emu2149, mame.scc and mame.huc6280 support per-voice mute. State and peak queries share voice IDs. Muting gates each contribution after synthesis and before peak measurement and summation. Shared envelopes, noise, waves and modulation continue. Check capabilities per voice for external implementations.

The Player provides the same controls for the internal synchronous NSF NES APU:0 track. It does not enumerate this track as a plugin. Voice IDs can have gaps depending on the declared expansions. VRC7 and 5B use separate regular tracks. See the [Player tables](player-api.en.md) for IDs and measurement points.

## VGM_EXT_PCM_VOICE 1.0

This extension does not manage periodicity, confidence or saved corrections. The [Player](player-reference.en.md) estimates pitch on request from a complete copy. Cores must not report a playback rate or estimated pitch as the voice reference frequency.

Optional extension ID 4. Enumerate VGM_VOICE_PCM in Voice 1.0 and provide both state and copy for the same voice IDs. Existing Plugin and Voice table sizes remain unchanged. Playback works without this extension. Require an instance-owned table with major 1, reserved zero, sufficient size and both functions.

- state(instance, id, &out) accepts struct_size and returns the ordinary voice state including core time in voice. Change trigger on each onset and material when sample contents may change. Speed changes alone preserve both. With observation enabled the host compares generations after each applied operation. Autonomous short sounds entirely between writes are outside this contract.
- copy(instance, id, offset, count, out) reads relative to origin into int16_t samples before interpolation, gain and polarity effects. Multiply signed bytes by 256. RF sign-magnitude uses bit 7 for positive and scales magnitude by 256. Use core decoder values for C140 compression and ASIC219 μ-law, and left-align MultiPCM 12-bit data. Return VGM_INVALID_ARGUMENT for bad IDs or ranges and VGM_UNSUPPORTED for unavailable samples. Never partially write on failure.
- Follow the [state flags and ticket lifetime](player-reference.en.md). Reads must never advance playback. Leave VGM_VOICE_FREQUENCY clear for sample speed.

## ABI 1.0 layout

Default alignment for Windows x64, Linux x64 and macOS ARM64. Sizes and offsets are in bytes in header declaration order. vgm_status is signed 32-bit. Function pointers and opaque vgm_instance pointers occupy 8 bytes. The Plugin ABI and the optional Voice, OPLL, PCM Voice and Voice Peak extensions each preserve existing layouts and semantics within their respective major versions. libvgmplay 1.1.0 introduced PCM Voice and Voice Peak. Chip coverage, observation precision and mute location are outside that guarantee.

| Type | Size | Alignment | Offsets |
|---|---:|---:|---|
| vgm_time_v1 | 16 | 8 | 0, 8, 12 |
| vgm_write_v1 | 32 | 4 | 0, 4, 8, 12, 16, 20, 24, 28 |
| vgm_memory_v1 | 48 | 8 | 0, 4, 8, 12, 16, 24, 32, 40 |
| vgm_config_option_v1 | 24 | 8 | 0, 4, 8, 12, 16 |
| vgm_chip_config_v1 | 48 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 44 |
| vgm_chip_support_v1 | 16 | 8 | 0, 4, 8 |
| vgm_core_descriptor_v1 | 56 | 8 | 0, 4, 8, 16, 24, 32, 40, 48 |
| vgm_pcm_format_v1 | 88 | 8 | 0, 4, 8, 16, 24 |
| vgm_host_api_v1 | 16 | 4 | 0, 4, 8, 12 |
| vgm_plugin_api_v1 | 96 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88 |
| vgm_voice_info_v1 | 32 | 8 | 0, 4, 8, 12, 16, 24 |
| vgm_voice_state_v1 | 64 | 8 | 0, 4, 8, 24, 28, 32, 36, 40, 48, 56, 60 |
| vgm_voice_api_v1 | 56 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 48 |
| vgm_pcm_voice_state_v1 | 144 | 8 | 0, 4, 8, 12, 16, 80, 88, 96, 104, 112, 120, 128, 136 |
| vgm_pcm_voice_api_v1 | 32 | 8 | 0, 4, 8, 12, 16, 24 |
| vgm_peak_info_v1 | 88 | 8 | 0, 4, 8, 12, 16, 80 |
| vgm_voice_peak_v1 | 96 | 8 | 0, 4, 8, 12, 16, 24, 32 |
| vgm_peak_api_v1 | 56 | 8 | 0, 4, 8, 12, 16, 24, 32, 40, 48 |
| vgm_opll_melody_api_v1 / vgm_opll_rhythm_api_v1 | 24 | 8 | 0, 4, 8, 12, 16 |

## T6W28

mame.t6w28 uses SN76489 variant 2 and CHIP_FLAGS 0x00100006. Require REG8 and PORT. VGM_WRITE_PORT uses address 0, width 8, port 1 for 0x50 and port 0 for 0x30. One physical stereo core runs at clock / 16. Explicit independent external cores on both sides retain the per-instance contract.

## K007232 (0x2A)

VGM 1.72 command 41 uses REG8 and block 94 targets ROM region 0. Hex port 0 addresses 10–13 set voice 0 left/right then voice 1 left/right volume. 14 and 15 set 128 KiB bank numbers per voice. Direct and DAC stream writes require BANK as well as REG8. Write 05 or 0B to 1F to retrigger the respective voice. mame.k007232 runs at clock/128 stereo. If the first read after an active bank change points to missing data within declared ROM, stop only the previous sound.

## K005289 (0x2B)

Command 42 requires PACKED, VGM_WRITE_REG, port 0 and width 12. Addresses 00/01 set volume and waveform per voice, 02/03 latch periods and 04/05 update next reload values. C3 uses RAM capability and VGM_REGION_RAM region 0. Set image_size to 65536 for the 16-bit space and restrict actual PROM writes to 0x000–0x1FF. mame.k005289 reports missing reads by voices with nonzero volume. PCM is clock/4 mono.

## MSM5205 (0x2C)

F0 bit 31 selects MSM6585 (variant 1, unsupported by standard cores). MSM5205 is variant 0. Supply D7 as required CHIP_FLAGS even when zero. Bits 0–1 select /96, /48, /64 or external VCK for 0/1/2/3 respectively. Bit 2 selects 3 bits at zero and 4 at one. Higher bits are reserved. mame.msm5205 emits fixed mono PCM at input rate up to 1 MHz and averages two clocks at half rate above 1 through 2 MHz. Higher rates exceed host limits. Built-in PC Engine DATA synchronization is a compatibility behavior outside the external ABI.

Require REG8, port 0 and VGM_WRITE_REG. Command 32 uses width 4. DAC streams use width 8 with one write per byte. Address 0 controls RESET, 1 DATA, 2 external VCK, 4 division and 5 bit width. Retain DATA at its written width and sample it six clocks after the falling edge. Hold previous output until the boundary, then decode for the next PCM sample. Output silence before first DATA.

## MSM5232 (0x2D)

One F4 clock drives both groups. Standard variant 0, REG8, port 0, VGM_WRITE_REG, width 8. Command 43 uses address bit 7 for instance. 00–07 set GF and PD, 08/09 attack, 0A/0B decay and 0C/0D group control. Preserve PD with GF=0. 1E/1F set TA7630P volume per group (low nibble, default 15). 10–1A and 20–23 are unsupported.

`native.msm5232` uses mono, input /16 and fixed 1 µF. PD 00–54 selects pitch and 7F approximate noise. Only built-in compatibility mode retriggers repeated key-ons during decay and maps 5F to noise. No dedicated ABI or extra options. Revision identifies the pinned MAME external volume component. The main core is original MIT work.

## BSMT2000 (0x2E)

Standard variant, F8 clock, REG16 | ROM | STEREO | TIMING_SAMPLE. C9 address bit 7 selects instance. Pass the remaining seven bits to VGM_WRITE_REG on port 0 and the following two bytes as the decoded BE16 value. Block 95 partially transfers VGM_REGION_ROM region 0. Use 64 KiB banks directly. Resupply ROM after SDK reset.

`pinmame.bsmt2000` starts in mode 1. Address 7F with high byte 0 and low byte 0/1/5/6/7 reinitializes while retaining ROM. These modes have 12/11/12/8/9 voices with periods of 998/1002/1016/772/832 input clocks respectively. Output two channels at input /128, identical in mode 0. Use left volume on both sides until first right volume. No interpolation. Rate 0800h advances one byte per internal update. In modes 0/1 register 77 lets voice 1 modulate voice 0. Compressed voices, test modes and undefined special operations give VGM_UNSUPPORTED.

## ICS2115 (0x2F)

Standard variant, FC clock, REG8 | ROM | STEREO | TIMING_SAMPLE. In 44 aa dd, bit 7 of aa selects instance. Use low seven bits as VGM_WRITE_REG address on port 0. Apply immediately in order, 1 selects register, 2 writes low byte and 3 high byte. Other ports are unsupported. Select voice via low 4F modulo active voice count. Block 96 partially transfers VGM_REGION_ROM region 0 up to 16 MiB. Low four bits of the high byte of 11 select a 1 MiB window. Resupply after reset.

`mame.ics2115` starts with 32 voices. Let N equal the low five bits of the high byte of 0E plus one. After the current period finishes set the next period to 32N clocks. Average two held values sampled 32 clocks apart for stereo at input /64. Process volume envelope end even on 8-bit PCM. Missing ROM needed for playback is an error. Timer and IRQ settings are accepted without generating interrupts.

## Optional melody extension 1.0

Plugin ABI 1.0 table length is unchanged. Use write_memory above for Player mode 0 reference tables. The CLI sends explicitly supplied melodies, including reference tables, as custom melodies. For built-in or custom melodies call `query_extension(instance, VGM_EXT_OPLL_MELODY, 1, 0, &table)`. Unsupported extensions return VGM_UNSUPPORTED. The plugin owns vgm_opll_melody_api_v1 for the instance lifetime. Require major 1, reserved 0, full 1.0 size or larger and non-NULL load. Immediately after create or reset call `load(instance, bytes, 120)` once in place of the usual transfer. The core copies borrowed bytes during the call. Supply instruments 1–15 in order at 8 bytes each. Reject known tables for the other chip. Exclude external instruments from core license_spdx.

For YM2413 rhythm use `query_extension(instance, VGM_EXT_OPLL_RHYTHM, 1, 0, &table)` (ID 3). Apply melody version, lifetime and validation rules to vgm_opll_rhythm_api_v1. After create or reset and before melody transfer call `load(instance, bytes, 24)` once with 8 bytes each for BD, HH/SD and TOM/CYM. No partial transfers or replacement. Reset clears rhythm and seek resupplies it. Both built-ins return VGM_UNSUPPORTED if 0x0E bit 5 is set without data. Never send rhythm to VRC7. Player sends built-in rhythm only to valid rhythm extensions. Known melody ROM transfers remain possible without the extension. Explicit rhythm selection requires extension support.

## Optional Voice Peak 1.0

A plugin can enumerate peaks independently of Voice. Keep IDs stable across mode changes. Sum the signed contributions of a combined voice on each bus before taking the magnitude. Distinguish an unavailable measurement from a valid zero. See [built-in measurement points](player-api.en.md#voice-peak).

Use Plugin 1.0 query_extension with VGM_EXT_VOICE_PEAK (5), major 1 and minor 0. The vgm_peak_api_v1 callbacks count, info, enable, read and clear replace the [Player](player-reference.en.md) handle and key with the instance. Keep the table and names alive for the instance lifetime. Reuse existing Voice IDs. Use VGM_PEAK_DIRECT or VGM_PEAK_DRY_ONLY for a direct path excluding shared effects. Match bus order and roles to get_pcm_format.

Reset preserves enable and restarts the window at zero. End counts emitted frames. When disabled set begin = end. Include partial clocks at clear or enable in the next completed sample. Only if that sample cannot be reconstructed, omit it, advance begin by one and set VGM_PEAK_SKIPPED_FIRST. Empty, disabled and unavailable states have valid_mask = 0. Valid amplitudes must be finite and nonnegative, with mask bits confined to bus_mask. Never advance synthesis twice for monitoring.
