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

`--vrc7-melody <file>` accepts only reference VRC7 melodies. Irrelevant reference melodies are ignored. Custom banks, combined banks and rhythm patches for the wrong chip are rejected. Explicit inputs cannot serve as outputs.

For either standard YM2413 core use `--opll-melody <file>` with `play` or `render`. Relative paths start in the working directory. The CLI reads the file only for standard YM2413. Read errors, lengths other than 120 bytes and CRC32 mismatches stop playback without reverting to built-in presets. Both `play` and `render` exit with code 2 for an incorrect bank size or an exceeded processing limit, and 4 if the file cannot be opened or the core rejects its CRC32. See [SDK and chip constraints](plugin-sdk.en.md).

### External YMF278B wave ROM

For a YMF278B song without an embedded 0x84 block, use `--opl4-rom <file>` with `play` or `render` to supply a 2 MiB ROM. Optionally add `--opl4-crc32 <hex>` to verify the whole file against eight hexadecimal digits. No ROM is bundled. See [Yamaha memory](yamaha.en.md).

For OPL4, an incorrect size or CRC, no YMF278B, an embedded ROM conflict or a CRC without a ROM path gives exit code 2. No compatible core or a rejected ROM transfer gives 3. Failure to open, measure or read the file gives 4.

## Generating audio with Player

[Open the song](player-guide.en.md) and pass an interleaved stereo float buffer to pull. Zero returned frames indicate the end. write_wav outputs from the current position to the end. CLI output overwrites existing files and can leave a partial file on failure.

## Output settings

Defaults are 48 kHz, s16, automatic loops (zero extra passes before adjustments) and no fade. Output rates range from 8 to 192 kHz. Native rates must be 1 kHz to 1 MHz, with a reduced numerator and denominator each fitting 32 bits. Supported layouts include mono, a stereo pair and separate FM/SSG/ADPCM outputs. Mono and separate buses feed both sides equally.

Processing advances by at most 256 ticks and checks output counts against time, callback sequence, capacity and finite values. Each chip retains its 44,100-tick remainder and fractional resampling phase. Equal rates bypass conversion. Otherwise libsamplerate SRC_SINC_MEDIUM_QUALITY uses lookahead to align time zero. The tail is zero-padded, flushed and trimmed to length. Test mode VGM_PLAYER_LINEAR interpolates input at n × native_rate / output_rate for output frame n, looking ahead one frame and holding the final native value without adding silence.

In the default compatibility mode, automatic selection can silence unsupported chips or ignore inseparable paired volumes with warnings. Explicit selection errors and corrupt files still fail. Each chip starts at unity gain. Mixing sums in double precision in chip and instance order and returns float32. Peaks above 1 remain unnormalized. s16 scales by 32768, rounds and saturates. f32 uses IEEE float and a fact chunk. Output exceeding the 32-bit RIFF length is rejected.

- Without `--loops`, Loop Modifier and Loop Base act on one initial pass. Explicit counts mean extra passes without adjustment. Infinite looping in the CLI requires a loop and positive `--limit` in seconds. Round the limit down to whole ticks. Total frames are floor(total ticks × output Hz / 44100).
- `--volume` is a nonnegative linear multiplier. Use 0 for silence, 0.65 for 65% amplitude, 1 for unity (default), or 1.5 for 150%. Set `vgm_player_options::master_gain` in C++. This affects the master and peak, leaving chip taps untouched. There is no automatic gain adjustment.
- `--fade` rounds seconds to the nearest frame count, capped at song length. The final section falls linearly from 1 to 0. A single fade frame is zero. Looping preserves cores, time and phase. Only the rendering side calls pull during CLI playback.

## Seeking

`seek(frame)` uses absolute output frames. `seek_seconds(s)` uses floor(seconds × Hz). Seeking to the end is valid. Negative seconds, nonfinite values and out-of-range positions leave the current position intact. Replaying from the beginning and discarding frames up to the target costs time proportional to the destination. Discard the player if reconstruction fails. `position().play_tick` is cumulative integer time. `position().file_tick` wraps at loops and reaches file end on natural completion.

## Device playback

Only CLI builds use miniaudio. Disable devices with `-DVGM_ENABLE_AUDIO=OFF`. Platform backends are WASAPI, CoreAudio and ALSA. Opening a device fails explicitly without a dummy fallback.

`play` accepts all `render` options except `-o` and `--format`, including volume, core, plugin, instrument and rhythm options. Press p to pause or resume, b/f to move back/forward five seconds, r to restart and q to stop. Confirm with Enter on Unix terminals. Each run opens stereo f32 at the requested rate. miniaudio handles device-rate conversion.

The CLI main thread renders blocks of up to 512 frames into an 8192-frame single-producer/single-consumer queue. Position counts frames accepted by the callback, including audio still delayed in the device. It does not measure acoustic output. The callback consumes the queue and fills gaps with zeros. Count callbacks with shortages only before the end. After EOS, supply silence for three callbacks to cover the default two periods plus a margin. Some hardware may need longer.

Stop and uninitialize the device to wait for callbacks. Pause retains queued audio. Seeking and stopping restore position and advance the generation. Resume reinitializes the device. Unexpected stops after hot-plug events report an error.

## T6W28 and compatibility mode

T6W28 appears as SN76489:0 and :1 in chip() and events, but as one SN76489:0 track for track(), gain, mute, solo and taps. Use `--core sn76489=mame.t6w28`. Selecting just one side or setting independent :1 gain is invalid. Ordinary dual PSGs stay independent.

Pass `--strict` to info, play or render for strict behavior. If every requested chip is skipped, Player open returns VGM_UNSUPPORTED. CLI play and render report warnings and exit with code 3 before creating a WAV or starting an audio device.

## Custom melodies

Use `vgmplay play song.vgz --custom-opll-melody my-ym2413.bin` or `vgmplay render song.vgz -o song.wav --custom-vrc7-melody my-vrc7.bin`. Specify at most one custom melody option and do not combine it with reference melody options. Reference patches can also be supplied manually. Provide 120 bytes for the target chip.

## YM2413 rhythm

Optional `--opll-rhythm drums.bin` takes 24 bytes in BD, HH/SD, TOM/CYM order. Unspecified parts use built-in presets. `--opll-bank ym2413.bin` replaces both melody and rhythm and excludes individual options. See [Player examples](player-guide.en.md).
