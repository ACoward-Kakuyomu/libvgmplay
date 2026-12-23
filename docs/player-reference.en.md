# Player 1.0 reference

[日本語](player-reference.md)

[Quick start](quickstart.en.md) · [Integration](player-api.en.md) · [Examples](player-guide.en.md)

Use [player.h](../include/vgm/player.h) for C11, [player.hpp](../include/vgm/player.hpp) for C++20 and [plugin_api.h](../include/vgm/plugin_api.h) for shared types. The tables follow call order. Use the fixed-width integer types in the headers, NUL-terminated UTF-8 strings and zero-based indices.

## Entry point, lifetime and errors

Starting with product version 1.0.0, the Player C ABI preserves backward compatibility within each ABI major version on the same OS, CPU and calling convention. Earlier development builds may be incompatible even if the numbers match. When migrating, rebuild with headers and libraries from the stable release.

Call `vgm_get_player_api(major, minor)` with VGM_PLAYER_MAJOR and VGM_PLAYER_MINOR (1, 0). Use vgm_get_player_api_fn for dynamic loading. Either version mismatch returns NULL. Even if an older DLL returns a table, check `major == 1`, `minor == 0` and `struct_size >= sizeof(vgm_player_api_v1)` before use. Functions and callbacks use VGM_CALL (`__cdecl` on Windows). The read-only table lives until unload. Player and Plugin negotiate independently.

Allocate one opaque vgm_player per song and owner thread. Destroy all handles before unloading. Keep input strings and bytes alive through the call. Copy borrowed output strings before the next operation. Zero-initialize structs with the headers' default layout and set each input or output struct_size to sizeof its type. Shorter buffers than 1.0 requires, NULL required pointers, invalid states, indices or enum values generally give VGM_INVALID_ARGUMENT. Read outputs only on success.

| vgm_status | Meaning and action |
|---|---|
| VGM_OK (0) | Success. Enumerate warnings as needed. |
| VGM_INVALID_ARGUMENT (1) | Check malformed input, options, sizes and call order. |
| VGM_UNSUPPORTED (2) | Check version, command, core, capabilities and Voice support. |
| VGM_OVERFLOW (3) | Check length, volume, work limits and RIFF size. |
| VGM_OUT_OF_MEMORY (4) | Allocation failed. Destroy the handle and review input and limits. |
| VGM_CORE_ERROR (5) | Core, instrument or internal failure. Save diagnostics and destroy the handle. |
| VGM_SINK_ERROR (6) | WAV sink failure. Partial files are incomplete. |
| VGM_FAILED_INSTANCE (7) | Plugin state. Player 1.0 does not return this as a distinct result. |

Exceptions never enter C. After a handle operation fails, read last_error before the next operation. For defaults, create, counts, warning and last_error itself, check the direct result. Failure during generation or playback may leave partial state. Always call destroy.

C++ `vgm::Player` checks version and size before creation and owns destruction. It supports move construction but no copying. Only destroy a moved-from object. Version mismatch throws std::runtime_error. Operation failures throw its subclass vgm::PlayerError. Use what() for text and diagnostic() for a copy whose message lives as long as the exception. PlayerError(vgm_player_diagnostic) copies the text, treating a null message as an empty string. Odd pull element counts and tap counts above UINT32_MAX throw std::invalid_argument. Never throw from callbacks.

## Function table

The C column omits `api->`. p denotes the handle and & caller-provided output. Except for counts and destroy, calls return vgm_status. C++ methods generally omit the handle and output parameters and return their values, or void for actions. Exceptions appear below.

