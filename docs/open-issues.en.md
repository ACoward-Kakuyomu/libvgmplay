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

Complete C140-family and MultiPCM samples qualify, as do complete, non-looping SPC (BRR) and PSF1 (ADPCM) samples. RF5C68/164 lack a known end. The estimate represents the trigger based on at most 4096 samples and cannot track pitch changes. Strong harmonics can cause octave errors. Chords and percussion can have high periodicity. Prefer manual corrections and trusted external definitions. See the [example](player-api.en.md).

For SPC and PSF1, sample identification excludes samples that wrap around RAM or share a 256-byte page with a write after the trigger. Short voices may end between polls.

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
| Voice and duration | Twenty-five cores expose [Voice](player-api.en.md) state. Seven also support muting. The NSF, SPC and PSF1 synchronous tracks also expose voice state, peaks and muting. Base Hz can differ from measured pitch. OPL and OPLL percussion use three groups. Account for buffered audio and NES filter history. Cumulative DAC stream limits apply even to unlimited playback. |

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

## KSS

MSX PSG, SCC, SCC+ and FMPAC are supported. SEGA mode, MSX-AUDIO and full cartridge circuitry are outside the supported subset. Song numbers may be silent when the count is unknown. KSSX INFO follows an unofficial convention. Both modes warn and discard malformed metadata.

## NSF

NSF v1 playback supports the internal APU with any combination of VRC6, VRC7, FDS, MMC5, N163 and Sunsoft 5B. Writes to declared sound ports take precedence over FDS RAM. Only when FDS banking is active do $5FF6 and $5FF7 become dedicated bank selectors, limiting MMC5 RAM to $5FF5. FDS reloads the original data into RAM on bank selection. Writes do not propagate to other windows mapped to the same page. Envelope timing while the waveform is halted has not been verified on hardware. In both modes playback fails if a PLAY call does not return within one emulated second. MMC5 uses the NSF bank mapping. Writes to $5115 leave it unchanged. The length and envelope update interval of 7424 CPU cycles is an estimate. N163 switches voices every 15 CPU cycles, which can produce an audible high tone with many voices. Its gain is the same for all boards. Other expansions, NSF2 and NSFe are unsupported. Since info never executes the CPU, unsupported writes or reads from missing memory can fail during playback. See [program support](player-api.en.md).

## FMP

Supports PC-98 FMC formats 1–3 and PVI2. Length-prefixed PVI1 supports both song-defined and bank-indexed tones for YM2608 in compatibility mode only. PPZ8 supports ordinary playback and explicit extended PDZF with named PVI2 banks and linear interpolation. PZI, the four-operand SSG 63h command, PLAY6, FMP7, Z8X playback, external display commands and driver-controlled loop fades are unsupported. Hardware equivalence has not been verified.

## Z-MUSIC (ZMD)

Playback covers a subset of compiled Ver.2 and Ver.3 tracks with internal FM and one hardware ADPCM channel. Ver.3 support has only been tested with synthetic inputs. External banks must be ZPD. Ver.3 can embed legacy or new ZPD and standard PDX. New ZPD entries must use ordinary one-shot ADPCM. MIDI, PCM8, MPCM, multiple PCM tracks, arbitrary loops within samples and ZMS compilation are unsupported. Both modes reject unsupported playback requirements.

## MDX

The FM pitch LFO (EC) supports waveforms 0–7. Waveform 3 advances the random sequence without changing pitch when the low byte of the depth is zero. Waveform 7 does so at every depth. Amplitude LFO (EB) waveforms 3 and above are unsupported. Values 80h and 81h disable and resume modulation.

In PCM8 parts, both compatibility and strict modes read the amplitude LFO settings EB 00 and EB 02 without modulating the volume. EB 01 and EB 81 remain unsupported in PCM8 parts, as does EB 00 in single-channel ADPCM parts.

When no PCM8 part uses FD and bank 0 contains only zeros, compatibility mode selects a later bank with a warning only if exactly one contains all referenced samples. Strict mode never infers a bank.

MDX accepts one PDX file. PCM8 with nonzero FD selections or an inferred initial bank supports up to 256 banks of 96 entries each. An attack on a missing bank fails. Otherwise, the standard index has 96 entries and compatibility mode also accepts validated shorter indexes. In single-channel compatibility mode, notes pointing to empty slots (zero offset and length) or beyond a shortened index become rests if the score also references a valid sample. In compatibility mode, PCM8 suppresses attacks on empty slots within the index and warns once. Single-bank scores must also reference a valid sample. Both modes reject PCM8 references beyond a shortened index. For a shortened index, compatibility mode also accepts a single trailing zero byte if the last waveform ends at an odd offset. PCM8 requires 16 parts with E8 at the start of A or P. Both modes also allow one E8 at the start of each other part. An E8 anywhere else, including a second consecutive E8, is rejected. PCM8 supports 32-bit sample length fields (up to 16,777,215 bytes per sample for multi-bank indexes), ADPCM (ED 00–04), 16-bit PCM (ED 05) and pan FC 0–3. ED 05 requires 15,625 Hz mono data with an even byte length. Compressed input is limited to external X68000 LZX 0.42 PDX banks with a 164-byte prefix and a trailer of 187 bytes if the end token finishes at an odd offset, or 188 bytes at an even offset. The player decompresses them on registration. PCM8 volume commands FB (set), FA (decrease) and F9 (increase) take effect on the next new note. Tied notes retain their gain. The E7 01 score fade affects all parts, including held FM notes. PCM8 and single-channel ADPCM apply changes on new notes. When the score fade stops all voices, its completion marks the measured end and the extra fade defaults to zero. Compressed MDX files and M3U selection are unsupported. A single trailing FF after the instrument table produces a warning in compatibility mode and an error in strict mode. Stepped FM volume is approximate.

