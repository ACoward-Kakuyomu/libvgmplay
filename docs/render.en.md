# Playback and WAV output

[日本語](render.md)

See the [quick start](quickstart.en.md), [Player guide](player-guide.en.md) and [API reference](player-reference.en.md) for application development. The installed package includes the following CLI tools.

## Examples

```sh
vgmplay play song.vgz --volume 0.65 --rate 48000 --loops 2 --fade 5
vgmplay cores --chip sn76489 --json
vgmplay cores --chip ym2413 --json
vgmplay play song.vgz --opll-melody ./ym2413-melody.bin
vgmplay render dual-opll.vgm -o mixed.wav --core ym2413=ymfm.opll --core ym2413:1=emu2413
vgmplay plugin inspect /trusted/absolute/path/vgm_level.so --json
vgmplay render input.vgz -o result.wav --rate 96000 --format f32 --loops 1 --fade 2.5
vgmplay render dual.vgm -o result.wav --plugin /trusted/absolute/path/vgm_level.so --core sn76489:1=example.level
vgmplay render input.vgm -o bounded.wav --loops infinite --limit 60
```

`--plugin` and `plugin inspect` execute native code. Specify absolute paths to trusted files only. The loader does not search the working directory, PATH or the input directory. Validation provides no isolation. The C11 diagnostic examples example.level and example.inverted convert register values to signed constant levels. They are intended for testing.

`cores` accepts `--plugin`. Use `--core chip[:instance]=id` with instance 0 or 1. Selection order is CLI instance, configured instance, CLI chip, configured chip, then built-in registration order. For configuration choices set `from_config` to 1 in Player's choose call. External cores require explicit selection. An explicit failure stops playback. Failed automatic candidates appear in warnings. Duplicate IDs cause rejection of the whole module.

Standard YM2413 prefers `emu2413`. The dual-opll.vgm example uses `ymfm.opll` for instance 0 and `emu2413` for 1. Both use the same bank but levels and waveforms differ. VRC7 (YM2413 clock bit 31) uses six voices on `emu2413`. Both chips have original built-in presets. Neither searches the former file location.

Use `--opll-melody` for YM2413 and `--vrc7-melody` for VRC7. For VGM/VGZ these options ignore files for absent chips. Explicit inputs cannot serve as outputs.

Both `play` and `render` accept reference banks, bundled MIT presets and edited melodies. Relative paths start in the working directory. The CLI checks for 120 bytes and rejects the known reference bank for the opposite chip. It no longer requires a fixed CRC32 match and cannot detect arbitrary corruption. Errors stop playback. Incorrect size and exceeded processing limits give exit code 2. File I/O errors and wrong-chip rejection by the core give 4. See [SDK and chip constraints](plugin-sdk.en.md).

### External YMF278B wave ROM

For a YMF278B song without an embedded 0x84 block, use `--opl4-rom <file>` with `play` or `render` to supply a 2 MiB ROM. Optionally add `--opl4-crc32 <hex>` to verify the whole file against eight hexadecimal digits. No ROM is bundled. See [Yamaha memory](yamaha.en.md).

For OPL4, an incorrect size or CRC, no YMF278B, an embedded ROM conflict or a CRC without a ROM path gives exit code 2. No compatible core or a rejected ROM transfer gives 3. Failure to open, measure or read the file gives 4.

## Generating audio with Player

[Open the song](player-guide.en.md) and pass an interleaved stereo float buffer to pull. Zero returned frames indicate the end. write_wav outputs from the current position to the end. CLI output overwrites existing files and can leave a partial file on failure.

## Output settings

Defaults are 48 kHz, s16, automatic loops (zero extra passes before adjustments) and no fade. Output rates range from 8 to 192 kHz. Native rates must be 1 kHz to 1 MHz, with a reduced numerator and denominator each fitting 32 bits. Supported layouts include mono, a stereo pair and separate FM/SSG/ADPCM outputs. Mono and separate buses feed both sides equally.