| C call | C++ result or default | Behavior and requirements |
|---|---|---|
| `create(&p)` | `Player()` | Empty registry. Allocation failure leaves p NULL. |
| `destroy(p)` | `~Player()` | No return value. NULL allowed. The creating library frees the handle. |
| `defaults(&limits, &options)` | `limits() and options() return the respective structs` | One argument may be NULL. Both cannot be NULL. |
| `add_standard(p)` | `void` | Register built-ins once before open. Avoid duplicate registration. Minimal has no real cores. |
| `load(p, path)` | `void` | Execute a trusted native module by absolute path before open. Invalid versions or descriptors, duplicate IDs and disabled loading can cause failure. |
| `core_count(p)` | `uint64_t` | Total registered support entries. NULL gives zero. |
| `core(p, index, &core)` | `vgm_player_core` | index < core_count. One core can have several rows. |
| `probe(p, bytes, mode, limits)` | `probe(span<const uint8_t>, mode = VGM_PLAYER_COMPAT, limits = nullptr)` | Validate VGM/VGZ in memory. One successful call. Use VGM_PLAYER_STRICT or VGM_PLAYER_COMPAT. NULL limits select defaults. Release input after return. |
| `info(p, &info)` | `vgm_player_info` | After successful probe. Only open determines playability. |
| `chip(p, index, &chip)` | `vgm_player_chip` | index < info.chip_count. No core needed. |
| `choose(p, key, id, from_config)` | `choose(key, id, config = false)` | Before open, pass a nonempty ID. Use 0 for direct and 1 for configuration. Priority is direct instance, configured instance, direct chip, configured chip, automatic. No duplicate slots or automatic fallback for explicit mismatches. |
| `initial_gain(p, key, gain)` | `void` | Set or replace a finite nonnegative linear multiplier per instance before open. |
| `required_bank(p, &bank)` | `uint32_t` | After probe, registration and selection, identify the optional bank to override. Returns VGM_PLAYER_NO_BANK, VGM_PLAYER_YM2413 or VGM_PLAYER_VRC7. OPNA is separate. |
| `open(p, options)` | `open() or open(const vgm_player_options&)` | One success after probe. NULL uses defaults. Checks selection, instruments, rate and loop settings and copies required data. If all requested chips are skipped, returns VGM_UNSUPPORTED. Read warnings before retrying open. Songs with no requests are exempt. |
| `warning_count(p)` | `uint64_t` | Song plus playback warnings. Zero for NULL or before parsing. |
| `warning(p, index, &diag)` | `vgm_player_diagnostic` | index < warning_count. Song warnings come first. |
| `last_error(p, &diag)` | `PlayerError::diagnostic()` | Returns query status. diag.status holds the previous operation's result. |

After open succeeds, count one left/right sample pair as one frame for positions and lengths.

| C call | C++ result or default | Behavior and requirements |
|---|---|---|
| `position(p, &pos)` | `vgm_player_position` | Generated position. Track device consumption separately. |
| `pull(p, stereo, capacity_frames, &frames, taps, tap_count)` | `pull(span<float>, span<const vgm_player_tap> = {}) → size_t` | Positive capacity. Provide twice that many interleaved floats. C++ counts floats in the span. Frames returned never exceed capacity. Success with zero frames means end. NULL taps allowed with zero tap_count. |
| `seek(p, frame)` | `void` | Synchronously replay from the start without cancellation. Up to the end and at most INT64_MAX. Out-of-range requests preserve position. Controls persist. |
| `seek_seconds(p, seconds)` | `void` | Seek to floor(seconds × rate). Seconds must be finite and nonnegative. |
| `track(p, index, &track)` | `vgm_player_track` | index < position.track_count. Only selected tracks appear. |
| `control(p, key, field, value)` | `void` | Finite nonnegative VGM_PLAYER_GAIN, or 0/1 for VGM_PLAYER_MUTE and VGM_PLAYER_SOLO. Unknown tracks fail. Multiple solos allowed. Mute wins. |
| `observe(p, fn, user)` | `void` | Set a synchronous observer or pass NULL fn to remove it. Includes seek replay. |
| `voice_count(p, key, &count)` | `uint32_t` | Voice count for this track. VGM_UNSUPPORTED if unavailable. |
| `voice(p, key, index, &voice)` | `vgm_player_voice` | index < voice_count. Use the returned id for control. |
| `voice_state(p, key, id, &state)` | `vgm_voice_state_v1` | Requires state support. When a voice list is available, both state and control return VGM_INVALID_ARGUMENT for unknown IDs and VGM_UNSUPPORTED for unsupported operations on known voices. Invalid states also fail. |
| `voice_control(p, key, id, field, value)` | `voice_control(key, id, field, bool)` | 0/1 for MUTE or SOLO. No per-voice GAIN. Solo requires mute support on every voice of the chip. |
| `write_wav(p, format, sink, user)` | `void` | Write finite remaining audio as RIFF in VGM_PLAYER_S16 (clamped) or VGM_PLAYER_F32 (preserves overs). Reports unbounded duration, unsupported formats, RIFF size overflow around 4 GiB and output errors. |