## PSF1

A manual signed 16-bit write to SPU ADSRVOL affects the next sample. The envelope then returns to its normal nonnegative range. Negative level duration and update timing are approximate. A timer set to reset on a target of zero may never raise an interrupt.

MiniPSF requires explicit registration of all libraries. Successful composition does not guarantee playback. Apart from the compatibility workarounds below, BIOS support covers only InitHeap range registration, direct setjmp returns, HookEntryInt registration, ChangeClearPAD(0), ChangeClearPAD(1), ChangeClearRCnt(2,0), ChangeClearRCnt(3,0), ChangeClearRCnt(3,1), A0/72 with CD uninitialized and SYS(01h/02h). SPU completion events can be registered, enabled and signaled. `WaitEvent` supports immediate returns for ready or disabled slots only. `TestEvent` consumes a pending notification or returns 0 for a busy or disabled slot. Blocking waits are unsupported. Halfword writes to ENDX0/1 are ignored. Hardware side effects are unverified. DEV4 stores 32-bit settings without changing bus width, timing or window size. An empty normal exception vector supports SYS(01h/02h) outside branch delay slots and a single dispatch to the registered hook for VBlank, DMA4 completion or both together. B0/17 returns from that hook. One timer 2 callback is supported. With a registered but disabled callback, isolated IRQ6 is acknowledged automatically by default. Manual acknowledgement routes it to the hook, as does an unregistered timer. A registered but disabled timer 2 event does not support simultaneous IRQ6 and other requests. With no timer 2 event registered and guest acknowledgement selected for both sources, simultaneous IRQ6 and VBlank alone (0x41) go to the registered hook together. With a registered hook and automatic timer acknowledgement, an enabled timer 2 callback runs before a simultaneous VBlank (0x41), DMA4 completion (0x48), or both (0x49). The guest must acknowledge VBlank whenever it is part of the request. DisableEvent supports only the registered timer 2 handle. Other IRQ sources and nested exceptions are unsupported. Other calls including ChangeClearPAD values outside 0 and 1 and other ChangeClearRCnt argument pairs, unsupported devices and volume sweeps stop execution. Reverb filtering and interrupt timing may differ from hardware.

ChangeClearRCnt(3,1) stores the VBlank flag. Playback stops if an empty normal exception vector requires automatic VBlank acknowledgement. Compatibility mode recognizes one driver pattern that passes both master volume values (0x007F) as output addresses. With an empty normal exception vector, it skips the invalid left and right halfword stores once each and issues one warning. Strict mode retains the address exception. Other unaligned stores receive no such workaround.

In PSF1 compatibility mode, the player warns when it applies a startup workaround. Two specific instruction sequences compare a newly loaded zero in the following branch. One startup loop that patches 27 words also forwards a load to the next XOR and keeps the taken branch when its delay slot contains a jump. The matching generated call to SetMem returns without changing memory. General SetMem calls remain unsupported. Other loads retain their normal delay. Byte reads of the two ADSR settings per SPU voice select the corresponding byte of the little-endian register. CD-ROM support is limited to idle initialization. COMMON_DELAY retains 0x1325 without changing bus timing. During consecutive zero writes from the start of the SPU register file, transfers are unavailable while transfer control is zero, until the driver restores 4. BIOS `strcat` only accepts an empty source. A read-only `open` for `sim:` returns −1 without opening a host file. Strict mode applies none of these workarounds.

During an interrupt, a specific driver instruction sequence can call address zero through table index 75. When the arguments and table entry match and addresses 0 through 0x9F contain only zeros, compatibility mode issues a warning and skips that call. The delay slot still runs, but the intended controller effect may be lost. Strict mode stops and reports the calling PC and index.

## SPC

Standalone SPC v0.30 snapshots omit interpolation history, envelope state and timer phases. Playback may differ especially near the start. IPL ROM, external CPU transfers and RSN archives are unsupported.

## HES

HESM v0 supports the internal PSG. VBlank uses a fixed NTSC approximation without video rendering or variable scan timing. Both modes assume that the high byte of VDC status reads as zero. The player supplies no System Card, CD-ROM² ADPCM or external media. Fetching code from absent ROM or accessing unsupported I/O fails during playback. The song count is unknown and some selectable IDs may be silent.