Processing advances by at most 256 ticks and checks output counts against time, callback sequence, capacity and finite values. Each chip retains its 44,100-tick remainder and fractional resampling phase. Equal rates bypass conversion. Otherwise libsamplerate SRC_SINC_MEDIUM_QUALITY uses lookahead to align time zero. The tail is zero-padded, flushed and trimmed to length. Test mode VGM_PLAYER_LINEAR interpolates input at n × native_rate / output_rate for output frame n, looking ahead one frame and holding the final native value without adding silence.

In the default compatibility mode, automatic selection can silence unsupported chips or ignore inseparable paired volumes with warnings. Explicit selection errors and corrupt files still fail. Each chip starts at unity gain. Mixing sums in double precision in chip and instance order and returns float32. Peaks above 1 remain unnormalized. s16 scales by 32768, rounds and saturates. f32 uses IEEE float and a fact chunk. Output exceeding the 32-bit RIFF length is rejected.

- Without `--loops`, Loop Modifier and Loop Base act on one initial pass. Explicit counts mean extra passes without adjustment. Infinite looping in the CLI requires a loop and positive `--limit` in seconds. The CLI rounds decimal seconds down to whole ticks (0.35 seconds gives 15,435 ticks) and rejects limits below one tick. Total frames are floor(total ticks × output Hz / 44100). If you repeat `--format`, the last value applies.
- On Windows the CLI keeps file paths in UTF-16 and converts virtual names in `--resource` to UTF-8 for matching.
- `--volume` is a nonnegative linear multiplier. Use 0 for silence, 0.65 for 65% amplitude, 1 for unity (default), or 1.5 for 150%. Set `vgm_player_options::master_gain` in C++. This affects the master and peak, leaving chip taps untouched. There is no automatic gain adjustment.
- `--fade` rounds seconds to the nearest frame count, capped at song length. The final section falls linearly from 1 to 0. A single fade frame is zero. Looping preserves cores, time and phase. Only the rendering side calls pull during CLI playback.

## Seeking

`seek(frame)` uses absolute output frames. `seek_seconds(s)` uses floor(seconds × Hz). Seeking to the end is valid. Negative seconds, nonfinite values and out-of-range positions leave the current position intact. Replay starts at the beginning. For PSF1 and MiniPSF it can resume from the nearest available snapshot at or before the target, saved at four-second intervals within the same playback. Discard the player if reconstruction fails. `position().play_tick` is cumulative integer time. `position().file_tick` wraps at loops and reaches file end on natural completion.

## Device playback

Only CLI builds use miniaudio. Disable devices with `-DVGM_ENABLE_AUDIO=OFF`. Platform backends are WASAPI, CoreAudio and ALSA. Opening a device fails explicitly without a dummy fallback.

`play` accepts all `render` options except `-o` and `--format`, including volume, core, plugin, instrument and rhythm options. Press p to pause or resume, b/f to move back/forward five seconds, r to restart and q to stop. Confirm with Enter on Unix terminals. Each run opens stereo f32 at the requested rate. miniaudio handles device-rate conversion.

The CLI main thread renders blocks of up to 512 frames into an 8192-frame single-producer/single-consumer queue. Position counts frames accepted by the callback, including audio still delayed in the device. It does not measure acoustic output. The callback consumes the queue and fills gaps with zeros. Count callbacks with shortages only before the end. After EOS, supply silence for three callbacks to cover the default two periods plus a margin. Some hardware may need longer.

Stop and uninitialize the device to wait for callbacks. Pause retains queued audio. Seeking and stopping restore position and advance the generation. Resume reinitializes the device. Unexpected stops after hot-plug events report an error.

## T6W28 and compatibility mode

T6W28 appears as SN76489:0 and :1 in chip() and events, but as one SN76489:0 track for track(), gain, mute, solo and taps. Use `--core sn76489=mame.t6w28`. Selecting just one side or setting independent :1 gain is invalid. Ordinary dual PSGs stay independent.