## Structures and callbacks

- `vgm_player_key` contains chip (VGM_CHIP_*) and instance (0 or 1). Only choose accepts VGM_PLAYER_ALL_INSTANCES.
- `vgm_player_bytes` holds data and size in bytes. probe requires a valid pointer. Size zero omits optional instruments.
- `vgm_player_limits` defaults to 256 MiB each for input, decoded and banks, 1 MiB for gd3 and 2 GiB for memory. commands allows 16,000,000 commands, same_tick 1,000,000 and stream_writes 2^30 writes. Exceeding limits produces diagnostics. Seeking never resets cumulative session stream writes.
- `vgm_player_options` defaults to rate 48000 Hz (8000–192000 subject to core and SRC ratio). quality defaults to VGM_PLAYER_SINC. VGM_PLAYER_LINEAR is for testing. master_gain defaults to 1 and is fixed at open (see the [GUI example](player-guide.en.md) for live control). fade_seconds defaults to 0 and applies at the end. Both must be finite and nonnegative.
- loop_mode defaults to VGM_PLAYER_AUTO for song settings. VGM_PLAYER_REPEAT adds repeats (default 0) extra passes. VGM_PLAYER_UNBOUNDED requires a loop point. limit_ticks caps playback in 44100 Hz ticks, with 0 for no cap. Unbounded playback precludes end fades and WAV output.
- opll_melody and vrc7_melody take 120 bytes each, opll_rhythm 24 and opna_rhythm 8192. All default to empty. Supply OPNA data only for YM2608 songs. required_bank covers YM2413 and VRC7. For OPNA see the [chip query](player-guide.en.md). Set check_crc to 1 to check opna_crc32. Both default to 0. Fixed melody CRC checks are independent.
- `vgm_player_info` includes version (header BCD integer, 0x150 means 1.50 and 0x171 means 1.71), header declared_ticks / declared_loop, measured ticks / loop_ticks, chip_count and gd3[11]. On success all 11 fields are non-NULL UTF-8 strings, empty for absent tags or fields. Order is title, game, system and composer (English then Japanese for each), date, creator and notes.
- `vgm_player_chip` has key, variant, clock_hz and required_caps. `vgm_player_core` has chip, variant, external (1 for external), capabilities, id, version, revision and license. In core and track, core.version identifies the implementation. revision maps to Plugin upstream_revision (pinned upstream revision, possibly empty for original work). Built-in versions match core_version in the [matrix](core-matrix.csv) and are independent of product, ABI and upstream versions.
- `vgm_player_track` has key, core, clock_hz, required_caps, selection (DEFAULT, CLI_INSTANCE, CONFIG_INSTANCE, CLI_CHIP or CONFIG_CHIP prefixed by VGM_PLAYER_), channels (output buses), native Hz as rate_num / rate_den, gain, mute and solo.
- `vgm_player_position` gives rate, next frame, cumulative play_tick, song file_tick, completed_loops, fading, ended, track_count and peak since the last seek. When has_total is zero, total_frames is UINT64_MAX.
- `vgm_player_diagnostic` contains status and message. has_source validates offset (source position), tick and order. has_chip validates key and has_opcode validates opcode.
- `vgm_player_tap` has key, point (VGM_PLAYER_BEFORE or VGM_PLAYER_AFTER track controls), samples and capacity_frames at least as large as the pull request. Use disjoint master and tap buffers.
- `vgm_player_voice` has id, name, kind, group, capabilities, mute and solo. Check VGM_VOICE_INFO_MUTE and VGM_VOICE_INFO_STATE. [Support](player-api.en.md) varies by core.
- `vgm_voice_state_v1` contains time, kind and valid_fields. Bits ACTIVE, KEY_ON, FREQUENCY, PAN, INSTRUMENT, POSITION and LEVEL prefixed by VGM_VOICE_ validate active, key_on, frequency_hz, pan_mask, instrument, sample_position and level respectively. Never display unavailable fields as zero.
- `vgm_player_observer` returns void and takes (user, event). `vgm_player_event` carries time, file_tick, offset, source_tick, order, key, variant, stream (DAC origin) and replay (seek). Discard prior display state on reset when write and memory are both NULL.
- `vgm_time_v1` uses tick and frac (2^-32 tick units). Divide ticks by 44100 for seconds. `vgm_write_v1` holds kind, port, address, value, width_bits and flags. `vgm_memory_v1` holds region_kind, region_id, flags, image_size, address, byte_count and bytes. Leave reserved fields untouched.
- `vgm_player_sink` returns vgm_status for (user, bytes, size in bytes). Return VGM_OK only for complete acceptance, otherwise failure. Both callbacks are synchronous and non-reentrant. Keep user alive during registration or the WAV call. Read borrowed data only inside the callback.

