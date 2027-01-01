# Player 1.7 reference

[日本語](player-reference.md)

Device keys below use Player 1.7. For 1.6, see [ID migration](player-api.en.md).

[Quick start](quickstart.en.md) · [Integration](player-api.en.md) · [Examples](player-guide.en.md)

Use [player.h](../include/vgm/player.h) for C11, [player.hpp](../include/vgm/player.hpp) for C++20 and [plugin_api.h](../include/vgm/plugin_api.h) for shared types. The tables follow call order. Use the fixed-width integer types in the headers, NUL-terminated UTF-8 strings and zero-based indices.

## Entry point, lifetime and errors

Starting with product version 1.0.0, the Player C ABI preserves backward compatibility within each ABI major version on the same OS, CPU and calling convention. Earlier development builds may be incompatible even if the numbers match. When migrating, rebuild with headers and libraries from the stable release.

Call `vgm_get_player_api(major, minor)` with (1, 6) for the current table. Dynamic loaders use vgm_get_player_api_fn. A (1, 0) request returns minor 0 with the original prefix ending at last_error (248 bytes on supported 64-bit targets). Request (1, 1) for the prefix through volume and pitch (264 bytes), (1, 2) through pcm (272 bytes), (1, 3) through peaks (280 bytes), (1, 4) through open_with_opl4_rom (288 bytes), (1, 5) through format_info (296 bytes), or (1, 6) through nsf_mix (344 bytes). Other versions return NULL. Check the pointer, requested major and minor, and struct_size against the requested layout before use. Functions and callbacks use VGM_CALL (`__cdecl` on Windows). The read-only table lives until unload. Player and Plugin negotiate independently.

Allocate one opaque vgm_player per song and owner thread. Destroy all handles before unloading. Keep input strings and bytes alive through the call. Copy borrowed output strings before the next operation. Zero-initialize structs with the headers' default layout and set each input or output struct_size to sizeof its type. Undersized buffers, NULL required pointers, invalid states, indices or enum values generally give VGM_INVALID_ARGUMENT. Read outputs only on success.

| vgm_status | Meaning and action |
|---|---|
| VGM_OK (0) | Success. Enumerate warnings as needed. |
| VGM_INVALID_ARGUMENT (1) | Check malformed input, options, sizes and call order. |
| VGM_UNSUPPORTED (2) | Check version, command, core, capabilities and Voice support. |
| VGM_OVERFLOW (3) | Check length, volume, work limits and RIFF size. |
| VGM_OUT_OF_MEMORY (4) | Allocation failed. Destroy the handle and review input and limits. |
| VGM_CORE_ERROR (5) | Core, instrument or internal failure. Save diagnostics and destroy the handle. |
| VGM_SINK_ERROR (6) | WAV sink failure. Partial files are incomplete. |
| VGM_FAILED_INSTANCE (7) | Failed plugin instance or peak operations (enable, clear or read) after a render or seek failure. Recover before retrying. |

Exceptions never enter C. After a handle operation fails, read last_error before the next operation. For defaults, create, counts, warning and last_error itself, check the direct result. Failure during generation or playback may leave partial state. Always call destroy.

C++ `vgm::Player` checks version and size before creation and owns destruction. It supports move construction but no copying. Only destroy a moved-from object. Version mismatch throws std::runtime_error. Operation failures throw its subclass vgm::PlayerError. Use what() for text and diagnostic() for a copy whose message lives as long as the exception. PlayerError(vgm_player_diagnostic) copies the text, treating a null message as an empty string. Odd pull element counts and tap counts above UINT32_MAX throw std::invalid_argument. Never throw from callbacks.

## Function table

The C column omits `api->`. p denotes the handle and & caller-provided output. Except for counts and destroy, calls return vgm_status. C++ methods generally omit the handle and output parameters and return their values, or void for actions. Exceptions appear below.

