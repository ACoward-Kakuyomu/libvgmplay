# Known issues and limitations

[日本語](open-issues.md)

## Player distribution

Static builds use several archives. Linking another version of zlib or libsamplerate in the application can cause symbol collisions. Mixing versions is unsupported. See [deployment](distribution.en.md).

## Additional VGM 1.72 chips

- Mikey covers audio only. Timers follow the supplied clock, so pitch may differ from the pinned implementation outside 16 MHz.
- K007232 does not infer volume from board-specific external ports. Pitch high-byte divider bits 4–5 are unsupported.
- K005289 averages four clocks, changing high-frequency response. C3 supplies waveforms. Board analog circuits are excluded.
- MSM5205 starts silent, then normally repeats the latch. Above 1 MHz through 2 MHz it averages two clocks. For certain direct PC Engine logs, the default compatibility mode decodes on each DATA write. Logs expecting a FIFO may differ. MSM6585 is unsupported.
- MSM5232 fixes capacitance at 1 µF and approximates noise, pin mixing and external volume. External envelopes, 10–1A and 20–23 are unsupported. Built-in compatibility mode handles decay retriggers and pitch 5F.
- BSMT2000 supports PCM only. Both modes diagnose compressed voices because coefficient provenance and redistribution terms are unresolved. DSP timing and hardware waveforms remain unverified.
- ICS2115 shares its 8-bit envelope endpoint rule with other formats and uses a fixed rate, changing output. The bidirectional volume envelope reflects the value without flipping direction, as in the upstream implementation, and may stay near the endpoint. Hardware checks remain for 8-bit and μ-law loop interpolation, envelope reflection and pan. DRAM, DMA, MIDI and CPU interrupts are excluded.

The implicit destination for bank 08 and final specification status remain unconfirmed.

## PCM pitch estimation

Complete C140-family and MultiPCM samples qualify. RF5C68/164 lack a known end. The estimate represents the trigger based on at most 4096 samples and cannot track pitch changes. Strong harmonics can cause octave errors. Chords and percussion can have high periodicity. Prefer manual corrections and trusted external definitions. See the [example](player-api.en.md).

## Severity

**High.** External plugins run with host privileges. Explicitly select only trusted files. Check the host and module for compatible OS, CPU, calling convention and ABI.

**Medium.** Strict mode normally reports unsupported commands and variants. Missing setup and approximations can produce silence or audible differences without diagnostics. Hardware-identical output is not guaranteed.

## Playback and selection

| Area | Limit or action |
|---|---|
| SN76489 and PSSJ-3 | See [standard adapters](plugin-sdk.en.md) for feedback, width and flags. NCR8496 circuitry is partial. T6W28 requires 6/16/0. |
| Transfers | 67/68, 80–8F, E0 and 90–95 are supported. See [timing](format.en.md) for ties. |
| Core selection | Specify external cores explicitly. An explicit failure stops selection. See [selection](render.en.md). |
| YM2413 and VRC7 | Original MIT presets differ from hardware. Custom banks lack chip metadata. Length cannot detect every mix-up or corruption. See [patches](player-guide.en.md). Only emu2413 supports VRC7. |
| Output | Band-limited SRC is the default. YM3438 has dedicated DAC handling. |
| Voice and duration | Twenty-five cores expose [Voice](player-api.en.md) state. Four also support muting. Base Hz can differ from measured pitch. OPL and OPLL percussion use three groups. Account for buffered audio and NES filter history. Cumulative DAC stream limits apply even to unlimited playback. |

## Chip-specific behavior