## Chip and variant display names

Use both chip and variant. Variant 1 means VRC7 for chip 01 and YM3438 for 02. Display instance separately. Include the distributed share/libvgmplay/examples/guide/chip_names.hpp for this example.

```cpp
auto requested = player.chip(i);
auto label = guide::chip_name(requested.key.chip, requested.variant);
```

After selection use chip and variant from track(i).core. Unknown combinations return Unknown, so show numeric values too. IDs are hexadecimal. Variants use hexadecimal only with 0x. Constants omit VGM_VARIANT_. A dash indicates no dedicated constant. Standard indicates registration in the default package. Selection also depends on required capabilities. See the [matrix](core-matrix.csv), core_count() and core(i).

| ID | Chip | Variant | Constant | Display name | Standard |
|---|---|---|---|---|---|
| 00 | SN76489 | 0 | STANDARD | SN76489 | Yes |
| 00 | SN76489 | 1 | SN76496 | SN76496 | No |
| 00 | SN76489 | 2 | T6W28 | T6W28 | Yes |
| 01 | YM2413 | 0 | STANDARD | YM2413 | Yes |
| 01 | YM2413 | 1 | VRC7 | VRC7 | Yes |
| 02 | YM2612 | 0 | STANDARD | YM2612 | Yes |
| 02 | YM2612 | 1 | YM3438 | YM3438 | Yes |
| 03 | YM2151 | 0 | STANDARD | YM2151 | Yes |
| 04 | SegaPCM | 0 | STANDARD | SegaPCM | Yes |
| 05 | RF5C68 | 0 | STANDARD | RF5C68 | Yes |
| 06 | YM2203 | 0 | STANDARD | YM2203 | Yes |
| 07 | YM2608 | 0 | STANDARD | YM2608 | Yes |
| 08 | YM2610 | 0 | STANDARD | YM2610 | Yes |
| 08 | YM2610 | 1 | YM2610B | YM2610B | Yes |
| 09 | YM3812 | 0 | STANDARD | YM3812 | Yes |
| 0A | YM3526 | 0 | STANDARD | YM3526 | Yes |
| 0B | Y8950 | 0 | STANDARD | Y8950 | Yes |
| 0C | YMF262 | 0 | STANDARD | YMF262 | Yes |
| 0D | YMF278B | 0 | STANDARD | YMF278B | Yes |
| 0E | YMF271 | 0 | STANDARD | YMF271 | Yes |
| 0F | YMZ280B | 0 | STANDARD | YMZ280B | Yes |
| 10 | RF5C164 | 0 | STANDARD | RF5C164 | Yes |
| 11 | PWM | 0 | STANDARD | PWM | Yes |
| 12 | AY8910 | 0 | STANDARD | AY8910 | Yes |
| 12 | AY8910 | 1 | YM2149 | YM2149 | Yes |
| 12 | AY8910 | 0x101 | AY8912 | AY8912 | No |
| 12 | AY8910 | 0x102 | AY8913 | AY8913 | No |
| 12 | AY8910 | 0x103 | AY8930 | AY8930 | No |
| 12 | AY8910 | 0x104 | — | AY8914 | Yes |
| 12 | AY8910 | 0x111 | YM3439 | YM3439 | No |
| 12 | AY8910 | 0x112 | YMZ284 | YMZ284 | No |
| 12 | AY8910 | 0x113 | YMZ294 | YMZ294 | No |
| 13 | Game Boy | 0 | STANDARD | Game Boy | Yes |
| 14 | NES APU | 0 | STANDARD | NES APU | Yes |
| 14 | NES APU | 1 | NES_FDS | NES APU + FDS | Yes |
| 15 | MultiPCM | 0 | STANDARD | MultiPCM | Yes |
| 16 | uPD7759 | 0 | STANDARD | uPD7759 master | Yes |
| 16 | uPD7759 | 1 | — | uPD7759 slave | Yes |
| 17 | OKIM6258 | 0 | STANDARD | OKIM6258 | Yes |
| 18 | OKIM6295 | 0 | STANDARD | OKIM6295 | Yes |
| 19 | SCC | 0 | STANDARD | SCC | Yes |
| 19 | SCC | 1 | SCC_PLUS | SCC+ | Yes |
| 1A | K054539 | 0 | STANDARD | K054539 | Yes |
| 1B | HuC6280 | 0 | STANDARD | HuC6280 | Yes |
| 1C | C140 | 0 | C140_SYSTEM2 | C140 System 2 | Yes |
| 1C | C140 | 1 | C140_SYSTEM21 | C140 System 21 | Yes |
| 1C | C140 | 2 | ASIC219 | ASIC219 | Yes |
| 1D | K053260 | 0 | STANDARD | K053260 | Yes |
| 1E | POKEY | 0 | STANDARD | POKEY | Yes |
| 1F | QSound | 0 | STANDARD | QSound | Yes |
| 20 | SCSP | 0 | STANDARD | SCSP | Yes |
| 21 | WonderSwan | 0 | STANDARD | WonderSwan | Yes |
| 22 | VSU | 0 | STANDARD | VSU | Yes |
| 23 | SAA1099 | 0 | STANDARD | SAA1099 | Yes |
| 24 | ES5503 | 0 | STANDARD | ES5503 | Yes |
| 25 | ES5505 | 0 | STANDARD | ES5505 | Yes |
| 25 | ES5505 | 1 | ES5506 | ES5506 | Yes |
| 26 | X1-010 | 0 | STANDARD | X1-010 | Yes |
| 27 | C352 | 0 | STANDARD | C352 | Yes |
| 28 | GA20 | 0 | STANDARD | GA20 | Yes |
| 29 | Mikey | 0 | STANDARD | Mikey | Yes |
| 2A | K007232 | 0 | STANDARD | K007232 | Yes |
| 2B | K005289 | 0 | STANDARD | K005289 | Yes |
| 2C | MSM5205 | 0 | STANDARD | MSM5205 | Yes |
| 2C | MSM5205 | 1 | — | MSM6585 | No |
| 2D | MSM5232 | 0 | STANDARD | MSM5232 | Yes |
| 2E | BSMT2000 | 0 | STANDARD | BSMT2000 | Yes |
| 2F | ICS2115 | 0 | STANDARD | ICS2115 | Yes |