| C call | C++ result or default | Behavior and requirements |
|---|---|---|
| `create(&p)` | `Player()` | Empty registry. Allocation failure leaves p NULL. |
| `destroy(p)` | `~Player()` | No return value. NULL allowed. The creating library frees the handle. |
| `defaults(&limits, &options)` | `limits() and options() return the respective structs` | One argument may be NULL. Both cannot be NULL. |
| `add_standard(p)` | `void` | Register built-ins once before open. Avoid duplicate registration. The available cores depend on the build. |
| `load(p, path)` | `void` | Execute a trusted native module by absolute path before open. Invalid versions or descriptors, duplicate IDs and disabled loading can cause failure. |
| `core_count(p)` | `uint64_t` | Total registered support entries. NULL gives zero. |
| `core(p, index, &core)` | `vgm_player_core` | index < core_count. One core can have several rows. |
| `probe(p, bytes, mode, limits)` | `probe(span<const uint8_t>, mode = VGM_PLAYER_COMPAT, limits = nullptr)` | Validate VGM/VGZ in memory. Since 1.5, also accepts uncompressed S98 V3 and a subset of V1. Since 1.6, also accepts KSS, HES, NSF v1, SPC, PSF1 (including MiniPSF), MDX, FMP and ZMD. One successful call. Use VGM_PLAYER_STRICT or VGM_PLAYER_COMPAT. NULL limits select defaults. Release input after return. |
| `format_info(p, &out)` | `format_info()` | Since 1.5. Copies `vgm_player_format_info` after probe. Set `struct_size`. Before probe, NULL or short output returns `VGM_INVALID_ARGUMENT`. `format` is `VGM_PLAYER_FORMAT_VGM` (1, includes VGZ) or `VGM_PLAYER_FORMAT_S98` (2). Player 1.6 adds `VGM_PLAYER_FORMAT_KSS` (3), `VGM_PLAYER_FORMAT_HES` (4), `VGM_PLAYER_FORMAT_NSF` (5), `VGM_PLAYER_FORMAT_SPC` (6), `VGM_PLAYER_FORMAT_MDX` (8), `VGM_PLAYER_FORMAT_FMP` (10), `VGM_PLAYER_FORMAT_ZMD` (11) and `VGM_PLAYER_FORMAT_PSF1` (7, standalone and MiniPSF with limited InitHeap, setjmp, HookEntryInt, ChangeClearPAD(0), ChangeClearPAD(1), ChangeClearRCnt(2,0), ChangeClearRCnt(3,0), ChangeClearRCnt(3,1) and A0/72 support with CD uninitialized, plus SYS(01h/02h) at an empty normal vector and SPU completion event registration and enabling). See [Player API](player-api.en.md) for startup workarounds in compatibility mode. `format_version` is packed VGM BCD, the numeric S98 revision, the raw byte after FMC for FMP, 0x20 or 0x30 for ZMD, zero for KSS, HES and MDX, 1 for NSF v1 and PSF1, or 30 for SPC v0.30. NSF song IDs start at zero. NSF supports any combination of the low six expansion bits. Probe rejects either high bit. Inspection and playlist resolution remain available when execution is disabled. `reserved` is zero. No borrowed fields. |
| `info(p, &info)` | `vgm_player_info` | After successful probe. Only open determines playability. |
| `chip(p, index, &chip)` | `vgm_player_chip` | index < info.chip_count. No core needed. |
| `volume(p, index, &volume)` | `volume(index)` → vgm_player_volume | Since 1.1. Same index as chip, after successful probe. No core or open required. |
| `choose(p, key, id, from_config)` | `choose(key, id, config = false)` | Before open, pass a nonempty ID. Use 0 for direct and 1 for configuration. Priority is direct instance, configured instance, direct chip, configured chip, automatic. No duplicate slots or automatic fallback for explicit mismatches. |
| `initial_gain(p, key, gain)` | `void` | Set or replace a finite nonnegative linear multiplier per instance before open. |
| `required_bank(p, &bank)` | `uint32_t` | After probe, registration and selection, identify the optional bank to override. Returns VGM_PLAYER_NO_BANK, VGM_PLAYER_YM2413 or VGM_PLAYER_VRC7. OPNA is separate. |
| `open(p, options)` | `open() or open(const vgm_player_options&)` | One success after probe. NULL uses defaults. Checks selection, instruments, rate and loop settings and copies required data. If all requested chips are skipped, returns VGM_UNSUPPORTED. Read warnings before retrying open. Songs with no requests are exempt. |
| `open_with_opl4_rom(p, options, rom, expected_crc32)` | `open(options, rom, expected_crc32 = std::nullopt)` | Since 1.4. Same lifecycle as `open`. Requires a successful `probe`. Borrows the [YMF278B ROM](yamaha.en.md) (`vgm_player_bytes`, C++ `std::span<const uint8_t>`) and expected CRC32 during the call. Pass NULL for default C options or to omit the CRC check. Wrong size, NULL ROM data, no YMF278B, an embedded 0x84 block or CRC mismatch returns `VGM_INVALID_ARGUMENT`. Even in compatibility mode, YMF278B cannot be skipped. No suitable core with `VGM_CAP_ROM` or a rejected ROM transfer returns `VGM_UNSUPPORTED`. |
| `warning_count(p)` | `uint64_t` | Song plus playback warnings. Zero for NULL or before parsing. |
| `warning(p, index, &diag)` | `vgm_player_diagnostic` | index < warning_count. Song warnings come first. |
| `last_error(p, &diag)` | `PlayerError::diagnostic()` | Returns query status. diag.status holds the previous operation's result. |

These calls do not require probe or open. Live PCM operations and all calls through the Voice Peak table require open.

| C call | C++ result or default | Behavior and requirements |
|---|---|---|
| `pcm(1, 0)` | `identify_copy`, `pcm_state`, `analyze_pcm` and others below | Since 1.2. Returns the borrowed PCM table or NULL for an unsupported version. |
| `peaks(1, 0)` | `peak_count`, `peak_info`, `enable_peaks`, `voice_peak`, `clear_peaks` | Since 1.3. Borrowed Voice Peak table or NULL for an unsupported version. |
| `pitch(p, &state, a4_hz, &out)` | `pitch(state, a4_hz = 440.0)` → vgm_player_pitch | Since 1.1. Convert a captured state to equal temperament without advancing playback. No probe or open required. |

