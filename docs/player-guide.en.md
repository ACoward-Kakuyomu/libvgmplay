# Integrating Player into an application

[日本語](player-guide.md)

Use the [quick start](quickstart.en.md) working directory and demo.vgm. See `runtime/share/libvgmplay/examples/guide/main.cpp` for the implementation. The neighboring player/play.c shows C11 setup and cleanup for small files and compares the first 800 frames. Use guide for full songs.

## Read a file and save a WAV

```sh
./guide-shared/guide wav demo.vgm tail.wav --seek 24000
./guide-static/guide wav demo.vgm twice.wav --loops 1
```

At 48 kHz the first command skips half a second and saves 24,000 frames. The second adds one loop for 96,000 frames. `--seek` counts output frames. Omit `--loops` to follow header settings. Supply VGM or gzip-compressed VGZ regardless of filename extension.

1. Read at most limits().input bytes and probe. For inspection alone you can already call info(), chip(i) and warning(i).
2. Register built-ins with add_standard(). To select ymfm explicitly for standard YM2413 instance 0 call `player.choose({VGM_CHIP_YM2413, 0}, "ymfm.opll")` before querying patches. Explicit selection never falls back.
3. Adjust options() and open. To specify extra loops set loop_mode to VGM_PLAYER_REPEAT and set repeats. fade_seconds fits inside the duration. For unlimited playback choose VGM_PLAYER_UNBOUNDED on a song with a loop point and keep pulling. Set limit_ticks to bound WAV export.
4. After seeking, write synchronous write_wav chunks unchanged in order. The example produces float32 WAV with a header. Choose VGM_PLAYER_S16 for signed 16-bit samples. The example refuses to overwrite files. Discard incomplete output on failure and check available storage.

## Devices, pause and seek

```sh
./runtime/bin/vgmplay play demo.vgm --loops 59 --volume 0.25
```

Try p to pause/resume, f and b to jump five seconds forward or back, r to restart and q to quit during about a minute of playback. Press Enter on Unix. Device latency separates the generated position from what you hear.

playback.hpp implements the application queue and control loop. device.cpp shows the CLI's miniaudio connection. Exclude it from the guide build because the runtime omits miniaudio.h. Connect DemoDevice's three operations to your own audio API.

| Operation | Implementation |
|---|---|
| start(queue, rate) | Prefill on the producer thread, save the starting generation and start. Ignore repeated calls during playback. |
| poll() | Read commands on the producer. Return 0 if none. Never block the audio thread. |
| stop() | Stop the device and wait for callbacks to finish, including during destruction and error handling. |

Give the callback stereo float32 output and call `queue.read({output, 2 * size_t(frames)}, generation)`. Keep Player, plugins, file I/O and allocation out of the callback. Missing samples become zero. Confine Player operations to one rendering thread and send copies to the GUI.

Pause stops the device while preserving queued PCM. For seeking, stop first, move relative to the consumed position, discard the old queue and restart with a new generation. PSF1 and MiniPSF can reuse snapshots within the same playback. A first seek to a distant position or a seek with an observer attached can take time.

```sh
./guide-shared/guide transport demo.vgm
```

transport uses a simulated reader on the same control loop to pause, resume and rewind automatically. Expect identical initial and post-rewind blocks, 48,000 consumed frames and zero gaps. It makes no sound. Use play above to measure device latency and load.

## Monitor tracks and voices

`./guide-shared/guide names` lists standard registrations by decimal chip ID, decimal variant, display name and core ID. See chip_names.hpp and the [48-ID reference](player-reference.en.md).

```sh
./guide-shared/guide monitor demo.vgm --seek 24000
```

monitor uses the first selected track and renders at most 512 frames per block. For all tracks use track(i).key over position().track_count. chip(i) describes original requests, possibly including skipped chips.