For AY, type 0 is standard, 0x10 is YM2149 and other types map to 0x100 + type. Standard playback is not guaranteed for unlisted types or YM2151 variant 1. SN76489 variant 0 includes PSSJ-3.

## Instrument options for open (1.0)

Use the `open` options to supply melody and percussion presets.

Built-ins fill omitted parts with original MIT instruments. Follow required_bank and set only opll_melody for YM2413 or vrc7_melody for VRC7. Supply instruments 1–15 in order, 8 bytes each, 120 total. melody_mode 0 (default) checks explicitly supplied melodies against known CRCs. Mode 1 accepts custom melodies. Known tables for the opposite chip are rejected. Corruption in arbitrary tables cannot be detected.

YM2413 opll_bank takes 144 bytes, the first 120 custom melody and last 24 rhythm. It defaults to empty. When supplied, use melody_mode 0 and empty opll_melody, vrc7_melody and opll_rhythm. opna_rhythm can coexist.

YM2413 opll_rhythm is empty by default or 24 bytes in three groups of 8 for BD, HH/SD and TOM/CYM. Override rhythm alone if desired. VRC7 forbids rhythm. open copies all materials for both instances and seeks. Invalid chip, state, length, mandatory arguments or mode give VGM_INVALID_ARGUMENT. Unsupported extensions give VGM_UNSUPPORTED. Malformed extension tables or core rejection give VGM_CORE_ERROR. See last_error.