After open succeeds, count one left/right sample pair as one frame for positions and lengths.

| C call | C++ result or default | Behavior and requirements |
|---|---|---|
| `position(p, &pos)` | `vgm_player_position` | Generated position. Track device consumption separately. |
| `pull(p, stereo, capacity_frames, &frames, taps, tap_count)` | `pull(span<float>, span<const vgm_player_tap> = {}) → size_t` | Positive capacity. Provide twice that many interleaved floats. C++ counts floats in the span. Frames returned never exceed capacity. Success with zero frames means end. NULL taps allowed with zero tap_count. |
| `seek(p, frame)` | `void` | Synchronous, with no cancellation. PSF1 and MiniPSF resume from an eligible snapshot when available. Otherwise replay starts at the beginning. Up to the end and at most INT64_MAX. KSS, HES, NSF, SPC and PSF1 also limit the target to 600 seconds from the start. Replay can be slow, especially for PSF1. Avoid seeking on the audio callback or UI thread. Out-of-range requests preserve position. Controls persist. |
| `seek_seconds(p, seconds)` | `void` | Seek to floor(seconds × rate). Seconds must be finite and nonnegative. |
| `track(p, index, &track)` | `vgm_player_track` | index < position.track_count. Only selected tracks appear. |
| `control(p, key, field, value)` | `void` | Finite nonnegative VGM_PLAYER_GAIN, or 0/1 for VGM_PLAYER_MUTE and VGM_PLAYER_SOLO. Unknown tracks fail. Multiple solos allowed. Mute wins. |
| `observe(p, fn, user)` | `observe(fn, user = nullptr)` → `void` | Set a synchronous observer or pass NULL fn to remove it. Includes seek replay. |
| `voice_count(p, key, &count)` | `uint32_t` | Voice count for this track. VGM_UNSUPPORTED if unavailable. |
| `voice(p, key, index, &voice)` | `vgm_player_voice` | index < voice_count. Use the returned id for control. |
| `voice_state(p, key, id, &state)` | `vgm_voice_state_v1` | Requires state support. When a voice list is available, both state and control return VGM_INVALID_ARGUMENT for unknown IDs and VGM_UNSUPPORTED for unsupported operations on known voices. Invalid states also fail. |
| `voice_control(p, key, id, field, value)` | `voice_control(key, id, field, bool)` | 0/1 for MUTE or SOLO. No per-voice GAIN. Solo requires mute support on every voice of the chip. |
| `write_wav(p, format, sink, user)` | `void` | Write finite remaining audio as RIFF in VGM_PLAYER_S16 (clamped) or VGM_PLAYER_F32 (preserves overs). Reports unbounded duration, unsupported formats, RIFF size overflow around 4 GiB and output errors. |

## Structures and callbacks