Pass `--strict` to info, play or render for strict behavior. If every requested chip is skipped, Player open returns VGM_UNSUPPORTED. CLI play and render report warnings and exit with code 3 before creating a WAV or starting an audio device.

## Custom melodies

Use `vgmplay play song.vgz --opll-melody my-ym2413.bin` or `vgmplay render song.vgz -o song.wav --vrc7-melody my-vrc7.bin`. Specify each option at most once. The older aliases `--custom-opll-melody` and `--custom-vrc7-melody` still exclude other melody options and reject mismatched chips.

## YM2413 rhythm

Optional `--opll-rhythm drums.bin` takes 24 bytes in BD, HH/SD, TOM/CYM order. Unspecified parts use built-in presets. The 144-byte `--opll-bank ym2413.bin` replaces both melody and rhythm and excludes individual options. See [Player examples](player-guide.en.md).

## Program input options

Use `vgmplay info input.kss --json` to check the default song and file gains. Alongside psg_gain, info shows scc_candidate=true and scc_gain when SCC is possible, and fmpac_gain when declared. A candidate does not establish actual use. Run `vgmplay render input.kss --song 2 --duration 30 --fade 2 -o out.wav` for API selector 1. CLI numbers are API selectors plus one. Check default_song when the KSSX range starts above zero. Song selection, body duration and virtual resources are unavailable for VGM, VGZ and S98.

- info reports the default song, song count (JSON null if unknown), timing sources and missing resources. Repeat `--resource name file` for each resource with info, play or render. Files are never located automatically.
- For direct KSS playback and rendering, `--song 1` selects API song zero. For example, `--duration 1 --fade 0.5` requests one second of playback followed by a half-second fade. Use up to three decimal places. Omitted values use the selected row, then song tags, then defaults of 180 and 5 seconds respectively.
- With `--loops infinite`, omit duration and fade. A positive `--limit` is mandatory for render. Only play may continue indefinitely. Seeking past 600 seconds from the start warns and leaves playback running.

## Playlists

Put `input.kss::KSS,2,Stage,1:30,10-,5,2` in set.m3u8. Selector 2 corresponds to --song 3 on the file itself. The render example assumes FMPAC and a custom 120-byte melody bank. Omit the bank option for built-in patches.

```sh
vgmplay info input.kss --songs --json
vgmplay info set.m3u8 --json
vgmplay render set.m3u8 --song 1 --opll-melody my120.bin -o out.wav
vgmplay play set.m3u8 --song 1
```

- info never opens referenced files. Internal index and external playlist_index start at zero. A null count means unknown. number preserves the spelling and song_id is the selector. On a playlist --song selects one entry by one-based position, excluding blank lines and comments. Use relative files under the playlist directory. URLs and nested playlists are rejected.
- Use `--vrc7-melody` for VRC7 in NSF and `--opll-melody` for FMPAC in KSS. KSS, HES, NSF, SPC and PSF1 reject melody options for the wrong chip, including through playlists.
- `vgmplay info input.nsf` lists declared expansions, routing and base gains. With `--json`, nsf_mix.expansion_gain lists only declared devices by name. [Calibration](player-api.en.md) varies by device.
- `vgmplay info input.nsf --songs --json` reports the count and zero-based initial ID. `vgmplay render input.nsf --song 1 --duration 30 --fade 2 -o out.wav` selects ID 0.
- `vgmplay info input.hes --songs --json` reports the zero-based initial ID for HESM v0. Plain info displays a one-based default. `vgmplay render input.hes --song 1 --duration 30 --fade 2 -o out.wav` renders ID 0. `vgmplay play set.m3u --song 1` plays the first valid entry.
- M3U8 uses UTF-8. M3U uses Shift_JIS variants unless a UTF-8 BOM is present. Use LF or CRLF. Lines beginning with # including EXTINF are ignored. Fields are file::format, number, title, duration, loop, fade and repeat count. The extension supplies a missing format. File names cannot contain commas. Quoting is unsupported. Titles allow `\,` and `\\`. Omit trailing fields or leave empty slots between commas. An absent number selects the initial song. Decimal KSS numbers are direct. HES, NSF, SPC and PSF subtract one. Hexadecimal selectors are direct. Use `$00` for the single SPC or PSF song.
- Use seconds, minutes:seconds or hours:minutes:seconds with up to three fractional digits. Loop accepts a length, - for the entire duration or T- for the remainder after intro T. The latter two require duration. Loop and repeat are informational. Limits are 4 MiB input, 65536 lines, 64 KiB per line, 16 MiB decoded and 4096 UTF-8 bytes per string. One invalid row rejects the whole list.