- `voice peak 0 bus 0` is the peak for voice ID 0 on native output bus 0. The monitor queries [Voice Peak](player-reference.en.md#voice-peak-10) independently of Voice, reads all voices after each pull, then clears once. It prints the maximum across valid windows for each bus. Missing data is not silence. Measurements include lookahead before track controls and can change while the track is muted. The separate `track peak` comes from the stereo tap after track gain and mute.
- Allocate two floats per requested frame per track, separate from the master. Read only returned frames. VGM_PLAYER_BEFORE and VGM_PLAYER_AFTER select points before and after user controls. Neither includes master gain or fade.
- The example uses half gain, mutes after block one and unmutes after block three. Changes interpolate over about 5 ms. Host gain, mute and solo work across all 48 IDs.
- Check [Voice support](player-api.en.md). An enumeration index can differ from voice_id. After the first pull the example reports positive valid base Hz and core time for voices with STATE. It passes that same state to Player 1.1 pitch to display the note, MIDI number and cents. The first demo.vgm note is C4 (MIDI 60). Playback continues outside the MIDI range.
- Base Hz alone does not indicate a sounding note. For a keyboard, check ACTIVE and KEY_ON only when each is valid. Release can continue after key-off. The example mutes the first unmuted voice supporting MUTE after block 5 and restores it after block 7. It leaves read-only voices alone. Track PCM remains available without Voice.
- observe delivers synchronous notifications. Reset clears accumulated data. Copy register addresses and values. stream marks DAC stream writes and replay marks seek reconstruction. Exclude replay for playback-only counts. Events count all tracks, peak covers the selected track. Never reenter Player. Allow for lookahead and consumption when updating displays after seeking.

## GUI controls

Send requests to the rendering thread that owns Player. Display copies of positions, events and measurements from the same playback generation. Copy borrowed strings before the next Player operation.

### Volume slider

master_gain sets gain at open. For live master control scale both channels after pull and before enqueueing. The example uses a slider from 0 to 1. Update the target and remaining frame count only on changes. Keep current and target (both initially 1.0f) and uint32_t remaining (initially 0) on the rendering thread across blocks.

```cpp
// pcm is interleaved stereo. frames is the actual count returned by pull.
if (changed) {
    target = slider;
    remaining = rate / 200; // About 5 ms
}
for (uint64_t i = 0; i < frames; ++i) {
    if (remaining) {
        current += (target - current) / static_cast<float>(remaining);
        --remaining;
    }
    pcm[2 * i] *= current;
    pcm[2 * i + 1] *= current;
}
```

Already queued sound delays changes. For immediate response consider device volume. Reserve track control for balance. Measure final levels after adjustment because Player peak and taps exclude this stage.

### Align the display with audible playback

For continuous output within one generation express every quantity in Player output frames. G is position().frame, Q counts generated frames the device has yet to accept and D estimates delay from acceptance to audible output. Multiply latency in seconds by rate. If it already includes Q, avoid subtracting Q twice.

1. Start S at zero or the new seek target. Subtract Q then D from G, clamping to S at each step. For unsigned values of the same type with x ≥ S use `x -= std::min(x - S, delay)`. Queue.played corresponds to G − Q. For unknown latency use D = 0 and label the result an estimated device position. Silence filling shortages does not advance played.
2. At 48,000 Hz with G = 48,000, Q = 2,400 and D = 480, the result is 45,120 frames, 0.94 seconds or 41,454 cumulative ticks. Convert event and voice_state times to seconds with `(double(time.tick) + double(time.frac) / 4294967296.0) / 44100.0`. file_tick wraps on loops and cannot serve as cumulative time.
3. Copy data, timestamps and order during observe. Queue by time, preserving callback order for ties. Display lookahead events when playback reaches them. Save only valid_fields with Voice timestamps. A tap starts at the pre-pull frame and spans the returned count. Wait until block end to display its peak.
4. Freeze displays during pause. With has_total zero show elapsed time only. Avoid division by zero for empty finite output. ended marks generation completion and buffered PCM may remain.

### Seek bar

Seeking is synchronous and cannot be canceled mid-call. Preview time while dragging. Send the latest target on release. Coalesce new requests during processing.

1. Stop the device and wait for callbacks. Discard queued PCM and pending display data and ignore late notifications from the old generation.
2. Seek under a new generation. Clear display state on a notification with both write and memory NULL. Use historical replay events to restore state without flashing all past notes. Hold lookahead beyond the target.
3. Handle newer targets before resuming. Fill from the latest position and resume unless paused. On failure copy diagnostics to the GUI and keep old audio stopped.

## Supply external data

YM2413 and VRC7 work without files. Use guide's `--instruments DIR` only for separately obtained reference melodies. It queries required_bank() and loads only the matching 120 bytes. Use custom options below for MIT replacements.

```sh
./guide-shared/guide wav ym2413.vgz ym2413.wav
./guide-shared/guide wav vrc7.vgz vrc7.wav
./guide-shared/guide wav opna.vgm opna.wav --rhythm rhythm.rom
```

| Query or target | Data | Field |
|---|---|---|
| VGM_PLAYER_YM2413 | 120 bytes from ym2413-melody.bin | opll_melody |
| YM2413 rhythm override | 24 custom bytes | opll_rhythm |
| VGM_PLAYER_VRC7 | 120 bytes from vrc7-melody.bin | vrc7_melody |
| YM2608 rhythm | 8192 user-supplied bytes | opna_rhythm |

Keep buffers alive through open. Explicit reference melodies require matching size and fixed CRC. OPNA is outside required_bank. Songs without rhythm need no rhythm ROM. For verification set check_crc to 1 and opna_crc32 to the expected CRC32. Supplying it without YM2608 fails.

Load the [OPL4 wave ROM](yamaha.en.md) in the application as well. Since Player 1.4, pass the 2 MiB buffer to `p.open(options, rom)` in C++ or `api->open_with_opl4_rom(p, &options, rom, NULL)` in C. Release the input after the call. Seeking reuses the stored image.

For a configurable rhythm ROM path, check the song after probe and before open. Here rhythm is the configured path, read_file comes from main.cpp and options comes from player.options(). Keep rom alive through open.

```cpp
bool has_opna = false;
const auto count = player.info().chip_count;
for (uint64_t i = 0; i < count; ++i)
    if (player.chip(i).key.chip == VGM_CHIP_YM2608)
        has_opna = true;

std::vector<uint8_t> rom;
if (has_opna && !rhythm.empty()) {
    rom = read_file(rhythm, 8192);
    options.opna_rhythm = {rom.data(), rom.size()};
}
player.open(options);
```

Enumerating YM2608 alone cannot tell whether a song uses rhythm. If missing data is reported at note onset, request a path and recreate Player to reload.

To convert authorized 16-bit integer PCM WAVs, supply bass drum, snare, top cymbal, hi-hat, tom and rim in that order. Source terms apply to the generated ROM.

```sh
./runtime/bin/vgm-rhythm-rom rhythm.rom bd.wav sd.wav top.wav hh.wav tom.wav rim.wav
```

## Troubleshooting

| Symptom | Check in order |
|---|---|
| Cannot start | [Layout](distribution.en.md), OS, CPU and runtimes. Compare vgmplay-static. |
| info succeeds, open fails | Compare variant and required_caps with cores --json. Check explicit core, banks, ROM, clock and output rate. |
| Stops midway | Record last_error offset, tick, opcode and key. ROM gaps may surface on read and OPNA rhythm shortages on trigger. |
| Missing sound | Check warnings, selected track_count, mute, solo, gain, before/after taps and master peak. If PCM exists check device, queue and channel layout. |
| Pitch or speed | Match position().rate to device input. 44100 is the tick rate. For one affected chip check clock_hz, variant and [limitations](open-issues.en.md). |
| Distortion | If peak exceeds 1 lower master_gain or CLI --volume and compare. Float output retains overshoots. |
| Unsupported feature | Compare default playback with `--strict`. Check warnings and actual tracks. Unknown lengths and malformed structures can still fail. |

[API reference](player-reference.en.md) · [Core matrix](core-matrix.csv) · [CLI details](render.en.md)

## Use your own melodies

Run from the parent of runtime. Verify against built-ins before substituting your files. For melody alone, pass a 120-byte bank to `--opll-melody` or `--vrc7-melody`.

```sh
./runtime/bin/vgmplay render ym2413.vgz -o ym.wav --opll-bank runtime/share/libvgmplay/instruments/original/ym2413.bin
./runtime/bin/vgmplay render vrc7.vgz -o vrc.wav --vrc7-melody runtime/share/libvgmplay/instruments/original/vrc7-melody.bin
```

Omitted parts use built-ins. bank is a target-specific `std::array<uint8_t, 120>`. drums is an empty or 24-byte `std::vector<uint8_t>`. For rhythm alone keep melody fields and melody_mode at defaults, or use `--opll-rhythm drums.bin`. Validate custom data in the application.

```cpp
auto options = player.options();
const auto kind = player.required_bank();
if (kind == VGM_PLAYER_YM2413 || kind == VGM_PLAYER_VRC7) {
    if (kind == VGM_PLAYER_YM2413)
        vgm::set_opll_melody(options, bank);
    else
        vgm::set_vrc7_melody(options, bank);
    if (kind == VGM_PLAYER_YM2413 && !drums.empty())
        options.opll_rhythm = {drums.data(), drums.size()};
}
player.open(options);
```

Follow [instrument requirements](player-reference.en.md). The helpers borrow bank until open returns. To require a reference CRC, fill the melody field directly in the default mode.

## YM2413 and VRC7 file format

Raw binary without header, CRC field or padding. Offsets and lengths count bytes from zero. Each patch occupies eight bytes, with bit 0 least significant. There are no multibyte integers. Instrument 0 uses song registers 0x00–0x07 and is omitted.

| Contents | Bytes | Offsets |
|---|---:|---|
| YM2413 or VRC7 melody | 120 | Instruments 1–15 in order. Instrument n starts at 8 × (n − 1). Last patch occupies 112–119. |
| YM2413 rhythm | 24 | BD 0–7, HH/SD 8–15, TOM/CYM 16–23 |
| Combined YM2413 | 144 | Melody 0–119, BD 120–127, HH/SD 128–135, TOM/CYM 136–143 |

Use `--opll-bank FILE` or opll_bank alone for combined data. VRC7 uses six voices and 15 melody patches. Unknown melody files cannot identify their target. Setting YM2413 register 0x0E bit 5 switches voices 7–9 to bass drum, hi-hat/snare and tom/cymbal. Without an override the built-in rhythm bank applies.

### Patch bit layout

M means modulator and C carrier. For HH/SD and TOM/CYM, M controls HH or TOM and C controls SD or CYM. Percussion uses different phase and noise generation.

| Byte | Fields from high to low |
|---:|---|
| 0 / 1 | M / C bit 7 amplitude modulation, 6 phase modulation, 5 EG (1 sustained), 4 key scale rate, 3–0 frequency multiplier code |
| 2 | 7–6 M key scale level, 5–0 M total attenuation |
| 3 | 7–6 C key scale level, 5 reserved, 4 C waveform, 3 M waveform, 2–0 feedback |
| 4 / 5 | M / C 7–4 attack rate, 3–0 decay rate |
| 6 / 7 | M / C 7–4 sustain level, 3–0 release rate |

Write reserved bits as zero. Both standard cores ignore them. Loading preserves all bits and reference CRC validation includes reserved bits. Songs set carrier volume.

Synthetic example in hex — `01 01 00 00 F0 F0 0F 0F`. Both multiplier codes are 1, attack and release are 15 and other fields are zero. Repeat as binary 15 times for a custom melody bank or three times for rhythm. All slots are identical. Set melody_mode = 1 for this test melody.