- MDX PCM8 uses VGM_PLAYER_PCM8 (0x102), instance 0. This Player-only key is not a plugin chip ID. Do not index a chip array with it.
- FMP uses the Player-only key VGM_PLAYER_PPZ8 (0x103), instance 0, for a named PPZ8 bank. Never use it as a plugin ID or array index.
- `vgm_player_key` contains chip (VGM_CHIP_*) and instance (0 or 1). Only choose accepts VGM_PLAYER_ALL_INSTANCES. SPC and PSF1 use VGM_PLAYER_S_DSP and VGM_PLAYER_SPU respectively, both with instance 0.
- `vgm_player_bytes` holds data and size in bytes. probe requires a valid pointer. Size zero omits optional instruments.
- `vgm_player_limits` defaults to 256 MiB each for input, decoded and banks, 1 MiB for gd3 and 2 GiB for memory. commands allows 16,000,000 commands, same_tick 1,000,000 and stream_writes 2^30 writes. Exceeding limits produces diagnostics. Seeking never resets cumulative session stream writes.
- `vgm_player_options` defaults to rate 48000 Hz (8000–192000 subject to core and SRC ratio). quality defaults to VGM_PLAYER_SINC. VGM_PLAYER_LINEAR is for testing. master_gain defaults to 1 and is fixed at open (see the [GUI example](player-guide.en.md) for live control). fade_seconds defaults to 0 and applies at the end. Both must be finite and nonnegative.
- loop_mode defaults to VGM_PLAYER_AUTO for song settings. VGM_PLAYER_REPEAT adds repeats (default 0) extra passes. VGM_PLAYER_UNBOUNDED requires a loop point. limit_ticks caps playback in 44100 Hz ticks, with 0 for no cap. Unbounded playback precludes end fades and WAV output.
- opll_melody and vrc7_melody take 120 bytes each, opll_rhythm 24 and opna_rhythm 8192. Alternatively, pass a 144-byte YM2413 opll_bank. All buffers default to empty. melody_mode defaults to 0 (check reference melody CRCs) and accepts 1 for custom 120-byte melodies. Supply OPNA data only for YM2608 songs. required_bank covers YM2413 and VRC7. For OPNA see the [chip query](player-guide.en.md). Set check_crc to 1 to check opna_crc32. Both default to 0. Fixed melody CRC checks are independent.
- `vgm_player_info` includes version (header BCD integer, 0x150 means 1.50 and 0x171 means 1.71), header declared_ticks / declared_loop, measured ticks / loop_ticks, chip_count and gd3[11]. On success all 11 fields are non-NULL UTF-8 strings, empty for absent tags or fields. Order is title, game, system and composer (English then Japanese for each), date, creator and notes.
- `vgm_player_chip` has key, variant, clock_hz and required_caps. `vgm_player_core` has chip, variant, external (1 for external), capabilities, id, version, revision and license. In core and track, core.version identifies the implementation. revision maps to Plugin upstream_revision (pinned upstream revision, possibly empty for original work). Built-in versions match core_version in the [matrix](core-matrix.csv) and are independent of product, ABI and upstream versions.
- `vgm_player_track` has key, core, clock_hz, required_caps, selection (DEFAULT, CLI_INSTANCE, CONFIG_INSTANCE, CLI_CHIP or CONFIG_CHIP prefixed by VGM_PLAYER_), channels (output buses), native Hz as rate_num / rate_den, gain, mute and solo.
- `vgm_player_position` gives rate, next frame, cumulative play_tick, song file_tick, completed_loops, fading, ended, track_count and peak since the last seek. When has_total is zero, total_frames is UINT64_MAX.
- `vgm_player_diagnostic` contains status and message. has_source validates offset (source position), tick and order. has_chip validates key and has_opcode validates opcode.
- `vgm_player_tap` has key, point (VGM_PLAYER_BEFORE or VGM_PLAYER_AFTER track controls), samples and capacity_frames at least as large as the pull request. Use disjoint master and tap buffers.
- `vgm_player_voice` has id, name, kind, group, capabilities, mute and solo. Check VGM_VOICE_INFO_MUTE and VGM_VOICE_INFO_STATE. [Support](player-api.en.md) varies by core.
- `vgm_voice_state_v1` contains time, kind and valid_fields. Bits ACTIVE, KEY_ON, FREQUENCY, PAN, INSTRUMENT, POSITION and LEVEL prefixed by VGM_VOICE_ validate active, key_on, frequency_hz, pan_mask, instrument, sample_position and level respectively. Never display unavailable fields as zero.
- `vgm_player_observer` returns void and takes (user, event). `vgm_player_event` carries time, file_tick, offset, source_tick, order, key, variant, stream (DAC origin) and replay (seek). Discard prior display state on reset when write and memory are both NULL. For CPU-generated writes, offset is UINT64_MAX when the input position is unknown. source_tick is the integer virtual tick at the write and order is the zero-based write sequence.
- `vgm_time_v1` uses tick and frac (2^-32 tick units). Divide ticks by 44100 for seconds. `vgm_write_v1` holds kind, port, address, value, width_bits and flags. `vgm_memory_v1` holds region_kind, region_id, flags, image_size, address, byte_count and bytes. Leave reserved fields untouched.
- `vgm_player_sink` returns vgm_status for (user, bytes, size in bytes). Return VGM_OK only for complete acceptance, otherwise failure. Both callbacks are synchronous and non-reentrant. Keep user alive during registration or the WAV call. Read borrowed data only inside the callback.

## File volume and built-in reference gains

Initialize vgm_player_volume.struct_size. The result contains only values. An invalid index, missing probe, short or null output or non-finite combined gain returns VGM_INVALID_ARGUMENT. Success returns VGM_OK.

- raw_modifier is byte 0x7C. modifier is the decoded exponent (0–192 unchanged, 193 maps to −64, higher values subtract 256). master = 2^(modifier / 32).
- main and ssg are linear file gains for the chip instance, initially 1. Each Extra Header entry uses its low 15 bits divided by 256. Absolute entries replace the gain and clear previous flags. Relative entries multiply it. main_mode and ssg_mode are VGM_VOLUME_DEFAULT (0), VGM_VOLUME_ABSOLUTE (1), VGM_VOLUME_RELATIVE (2), or both flags (3).
- effective_main = master × main. For YM2203, YM2608 and YM2610/B, has_ssg and builtin_ssg are 1. In strict mode effective_ssg = master × ssg. For chips without a separate SSG output, has_ssg, builtin_ssg and effective_ssg are zero. The paired file setting remains visible.
- Compatibility mode adjusts effective_ssg only for built-in YM2203 and YM2608. A zero SSG gain stays zero. If only the main gain is zero, multiply master × ssg by 0.25 for YM2203 or 0.5 for YM2608. Otherwise use effective_main × 0.25 for PC-98, unknown systems and FMP, or effective_main × 0.5 for PC-88 and other named systems. See [system detection](yamaha.en.md). The file gains and mode flags remain unchanged.
- These are reference gains before user controls. They exclude register levels, external core behavior, actual routing, fades and measured peaks. No core is selected.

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
| 12 | AY8910 | 0x104 | AY8914 | AY8914 | Yes |
| 12 | AY8910 | 0x111 | YM3439 | YM3439 | No |
| 12 | AY8910 | 0x112 | YMZ284 | YMZ284 | No |
| 12 | AY8910 | 0x113 | YMZ294 | YMZ294 | No |
| 13 | Game Boy | 0 | STANDARD | Game Boy | Yes |
| 14 | NES APU | 0 | STANDARD | NES APU | Yes |
| 14 | NES APU | 1 | NES_FDS | NES APU + FDS | Yes |
| 15 | MultiPCM | 0 | STANDARD | MultiPCM | Yes |
| 16 | uPD7759 | 0 | STANDARD | uPD7759 master | Yes |
| 16 | uPD7759 | 1 | UPD7759_SLAVE | uPD7759 slave | Yes |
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

