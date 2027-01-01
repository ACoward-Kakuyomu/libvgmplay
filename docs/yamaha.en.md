# Built-in Yamaha cores

[日本語](yamaha.md)

Each instance gets its own chip from the [pinned ymfm revision](https://github.com/aaronsgiles/ymfm/tree/7c14828549bcfc0fde5347aa32518eb25386d68b/src). See [VGM 1.71](https://github.com/vgmrips/vgmplay-legacy/blob/master/VGMPlay/vgmspec171.txt) for fields, commands and blocks. Offsets and opcodes are hexadecimal. For instance 2 add 50 to commands 54–5F. D0 uses port bit 7.

| Chip and core | Clock offset | Commands | Divisor | Output order |
|---|---|---|---:|---|
| YM2151 ymfm.opm | 30 | 54 | 64 | L R |
| YM2203 ymfm.opn | 44 | 55 | 12 | FM SSG-A B C |
| YM2608 ymfm.opna | 48 | 56 57 | 24 | Mixed L R, SSG |
| YM2610 ymfm.opnb / B ymfm.opnb-b | 4C | 58 59 | 144 | Mixed L R, SSG |
| YM3812 ymfm.opl2 | 50 | 5A | 72 | Mono |
| YM3526 ymfm.opl | 54 | 5B | 72 | Mono |
| Y8950 ymfm.y8950 | 58 | 5C | 72 | Mono |
| YMF262 ymfm.opl3 | 5C | 5E 5F | 288 | A B C D |
| YMF278B ymfm.opl4 | 60 | D0 | 768 | DO0 FM, DO1 PCM, DO2 mixed, each L R |

Single-port chips take REG and multi-port chips take PORT. For port p, write the address to 2p then data to 2p+1. Call generate once per sample and divide each bus by 32768. Mix mono, FM and SSG into both sides. OPL3 uses A+C and B+D. OPL4 sums corresponding sides. There is no automatic normalization.

OPN uses OPN_FIDELITY_MED for internal prescaler changes. YM2610 clock bit 31 distinguishes four FM channels from the six on the B variant. Timers and busy state use input clocks and advance at output boundaries. VGM writes do not wait for busy. Analog paths, cycle accuracy and dynamic clocks are outside the guarantee.

YM2608 accepts SSG flags 0–3 at 0x7B and always produces one SSG output regardless of Legacy Output and Single Output. YM2203 accepts only 0 and Legacy Output 1 at 0x7A and produces three independent voices. Neither advertises stereo mask 31.

Starting with core version 1.1.0, ymfm.opn and ymfm.opna restore the 1.0.0 SSG amplitude by removing the fixed attenuation added in 1.0.1. With `--strict`, the player uses the file gains directly. In default compatibility mode the built-in SSG gain is 25% of main for PC-98 and 50% for PC-88 and other named systems. A PC-98 designation in either VGM GD3 system field or the S98 V3 system tag takes precedence. Missing or unknown systems (including S98 V1) and FMP use 25%. The player does not infer the system from titles or clocks. These gains do not guarantee hardware amplitude ratios. Muted SSG stays silent. If the main gain is zero, the host preserves the previous SSG-only level by multiplying the file SSG gain by 0.25 for YM2203 or 0.5 for YM2608. Playback warns when the gain changes. External cores, FM, ADPCM, rhythm and YM2610/B are unaffected.

## YM2608 in S98

In both modes the player writes 0x9F to register 0x29 at initialization for the implicit V1 device and each V3 YM2608, enabling all six FM voices. Logged writes take precedence. Seeking restores the initial state and replays writes. Looping retains the current setting. Initialization is absent from the file event stream.

Starting with core version 1.2.1, the built-in ymfm.opna latches individual operator key releases so a key-on at the same timestamp can restart the note. It inserts no waits or PCM. External cores handle retriggers independently. VGM/VGZ initialization and key handling are unchanged.

In compatibility mode, S98 files with a 1 ms time unit receive a correction for brief volume spikes during patch changes. It applies when all four operators of an FM voice key off, all four SL/RR registers are set to 0xFF, all four total levels (TL) are written before a wait, and the full patch is loaded by the time all four operators key on 1 ms later. For each operator whose final TL after the wait gives greater attenuation, the player uses that value for the last TL write before the wait. The correction never crosses the loop point.

The player warns once per affected device. Register events report the corrected values at the original times. This can affect intentional short volume changes. Use `--strict` to keep the original TL values.

## Memory and playback

OPNA ROM 0 uses 81 (DELTA-T) and ROM 1 holds external rhythm data. YM2610 maps 82 and 83 to ROM 0 and 1. Y8950 maps 88 to ROM 0. In external record mode, YM2608 port 1 register 08 and Y8950 register 0F write ADPCM-B RAM even without a preceding data block. OPL4 maps 84 to ROM 0 and 87 to RAM 0, with RAM following ROM in a continuous address space. Arbitrary board banking is outside this model. Unwritten areas read as zero and later partial writes win. After reset, reload external rhythm data and any external OPL4 ROM, then replay song blocks in time order.

Strict mode rejects missing data when an external sample or waveform header is requested. Compatibility mode suppresses only the affected request and records the first command position per instance and region.

For YMF278B songs without embedded wave ROM, supply your own raw 2 MiB (2097152 byte) image. No ROM is bundled or discovered automatically.
Optional `--opl4-crc32` verifies the whole file against eight hexadecimal digits. Both modes reject a missing YMF278B chip, any embedded 0x84 block or a CRC mismatch. Dual instances receive identical ROM contents. RAM blocks (0x87) remain usable.

```sh
vgmplay play song.vgz --opl4-rom /path/to/wave.rom
vgmplay render song.vgz --opl4-rom /path/to/wave.rom --opl4-crc32 12345678 -o song.wav
vgmplay play song.vgz --opna-rhythm /path/to/rhythm.bin
vgmplay render song.vgm -o song.wav --opna-rhythm /path/to/rhythm.bin --opna-crc32 12345678
```

Since Player 1.4, pass the OPL4 wave ROM to `open(options, rom, expected_crc32)` in C++ or `open_with_opl4_rom` in C. CRC verification is optional. See the [Player reference](player-reference.en.md).

Replace the CRC with eight hexadecimal digits for your file. In C++ set `vgm_player_options::opna_rhythm` and, for validation, `check_crc=1` and `opna_crc32`. The 8192-byte image serves both instances. Hardware ROMs are excluded. Synthetic tests do not establish hardware timbre fidelity.