## MDX / FMP / ZMD

For MDX, FMP and ZMD, info --json reports measured as duration_source when the player can scan the score. Playback waits for finite parts to end and each looping part to complete two passes. It adds a five-second fade unless an MDX score fade has already completed. Override either value with --duration or --fade. If measurement fails, the player reports a diagnostic and uses 180 seconds plus five seconds.

## PC-98 FMP / PVI

In compatibility mode, use --resource to supply a length-prefixed PVI1 bank for YM2608 ADPCM. Both song-defined and bank-indexed tones are supported.

If info lists YM2608 and PPZ8, provide each distinct name once. For example, use `vgmplay play song.ozi --resource A.PVI opna.pvi --resource B.PVI ppz.pvi` when the listed names are A.PVI and B.PVI.

Check the resources listed by info first. This example assumes the virtual name B.PVI. Supply a separate rhythm ROM if the song uses rhythm channels.

```sh
vgmplay info song.ovi --json
vgmplay play song.ovi --resource B.PVI bank.pvi --opna-rhythm rhythm.bin
vgmplay render song.ovi --resource B.PVI bank.pvi --opna-rhythm rhythm.bin -o song.wav
```

## Z-MUSIC / ZMD

Use info to check the version, devices and required bank. In this example the declared name is BANK.ZPD. Supply it exactly, followed by the local path. Omit --resource for FM-only songs without a declared bank and for embedded banks.

```sh
vgmplay info input.zmd --json
vgmplay play input.zmd --resource BANK.ZPD samples.zpd
vgmplay render input.zmd --resource BANK.ZPD samples.zpd -o output.wav
```

## MDX / PDX

By default, the player warns and treats notes before the first instrument selection in each FM part as rests of the same length. Use `--strict` to stop playback on such a note.

PCM8 mixes up to eight voices at unity gain unless the score sets their volume. The sum with FM can exceed full scale. If needed, lower the master gain, for example with `vgmplay play song.mdx --resource B B.pdx --volume 0.4`.

A score fade (E7 01) does not change playback duration. To hear the first four minutes without an additional player fade, use `--duration 240 --fade 0`.

Open the MDX file directly. The CLI song number is 1. In this example, info reports B as the bank name. Pass the declared name and local path separately. When the score contains no PCM notes and info lists no bank, omit --resource even if the header names a PDX file.

```sh
vgmplay info song.mdx --json
vgmplay render song.mdx --resource B B.pdx -o song.wav
```

## Standalone SPC v0.30

Use `vgmplay info song.spc --json` for device and timing, or add `--songs` for song metadata. Play with `vgmplay play song.spc`. To write 30 seconds plus a two-second fade, run `vgmplay render song.spc --duration 30 --fade 2 -o out.wav`. Only song 1 is available. Duration and fade each follow explicit options, playlist, xid6, ID666, then defaults (180 and 5 seconds).

Each 32 SPC700 cycles produce a stereo frame. Missing timer phases and echo history are approximated. DSP operations within a sample are not cycle accurate. RSN archives and external transfers are unsupported. Reads requiring the IPL ROM fail.

## PSF1 / MiniPSF

Use `vgmplay play song.psf` for a standalone file. For MiniPSF, supply each library explicitly by virtual name and local file. Use `::PSF` in playlists for .minipsf files.

```sh
vgmplay info song.minipsf --json
vgmplay render song.minipsf --resource lib/base.psflib base.psflib -o song.wav
```