Built-ins fill omitted parts with original MIT instruments. Follow required_bank and set only opll_melody for YM2413 or vrc7_melody for VRC7. Supply instruments 1–15 in order, 8 bytes each, 120 total. `melody_mode` defaults to `VGM_PLAYER_MELODY_REFERENCE` (0), which verifies explicitly supplied melodies against known CRCs. `VGM_PLAYER_MELODY_CUSTOM` (1) accepts custom melodies. C++ helpers `vgm::set_opll_melody(options, bytes)` and `vgm::set_vrc7_melody(options, bytes)` set the corresponding field and mode 1. Keep the data behind the `std::span<const uint8_t>` alive until open, open_program or open_entry returns. That call validates the input. Known tables for the opposite chip are rejected. Corruption in arbitrary tables cannot be detected.

YM2413 opll_bank takes 144 bytes, the first 120 custom melody and last 24 rhythm. It defaults to empty. When supplied, use melody_mode 0 and empty opll_melody, vrc7_melody and opll_rhythm. opna_rhythm can coexist.

YM2413 opll_rhythm is empty by default or 24 bytes in three groups of 8 for BD, HH/SD and TOM/CYM. Override rhythm alone if desired. VRC7 forbids rhythm. open copies all materials for both instances and seeks. Invalid chip, state, length, mandatory arguments or mode give VGM_INVALID_ARGUMENT. Unsupported extensions give VGM_UNSUPPORTED. Malformed extension tables or core rejection give VGM_CORE_ERROR. See last_error.

## Identifying a copied PCM sample

Since Player 1.2, the library returns a borrowed read-only table from `api->pcm(1, 0)`. Check the pointer, major, minor, struct_size and identify_copy. The function takes no Player handle and leaves last_error unchanged.

Call `identify_copy(format, samples, count, &key)` with the entire decoded mono int16_t array, its sample count and an initialized key.struct_size. In C++20 pass a span to `player.identify_copy(format, samples)`. The array is borrowed for the call. Formats are VGM_PCM_SIGNED_8, VGM_PCM_C140_COMPRESSED, VGM_PCM_ASIC219_MULAW, VGM_PCM_MULTIPCM_12, VGM_PLAYER_PCM_SPC_BRR (6) and VGM_PLAYER_PCM_PSX_ADPCM (7). The function takes caller-provided samples as supplied, without adjusting levels or detecting partial ranges.

Compare all five fields of vgm_player_sample_key: schema and decoder_version (both 1), format, sample_count and sha256 (32 bytes over signed 16-bit little-endian samples). Rate and physical address are excluded. Match analysis windows and loop conditions separately. Null pointers, empty arrays, unknown formats and short outputs return VGM_INVALID_ARGUMENT. Excessive byte lengths return VGM_OVERFLOW. The function may allocate memory, so keep it outside audio callbacks.

## PCM voices and relative pitch

For SPC and PSF1 (including MiniPSF), poll `pcm_state` after `pull`. These tracks have no register events for PCM notifications. With only these tracks, `observe_pcm` is unsupported. Polling can miss short notes. Older libraries may reject state queries.

- Speed is unavailable during pitch modulation or noise. Zero speed cannot determine pitch. POSITION is unavailable. Use `resolve_pcm` with a complete sample, a positive speed and an external definition or analysis result.
- Only non-looping samples that fit before the end of RAM qualify. Copies use the initial predictor history and include the final block before interpolation and envelope processing. Both origin and start are zero, and end equals length. Audible duration can differ. Noise, missing end markers, loops and writes to any overlapping 256-byte page after onset prevent copying and identification. Restoring the same bytes does not restore eligibility before retrigger.
- Even a partial copy decodes from the beginning. Prefer one full copy and run `identify_copy` and `analyze_pcm` outside the audio callback.

Call `api->pcm(1, 0)` on the `vgm_player_api_v1` table (Player ABI 1.2 or later) to obtain the `vgm_player_pcm_api_v1` table. The `vgm_player_pcm_observer` registered with `observe` receives user data, a state ticket and a `vgm_player_pcm_read` function. During the callback, call `read(ticket, offset, count, out)` to copy the requested range to your `int16_t` array. Playback operations run after open on the owner thread.

