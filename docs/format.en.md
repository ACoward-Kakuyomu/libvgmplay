# File format, timing and info

[日本語](format.md)

See the [VGM specification](https://vgmrips.net/wiki/VGM_Specification) and [1.71 text](https://github.com/vgmrips/vgmplay-legacy/blob/master/VGMPlay/vgmspec171.txt) through version 1.71. Partial 1.72 support includes basic playback for Mikey, K007232, K005289, MSM5205, MSM5232, BSMT2000 PCM and ICS2115. Plugin SDK 1.0 includes their IDs. See [limitations](open-issues.en.md).

## Input boundaries

After a successful probe, [Player](player-reference.en.md) owns the decompressed data. Keep the input alive until probe returns. Relative offsets are little-endian, measured from the start of the field. Positions and opcodes below are hexadecimal.

| Offset | Interpretation |
|---|---|
| 04 | Declared EOF. Actual size bounds the file. A mismatch produces a warning. |
| 14 | Nonzero GD3 offset bounds commands. Check Gd3 signature, version 1.00, even length and 11 terminated UTF-16LE fields. |
| 1C | A nonzero loop offset must point to a command and leave at least one tick before the end. |
| 34 | Relative data offset from 1.50 onward. Earlier files start at absolute 40. Minimum header is 64 bytes. |
| BC | Extra Header from 1.70. Validate size, table offsets, counts and overlaps. Retain second clocks and volumes with instance, paired and relative flags. |

If both tables start at the same offset and no second chip is declared, compatibility mode accepts a valid, nonempty volume table and warns that it ignored the second clock pointer. Every entry must target instance 0 of a declared chip with reserved flag bits clear. Strict mode rejects this overlap.

1.00/1.01 share an FM field. Separate FM fields start in 1.10. The last clock field starts at 30 through 1.50, 74 in 1.51/1.60, B4 in 1.61/1.70, E0 in 1.71 and FC in 1.72. Treat ordinary header bytes overlapping data or the Extra Header as zero. IDs 05, 10, 11 and 1F do not use bit 30 for dual chips. Bit 31 is chip-specific. A command with no clock declaration yields a warning and a 0 Hz request. Core selection checks playback requirements later.

Default `vgm_player_limits` allow 256 MiB each for compressed and expanded inputs, 1 MiB for GD3, 256 MiB total banks/images/RAM, 16 million commands and one million at one timestamp. The default `stream_writes` limit is 2^30 DAC stream writes per session. The 2 GiB variable-data budget counts input, expanded data, old and new allocations during growth, command indexes, requests, diagnostics and strings. It does not cap process RSS. Commands are counted in advance for command regions of at least 4 MiB. Image accounting uses the maximum per type and instance. Bank ranges and destination state are checked during execution.

Compatibility mode warns and ignores all-zero UTF-16LE padding after the 11 GD3 fields and RF5C164 B1 addresses 09–FF. Strict mode rejects the padding and passes those B1 writes to the core.

## Command widths

Each version starts with 256 slots and enables the following commands cumulatively. Defined commands override reserved ranges. Sizes include the opcode.

| Version | Opcodes and total bytes |
|---|---|
| 1.00/1.01 | 00, 62, 63, 66 → 1. 4F, 50 → 2. 51–54, 61 → 3 |
| 1.10 | 70–7F → 1 |
| 1.50 | 67 → 7 plus declared length. 80–8F → 1. E0 → 5 |
| 1.51 | 30, 3F → 2. 55–5F, A0–B2 → 3. C0–C2, D0–D1 → 4 |
| 1.60 | 68 → 12. 90–95 → 5, 5, 6, 11, 2, 5 respectively |
| 1.61 | B3–BB → 3. C3–C4, D2–D4 → 4 |
| 1.70 | No additions |
| 1.71 | 31 → 2. BC–BF → 3. C5–C8, D5–D6 → 4. E1 → 5 |
| 1.72 | 32 → 2. 40–44 → 3. C9 → 4 |

Reserved lengths are 2 for 30–3F, 2 for 40–4E through 1.60 and 3 thereafter, 4 for C0–DF, and 5 for E0–FF. Strict mode rejects reserved commands. Compatibility mode skips them with warnings. Both stop on unknown lengths and treat 00 as a NOP with a warning. For 67 the payload excludes internal headers. Registration follows command index order.

1.72 retains partial ROMs 94–96, PROM writes C3 and MSM5205 flags D7. At F0, bit 31 selects MSM6585 and bit 30 selects dual chips. Neither contributes to frequency. Blocks 08 and 48 serve DAC streams with destinations set by 90. For command 68, types 08 and 88 fail in strict mode and are skipped with warnings in compatibility mode. Info marks IDs 2A–2F as implementation extensions (`implementation_extension` in JSON). Playback depends on core selection.

DAC stream command 0x93 length mode 0 repositions only the remainder of the current pass. Direction, phase and the original loop range are preserved. An offset of 0xFFFFFFFF leaves the cursor unchanged. Command 0x90 does not support SegaPCM, SCSP, X1-010, C352, K005289 or BSMT2000 as destinations because they require different write encodings. Direct commands are unaffected.

For VSU, K054539, C140, ES5503, ES5505/5506 and MSM5205, command 0x90 passes pp as the port and cc as the 8-bit address. The address does not include pp as a high byte. The built-in cores accept only port zero. A nonzero pp can pass probe but fails when the stream writes to the core.

## Timing

Player defaults to automatic looping. Repeats preserve source positions and order in notifications. At cumulative tick T, frame count is `floor(T × rate / 44100)`. Render up to the boundary before writing. At equal times process ordinary commands in file order, then streams in ascending ID order.

## CLI

`vgmplay info <file> [--json] [--strict]` defaults to compatibility mode and writes UTF-8 to stdout.

| JSON key | Meaning on success |
|---|---|
| version, playable | Version string and false. No cores are loaded. |
| ticks, declared_ticks, loop_ticks, declared_loop_ticks | Measured and declared integer ticks. Divide by 44100 for seconds. |
| gd3 | title, game, system, author and their _ja counterparts, date, creator, notes. Missing values are empty strings. |
| chips | Entries with id, name, instance, variant, clock_hz and caps. SDK IDs and capability bits, chip-specific variants. |
| raw_volume_modifier, volume_modifier, master_gain | Raw byte, decoded exponent and file multiplier when chips are present. |
| chips[].volume | Linear main and ssg gains, main_mode and ssg_mode (default, absolute, relative, absolute+relative), effective_main and has_ssg. Only when has_ssg is true, builtin_ssg (built-in factor), ssg_before_compat (gain before adjustment), ssg_adjusted (whether compatibility mode changed it), ssg_only_adjusted (whether the SSG-only adjustment applied with main muted) and effective_ssg (resulting reference gain). See [Player](player-reference.en.md) for the formulas. |
| unsupported | Empty on successful parsing. Core and data availability still matter. |
| warnings | offset and message |

Exit codes are 0 for successful parsing, 1 for arguments, 2 for malformed input or limits, 3 for unsupported features and 4 for I/O. Argument errors print usage to stderr. Other failures use stderr or, with JSON, stdout with error, offset and opcode when available. Numbers are decimal. I/O errors use offset 0.

## Diagnostics and skipped data

If a nonzero clock field contains only flags and resolves to 0 Hz, strict mode rejects it. Compatibility mode warns and preserves the chip request for core selection.

Both modes apply the following rules.

- Unknown data block and transfer types (0x67 and 0x68) are skipped with a warning after structural and length checks. The ambiguous bank 08 transfer described above is a separate case.
- DAC stream ID 0xFF stops all streams with 0x94. Other stream commands with that ID are ignored after length checks.
- Extra bytes after the declared GD3 region generate a warning. Padding inside that region follows the separate rule above.
- For VGM 1.50, the PSSJ-3 flags 0x05 are recognized only when the four bytes at 0x28 are `22 00 10 05`.

## OKIM6258 DAC streams

In compatibility mode the built-in core can briefly defer low-nibble decoding if data has not arrived. This requires a single DAC stream feeding port 0 register 01 at an 8 MHz chip clock. At 0x92 and stream start the byte rate must be 7813, 5208 or 3906 Hz for dividers 512, 768 or 1024 respectively. Mixing direct data writes, writing the clock, writing the divider during playback or reassigning the stream ID to another destination disables the adjustment.

At the internal rate of 176400 Hz the first wait after PLAY is capped at 69, 102 or 138 frames respectively. Subsequent limits are 0, 34 or 46 frames. A warning indicates that the adjustment is enabled. The core rereads the latch after the deadline. Use strict mode to preserve the original handling of intentional gaps and preloaded bytes.