- **OKI.** The Extra Header second clock sets the initial value. Only OKIM6258 and OKIM6295 support VGM_CAP_RUNTIME_CLOCK. The 6258 always decodes four bits regardless of bit 2. Three-bit audio may sound wrong. Recording is unsupported. Only compatibility mode counts and ignores unknown B7 17 writes. For direct-only fixed 8 MHz / 512 input it can delay rereading by up to 23 internal frames and extend intentional pauses. For a single matching 8 MHz DAC stream it waits up to three byte periods for the first byte after PLAY and up to one during slower playback. See [conditions](format.en.md). The 6295 implements NMK112 pages and split tables. Equal in-range start and end addresses continue silently only for volume codes 9–15.
- **Yamaha and AY.** See [nine Yamaha IDs](yamaha.en.md). OPL4 requires contiguous ROM and RAM. External wave ROMs must be 2 MiB and are not bundled. YM2203 lacks Single Output and stereo masks. YM2608 supports Single Output and requires a separate 8192-byte rhythm ROM for percussion. Without it, the default compatibility mode skips only those triggers. emu2149 supports AY8910, YM2149 and AY8914. Hardware-order AY8914 addresses, other variants and special output circuits are excluded.
- **RF5C and Sega.** Only compatibility mode warns and skips RF5C68 B0 38–3A. RF5C CPU reads and interrupts and discrete SegaPCM are excluded. 32X PWM averages over 128 clocks and omits analog circuitry and SH-2 interrupts.
- **DMG.** Power starts off. Logs omitting NR52 power-on may be silent. CGB and AGB are excluded.
- **SCC and SCC+.** Mono, no CPU reads. Both modes double 1,789,772 and 1,789,773 Hz internally, including intentional low-clock settings.
- **YMZ280B.** ROM playback and DSP disable settings work. External RAM writes, DSP enable/data and CPU interrupts are unsupported.
- **MultiPCM.** Compatibility mode warns and corrects exactly 8 MHz to 10 MHz. Use strict mode for intentional 8 MHz. C3 uses 64 KiB units.
- **uPD7759.** Slave data is due 21 clocks after DRQ or at the next consumption, whichever is earlier.
- **K054539.** Compatibility mode warns and corrects exactly 48000 Hz to 18432000 Hz. Strict mode keeps the original value. Reverb delay follows the pinned implementation. Accuracy is unverified. CPU reads, timer interrupts and external analog input are excluded.
- **HuC6280.** Four-clock averaging changes treble response.
- **POKEY.** Missing SKCTL writes may produce silence or a constant in strict mode. Compatibility mode warns and initializes affected chips to 0x03.
- **SAA1099.** Only zero writes to 0x1D–0x1F are accepted. Addresses from 0x20 are rejected.
- **C352, GA20 and K053260.** Strict mode diagnoses a zero C352 divider. GA20 ends only on zero data. K053260 allows declarations above 2 MiB but rejects transfers beyond the 21-bit bus.
- **C140.** The older compressed audio approximation changes amplitude and tone. At 8 MHz use /374 on System 2 and 21 and an estimated /187 on ASIC219. Divide by 576 at 12.288 MHz only on System 2 and 21, and at 25.4016 MHz only on ASIC219.
- **NES APU.** 1.6–1.9 MHz input, 96 kHz mono. CPU stalls, IRQ wiring, expansions other than FDS and hardware analog levels are unverified or excluded. Missing DMC RAM is diagnosed on read.
- **WonderSwan.** At 0x91, headphone bit 3 wins. Bit 0 alone enables the speaker. Neither means silence. Output stays unipolar. Physical speaker response, Hyper Voice and audio DMA are excluded.
- **VSU.** Corrections follow published hardware observations. Waveforms and power-up phase remain unverified.
- **YMF271.** PFM and alternating loops are diagnosed. Register RAM priority, detune and related behavior remain unverified on hardware.
- **SCSP.** Fixed-seed approximate noise. Internal DMA execution is diagnosed. External digital input is zero. No hardware comparison.
- **ES5503.** One, two, four or eight outputs. Holds the last value between updates. No external IRQ output.
- **ES5505 and ES5506.** Up to four and six pairs respectively. External banks and ROM follow VGMPlay Legacy. No hardware or real-log comparison.
- **QSound HLE.** PCM only. Original pan and FIR approximations affect placement and timbre. ADPCM starts and DSP ROM references are diagnosed. Both modes interpret 4 MHz as 60 MHz.