| C | C++20 | Meaning |
|---|---|---|
| state(p, key, id, &ticket) | pcm_state(key, id) | Initialize vgm_player_pcm_state.struct_size. state.voice.time includes core read-ahead. |
| copy(p, &ticket, offset, count, dst, capacity, &needed) | copy_samples(ticket, offset, dst) | Positive count in samples relative to origin. Short buffers return the required count and VGM_OVERFLOW without writing data. |
| identify(p, &ticket, &key) | identify(ticket) | Copy and hash the COMPLETE range. VGM_UNSUPPORTED for an unknown extent. |
| observe(p, fn, user) | observe_pcm(fn, user = nullptr) | Synchronous trigger and material notifications in operation order. NULL unregisters. VGM_UNSUPPORTED if no track qualifies. |
| analyze(&s, samples, count, &def) | analyze_pcm(s, samples) | Returns the key and representative pitch from a complete decoded int16_t copy. Supply s.length samples starting at origin. No handle required. |
| define_reference(&key, &s, hz, rate, &def) | define_reference(key, s, hz, rate) | Divide reference Hz by decoded samples per second. Source is VGM_PCM_REFERENCE. |
| define_cycles(&key, &s, cycles, &def) | define_cycles(key, s, cycles) | Supply externally estimated cycles per decoded sample. Source is VGM_PCM_EXTERNAL_ANALYSIS. |
| resolve(&key, &s, &def, a4, &out) | resolve_pcm(key, s, def, a4 = 440) | Returns frequency_hz as current speed times cycles_per_sample and preserves source. Outside MIDI 0–127 the call succeeds with has_note zero. Ignore note in that case. |
| relative(&current, speed, &reference, base, &out) | relative(current, speed, reference, base) | Matching keys give 12 × log2(speed / base) semitones, negative below the reference. Mismatched keys or rates that are not finite and positive return VGM_INVALID_ARGUMENT. No handle required. |

Keep the ticket unchanged and local to its live Player. Refresh after retrigger, material generation change or seek. Rate changes alone preserve it. In fn(user, &ticket, read), use only read(&ticket, offset, count, dst) with adequate storage. Never reenter the Player or throw. Callback arguments expire on return. Hash and analyze later. Seek replay suppresses notifications, so query again after seek. ROM/RAM writes and bank changes may notify even when bytes match.

analyze runs synchronously and retains no input. It identifies the entire copy and examines up to 4096 samples from the loop target if enabled, otherwise from onset. It never tiles short windows. Request analysis explicitly for likely single notes outside audio callbacks and notifications. Partial copies, unknown extents and invalid arguments return VGM_INVALID_ARGUMENT. Identification errors propagate.

- VGM_PCM_AUTOCORRELATION identifies a normalized autocorrelation estimate. analysis_version is 1. analysis_offset is relative to origin and analysis_count is the window length in samples. External definitions set all three fields to zero. The search covers periods of 8–512 samples with at least four cycles. Strong harmonics can cause octave errors. Chords and percussion can produce misleading notes.
- Successful built-in estimates set has_periodicity and report periodicity, the normalized correlation at the selected integer lag (0–1). Even a chord can approach 1. Pitch confidence remains unknown (has_confidence is zero). A rejected estimate has neither field valid.
- For external analysis, optionally set has_confidence = 1 and confidence to a finite value in [0,1] on the definition from define_cycles before resolve. Zero is valid. Leave both fields zero if unknown. External periodicity, confidence on a reference or built-in estimate, nonfinite and out-of-range values return VGM_INVALID_ARGUMENT. No automatic ranking uses confidence.
- No estimate is a normal VGM_OK result. When def.has_pitch is zero, ignore the cycle rate. Both has_frequency and has_note from resolve are zero. A valid frequency may fall outside MIDI. This is a representative estimate for the entire trigger, including positions outside the window. It gives neither instantaneous pitch nor a probability of correctness.
- For another trigger, pass a fresh key and state with the saved def to resolve. It scales by speed without analyzing again. Invalid algorithm versions or windows return VGM_INVALID_ARGUMENT. Discard stale estimates on mismatch.

Supply the key and s (ticket.state) from the same complete material on C140 variants, MultiPCM, SPC or PSF1. The vgm_player_pcm_definition value stores the key, relative start and loop offsets from origin, has_loop, source and cycles_per_sample. No registration or rereading occurs. A different key, relative onset, loop presence or enabled loop offset returns VGM_UNSUPPORTED. Invalid inputs including nonpositive or nonfinite frequencies, rates, cycles or quotients return VGM_INVALID_ARGUMENT. A zero or infinite product returns VGM_OVERFLOW. Use vgm_player_pcm_pitch only on success. C++ throws PlayerError on failure.

Check state.valid_fields. VGM_PCM_SPEED means decoded samples per second before MultiPCM pitch modulation. START, END and LOOP mark onset, exclusive end and loop target. RANGE allows copying. COMPLETE means length is known. When POSITION is valid, state.voice.sample_position is the integer cursor before the next update. On C140 variants origin is the earlier of onset and enabled loop target within the bank. MultiPCM starts at zero. Compare onset and loop relative to origin. Signed linear bytes are multiplied by 256. RF offsets start at the latched onset and cover at most one RAM traversal. Ranges containing 0xFF and whole-sample identification are unsupported on RF. Playback output is unchanged.

## Converting a base frequency to a note

In C, initialize struct_size on state and out and pass the A4 reference in Hz. Input is borrowed for this call. Missing VGM_VOICE_FREQUENCY, nonpositive or nonfinite frequency or A4, null pointers and short structures return VGM_INVALID_ARGUMENT. Round 69 + 12 × log2(f / A4) to the nearest integer with ties upward. A rounded value outside 0–127 returns VGM_OVERFLOW. On VGM_OK, vgm_player_pitch contains midi, name (C, C#, …, B in four inline bytes including NUL), octave (middle C is C4) and cents (positive for sharp, −50 on a tie). Use time from the original state.

## Voice Peak 1.0

`vgm_peak_info_v1.path` identifies the measurement point. `VGM_PEAK_DIRECT` (0) measures the voice output. `VGM_PEAK_DRY_ONLY` (1) measures only its direct signal, excluding shared effects.

Since Player 1.3, the library returns a borrowed vgm_player_peak_api_v1 via `api->peaks(1, 0)`. Unsupported versions return NULL. Check version, size and callbacks. Call after open, outside pull on the owner thread. In C pass the handle and track key first and initialize struct_size on output structures.

| Remaining C arguments | C++20 (key first) | Effect |
|---|---|---|
| count(&n) | peak_count() | Number of entries. Missing extension returns VGM_UNSUPPORTED |
| info(index, &info) | peak_info(index) | Zero-based index to vgm_peak_info_v1 with voice_id, borrowed name, path, bus_mask and channel_roles |
| enable(0 or 1) | enable_peaks(bool) | Initially off. Enabling twice preserves data. Disabling discards it |
| read(voice_id, &peak) | voice_peak(id) | Non-destructive vgm_voice_peak_v1 snapshot |
| clear() | clear_peaks() | Clear all voices of the track together without changing position or enable state |

The interval [begin, end) counts native frames since reset. Multiply by track.rate_den / track.rate_num for seconds. It includes lookahead and can lead device playback. Seek discards replay peaks. Loops keep accumulating. The VGM_PEAK_SKIPPED_FIRST flag indicates omission of an incomplete sample that could not be reconstructed.

State is VGM_PEAK_DISABLED, VGM_PEAK_EMPTY (no new frames), VGM_PEAK_UNAVAILABLE (inseparable) or VGM_PEAK_VALID. Use peak[i] only when its valid_mask bit is set. A valid zero is silence. Absolute maxima include voice volume and pan, precede shared clipping, DAC rounding, SRC and track controls, and may exceed one. Bus peaks need not sum to the master peak. Invalid arguments or IDs return VGM_INVALID_ARGUMENT. Invalid measurements return VGM_CORE_ERROR.

## Program input interface (since Player 1.6)

For SPC, chip(0) reports VGM_PLAYER_S_DSP (0x100), instance 0, clock 1024000 Hz. The 32 kHz stereo track(0) has an empty core ID. See [controls and limitations](player-api.en.md).

PSF1 uses VGM_PLAYER_SPU (0x101), instance 0, stereo at 44,100 Hz. The SPU (IDs 0–23) and S-DSP (IDs 0–7) support track controls and per-voice state, mute and solo.

KEY_ON indicates a held key. ACTIVE indicates a nonzero envelope, including release. Both continue updating while muted. PAN marks nonzero left and right routes. LEVEL is the S-DSP ENVX equivalent (0–127) or current SPU envelope (0–32767, invalid for negative manual writes). S-DSP INSTRUMENT reports the current SRCN. The state kind changes to NOISE when selected. Playback speed does not imply a frequency.

Stereo peaks measure the maximum absolute dry contribution divided by 32768 after voice mute and before master volume and effects (DRY_ONLY). They include lookahead. Muting preserves decoding, modulation and capture while stopping new sends. Existing effect tails remain, and changes to shared RAM writes may affect other processing.

Program inputs are KSS, HES, NSF v1, SPC, PSF1, MDX, FMP and ZMD. KSS execution requires the Z80 and an AY8910 core. HES requires the HuC6280 CPU and its PSG core. These calls require a successful probe of a supported program. The original open rejects programs. Set struct_size to sizeof the output structure in C. Wrong formats, short structures, invalid indices and invalid call order return VGM_INVALID_ARGUMENT. The C++ wrapper reports errors through PlayerError.

| C | Player method | Arguments and lifetime |
|---|---|---|
| nsf_mix(p, &out) | nsf_mix() | Copies vgm_player_nsf_mix after NSF probe without execution or registered cores. Returns VGM_INVALID_ARGUMENT before probe, for other formats or for a null or short output. See [NSF routing and gains](player-api.en.md). |
| program_info(p, &out) | program_info() | Copies vgm_player_program_info. first through last delimit the zero-based selector range. initial is the default. selected is the default before open and the chosen song afterwards. Use count only if has_count is set. resources counts all resources and missing counts those still needed |
| resource_name(p, i, &out) | resource_name(i) | For 0 ≤ i < resources, returns vgm_player_resource with a UTF-8 name borrowed until destruction and a supplied flag |
| add_resource(p, name, bytes) | add_resource(name, bytes) | Supply each declared name once before open. This includes external ZPD banks for ZMD, PVI banks for FMP and PDX banks for single-channel MDX or PCM8. Both C arguments are vgm_player_bytes. Exclude the name terminator. Names match exactly and data is copied. For MiniPSF query resources and missing again after each registration. No file discovery |
| open_program(p, options, program) | open_program(options, program = {}) | Reuses output options. In C, NULL selects defaults for options or omits all fields for program, a pointer to vgm_player_program_options. Setup failure allows retry with resources intact. Guest initialization runs during the first pull or replay on seek. Discard the Player on execution failure |

Zero-initialize program and set struct_size in C. Leave reserved zero. Combine VGM_PROGRAM_SONG, VGM_PROGRAM_DURATION and VGM_PROGRAM_FADE in fields to supply song, duration_ms and fade_ms respectively. Explicit zero is valid. Keep fade_seconds zero. Use another Player to change songs.

For MDX, FMP and ZMD, probe scans the score without waveform resources. program_info and song_info report VGM_TIME_MEASURED (5) for the duration. The player waits for all finite parts to finish and every looping part to complete two passes, then rounds up to milliseconds. It leaves intro_ms and loop_ms unset because parts may loop at different times. The extra fade defaults to five seconds, or zero with measured provenance when an MDX score fade completes. If measurement fails, the player reports a diagnostic and falls back to 180 seconds plus five seconds.

program_info reports duration_ms and fade_ms before applying limits. Each of duration_source and fade_source follows the precedence VGM_TIME_EXPLICIT, VGM_TIME_PLAYLIST, VGM_TIME_TAG or VGM_TIME_MEASURED, then VGM_TIME_DEFAULT (180 seconds and 5 seconds respectively, with warnings). VGM_PLAYER_UNBOUNDED sets unbounded and both sources become VGM_TIME_ABSENT. Omit explicit times in this mode. Repeat counts are unsupported. Applying limit_ticks last does not move the fade earlier. Check has_total in position for a finite length.

For the NSF NES APU:0 track, use voice_count, voice, voice_state, voice_control and Voice Peak. The enumeration index may differ from the voice ID. N163 keeps eight slots even when the active count changes. State timestamps reflect CPU lookahead. Peak intervals count delivered 96 kHz samples. See the [voice tables](player-api.en.md).

For NSF, volume(i) reports main and effective_main of 1 for NES APU:0 and 4 for each separate VRC7 or 5B track. All use VGM_VOLUME_DEFAULT for main_mode. Synchronous expansion gains are applied before summing. Do not reapply the nsf_mix() factors to the output.

For KSS, volume(i) corresponds to chip(i) and reports zero raw_modifier and modifier with master set to one. For KSSX with 16 extra bytes, signed byte v at 0x1C (PSG), 0x1D (SCC candidate) or 0x1E (FMPAC) sets main and effective_main to 2^(v/16) with main_mode VGM_VOLUME_ABSOLUTE. Other files in this format use unity by default. Initial gain and track controls remain separate.

## songs table (since Player 1.6)

songs(1, 0) returns a pointer to a read-only vgm_player_song_api_v1. Unsupported versions return NULL. In C set struct_size on outputs and optional diagnostics. All functions except destroy_playlist return vgm_status. Short structures, song queries before probe, conflicting or out-of-range selectors return VGM_INVALID_ARGUMENT. Unsupported formats return VGM_UNSUPPORTED. C++ throws PlayerError.

- catalog(p,out) returns vgm_player_catalog. song_at(p,index,out) and song_info(p,id,out) return vgm_player_song. Check VGM_SONG_* in valid_fields and each *_source (VGM_TIME_ABSENT, DEFAULT, TAG, EXPLICIT, PLAYLIST) to distinguish missing values from explicit zero. Title and artist use UTF-8. raw_type preserves the INFO type. INFO duration and fade use milliseconds with 0xffffffff for missing values. Titles use Shift_JIS variants or BOM-marked UTF-8.
- parse_playlist(bytes,encoding,out,diagnostic) accepts VGM_M3U or VGM_M3U8 and creates an independent list. Failure diagnostics give a one-based physical line (zero for the whole input), byte offset of its start and a static message. Use playlist_count(list,out) and playlist_entry(list,index,out) to obtain the count and vgm_playlist_entry. Check has_song for a selector. Call destroy_playlist(list) to release it. C++ offers Playlist::parse, size, entry and automatic cleanup.
- resolve(p,list,index,program,out) is for program inputs only and returns effective finite settings. Use NULL and zero without a list. open_entry(p,options,program,list,index) opens a selected KSS, HES, NSF, SPC or PSF1 entry. C++ uses resolve(&list,index,program) and open_entry(options,list,index,program). Omit program for defaults. External titles take priority. Duration and fade independently prefer explicit settings, playlist, internal tags and finally defaults (180000 / 5000 ms). Unlimited playback ignores metadata times.
- C borrows strings from their owner (Player or list). Copy combined results before destroying either owner. Release the list after successful open_entry if desired. C++ SongInfo and PlaylistEntry own their strings.
