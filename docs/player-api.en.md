# Player API 1.6

[日本語](player-api.md)

[Quick start](quickstart.en.md) · [Functions and types](player-reference.en.md) · [Examples](player-guide.en.md) · [Deployment and licensing](distribution.en.md)

Starting with 1.0.0, the C ABI remains backward compatible within a major version for the same OS, CPU and calling convention. This covers `vgm_get_player_api` and shared types. The C++20 wrapper targets source compatibility. When migrating from a development build, rebuild with the released headers and libraries.

## S98 input

Use matching Player 1.6 headers and library. Call format_info() after probe to identify the format and revision. The released 1.1.0 provides up to Player 1.4. Check that the 1.5 table is available even if the package version matches. CLI info, play and render accept uncompressed S98 V3 and a subset of V1. Gzip is reserved for VGM.

```sh
vgmplay info song.s98 --json
vgmplay render song.s98 -o song.wav --rate 48000 --loops 0
vgmplay play song.s98 --strict
```

```cpp
vgm::Player p;
p.probe(bytes);
const auto format = p.format_info();
if (format.format == VGM_PLAYER_FORMAT_S98 && format.format_version == 3) {
    p.open();
}
```

Here `bytes` holds the entire input. The example opens V3 only. V1 reports revision 1. In C, obtain `vgm_get_player_api(1, 5)`, probe successfully and pass a `vgm_player_format_info` with `struct_size` set to format_info. The legacy info.version is zero for S98. Tables 1.0–1.4 accept only VGM/VGZ. Configure with `-DVGM_ENABLE_S98=OFF` to omit the S98 decoder. The character table remains available for playlists and other metadata. The API layout stays the same and probing S98 fails.

- V1 assumes one YM2608 at 7,987,200 Hz. The numerator counts milliseconds (zero means 10). Offset 0x08 must hold zero or 1000. An optional title must end in NUL before the commands.
- V3 device numbers are 1 YM2149, 2 YM2203, 3 YM2612, 4 YM2608, 5 YM2151, 6 YM2413, 7 YM3526, 8 YM3812, 9 YMF262, 15 AY-3-8910 and 16 SN76489. An empty table implies the V1 device. YM2608 rhythm needs an [external ROM](yamaha.en.md).
- Up to 64 slots are allowed. Type 0 is empty. Only the first two instances per ID play. YM2149 and AY share an ID. Unused extra slots are allowed. Strict mode rejects writes to excess instances, unknown devices and unsupported PAN bits. Compatibility mode warns and ignores the affected parts. Opening fails if no devices remain. PSG PAN bit 5 means channel C right. YM3812 uses the low two bits for left and right.
- A BOM immediately after `[S98]` selects UTF-8 in V3. Other tags and V1 titles use a Windows-932 mapping. Invalid values produce a warning and are omitted. Existing tag fields carry the metadata, with genre and copyright appended to comments. V0, V2, internal compression and commands of unknown length are unsupported.
- Windows x64 tests rendered two complete examples per revision and compared synthetic AY timing and PCM against VGM. Full legacy compatibility and hardware accuracy remain unverified.

## Using an installation

Use `find_package(libvgmplay 1.3.0 CONFIG REQUIRED)` and point `libvgmplay_DIR` to `lib/cmake/libvgmplay` under the extracted prefix. Check that `VERSION.txt` in the prefix reads `1.3.0-rc.1`. Existing 1.1.0 clients can still request tables through Player 1.4. The C++ wrapper requires Player 1.6. Version 1.2.0 uses the same ABI. To use the new MDX, FMP, ZMD and PCM8 identifiers, update both the headers and the library.

Player and the [Plugin API 1.0](plugin-sdk.en.md) for implementing chips are independent. They share fixed-width types for chip IDs, statuses, writes and voices. Player opens no audio devices.

```cmake
cmake_minimum_required(VERSION 3.24)
project(listen LANGUAGES C CXX)
find_package(libvgmplay CONFIG REQUIRED)
add_executable(listen main.cpp)
target_compile_features(listen PRIVATE cxx_std_20)
target_link_libraries(listen PRIVATE libvgmplay::shared)
```

Pass `-DCMAKE_PREFIX_PATH=<prefix>`. On Windows place the DLL beside your application. For static linking use `libvgmplay::static` and enable CXX even for C11 clients. For Windows Debug applications with the distributed Release binaries use Shared. See [Visual Studio configurations](quickstart.en.md). Let CMake handle internal archives, C++ runtime and OS libraries. Internal targets and C++ types have no binary compatibility guarantee.

```cpp
#include <vgm/player.hpp>
void render(std::span<const uint8_t> file) {
    vgm::Player p;
    p.add_standard();
    p.probe(file);
    p.open(); // This song needs no external data. For an external OPL4 ROM use p.open(p.options(), rom).
    float stereo[1024];
    while (auto frames = p.pull(stereo)) {
        // Output the first frames * 2 samples from stereo.
    }
}
```

The C11 and C++20 examples under `share/libvgmplay/examples/player` compare the first 800 frames with playback after seeking. Use a file smaller than 64 KiB containing at least 800 frames. Pass input and raw output paths. For cpp_shared also pass the absolute shared library path to check which library loaded.

## C11 calling convention and ownership

- Include `<vgm/player.h>`. The only exported symbol is `vgm_get_player_api`. VGM_CALL is __cdecl on Windows. Use default structure packing. Request 1.6 with `vgm_get_player_api(VGM_PLAYER_MAJOR, VGM_PLAYER_MINOR)` and reject NULL, wrong versions and short tables. The library owns the table until unload. Destroy all handles first.
- Create a handle per song and destroy it through the same table even on failure. destroy(NULL) is safe. Use one owner thread with sequential calls. Never reenter or throw from callbacks. C++ Player uses RAII. The caller-side wrapper converts failures to PlayerError. Exceptions never cross the C ABI.
- Zero-initialize sized inputs and outputs and set the first field struct_size to sizeof the type. Buffers shorter than the specified type are rejected. defaults fills limits, options or both. Pass NULL for default probe limits or open options.
- Keep input bytes and NUL-terminated UTF-8 strings alive during the call. probe and open copy required data. Copy borrowed output strings before the next handle operation. The caller owns PCM output. Events, memory and WAV chunks are valid only during synchronous notifications. Keep user alive until unregistration or destruction.
- After a non-VGM_OK result, call last_error before another operation for status, message and locations or IDs indicated by has_source, has_chip and has_opcode. Read song and playback warnings through warning_count and warning. Use return values for invalid arguments to create, defaults and queries.

## Operations

| Task | Calls and conventions |
|---|---|
| Register and select | add_standard, load trusted absolute paths, enumerate combinations with core_count and core. choose takes a chip and instance or VGM_PLAYER_ALL_INSTANCES. Explicit failures have no fallback. |
| Read | probe holds one VGM/VGZ, S98, KSS, HES, NSF v1, SPC, PSF1, MDX, FMP or ZMD input. info, chip and warning work without registered cores. C++ defaults to compatibility mode. Use `player.probe(bytes, VGM_PLAYER_STRICT)` for strict mode. C requires an explicit mode. |
| vgm_player_options | defaults or C++ options() gives 48 kHz, band-limited SRC and unity gain. YM2413/VRC7 include presets. For overrides query required_bank after registration and selection. Supply 8192 OPNA bytes in opna_rhythm and set check_crc to 1 for CRC validation. Set initial_gain before open. |
| Render | After open use position, track, control, pull, seek and seek_seconds. C capacities and actual lengths count stereo frames. C++ spans count interleaved floats. Successful zero output means end. Each tap requires separate storage at least as large as the master. |
| Loop | AUTO follows the song. REPEAT uses repeats extra passes. Unlimited UNBOUNDED returns has_total=0 and total_frames=UINT64_MAX. limit_ticks counts 44100 Hz ticks, zero for no limit. |
| Monitor | Pass NULL to observe to unregister. A notification with both write and memory NULL resets on seek. Distinguish replay from stream. Use voice_count and voice to enumerate, voice_state and voice_control on supporting cores. Mute and solo take 0 or 1. |
| write_wav | Synchronously write the finite remainder as S16 or F32. Any sink result other than VGM_OK stops with VGM_SINK_ERROR. |

The DAC stream limit defaults to 2^30 writes per session even for unlimited playback. At 88,200 writes per second it lasts about 3 hours 23 minutes. All streams and channel selections count. For long sessions adjust `vgm_player_limits.stream_writes` at probe time.

After probe, call Player::volume(i) for each chip index to inspect file gains and the built-in SSG correction without opening a core. See the [volume reference](player-reference.en.md). This requires Player ABI 1.1. Released 1.0 clients still receive the original table.

## Voice support (optional extension 1.0)

All 48 IDs support host track controls and PCM capture. Twenty-five standard cores expose voice state. Seven also support controls. Query VGM_EXT_VOICE for external cores. See the [extension contract](plugin-sdk.en.md).

For C140 variants, MultiPCM and RF5C68/164, [PCM voice observation](player-reference.en.md) also provides sample position, playback speed and sample access. Speed is not a pitch in Hz.

For SPC and PSF1, poll pcm_state after pull. Neither provides a current position or trigger notifications.

| Format | Voice IDs | Encoding | Speed at pitch 0x1000 |
|---|---|---|---|
| SPC | 0–7 | BRR | 32,000 samples/s |
| PSF1 and MiniPSF | 0–23 | PSX ADPCM | 44,100 samples/s |

Speed is unavailable for noise and voices modulated by the preceding voice. For complete non-looping samples, reuse an external definition as in the example below. Analysis may return no pitch.

For C140 variants and MultiPCM, this example assumes a known pitch of 440 Hz at 16,000 decoded samples per second. The application supplies show_note. On retrigger, obtain a fresh key and state to resolve against the saved def.

```cpp
auto ticket = player.pcm_state(chip, voice_id);
auto key = player.identify(ticket);
auto def = player.define_reference(key, ticket.state, 440.0, 16000.0);
auto result = player.resolve_pcm(key, ticket.state, def);
if (result.has_note) show_note(result.note.midi, result.note.cents);
```

For a single note of unknown pitch, use the live ticket above and include `<vector>`. This example displays only positions inside the analyzed window. Omit the inside condition to display the representative pitch throughout the trigger.

```cpp
std::vector<int16_t> samples(ticket.state.length);
player.copy_samples(ticket, 0, samples);
auto estimate = player.analyze_pcm(ticket.state, samples);
auto pitch = player.resolve_pcm(estimate.key, ticket.state, estimate);
const auto& voice = ticket.state.voice;
const auto begin = ticket.state.origin + estimate.analysis_offset;
const bool inside = (voice.valid_fields & VGM_VOICE_POSITION) &&
                    voice.sample_position >= begin &&
                    voice.sample_position - begin < estimate.analysis_count;
if (pitch.has_note && inside) show_note(pitch.note.midi, pitch.note.cents);
```

### Saving and correcting PCM pitch

Extract the distribution into runtime and supply a new output directory name. The C++20 sample `examples/player/pcm_cache.cpp` uses synthetic decoded samples and needs no music files. On Windows you may append .exe to the executable name.

```sh
cmake -S runtime/share/libvgmplay/examples/player -B consumer -G Ninja -DCMAKE_BUILD_TYPE=Release "-Dlibvgmplay_DIR=$PWD/runtime/lib/cmake/libvgmplay"
cmake --build consumer --target cache_static
./consumer/cache_static pcm-results
```

The example writes and reloads tone.txt and silent.txt with identity, playback scope, algorithm version, window, cycle rate, periodicity and manual correction. It keeps the manual Hz at 16,000 samples per second separately across reanalysis. The displayed pitch moves from a cached estimate of 400 Hz to a trusted external value of 480 Hz and finally a manual 440 Hz. Silence requires only one analysis because a negative result is saved too.

For a matching key and scope, prefer manual corrections, trusted external definitions, saved analysis and then new analysis, in that order. If no absolute pitch is available, use relative semitones against a reference speed when possible. Discard estimates with mismatched algorithm versions or windows. The text format belongs to the example application. The library performs no storage or retries.

For a keyboard display, check state support first. Use Player 1.1 `auto note = player.pitch(state);` (throws PlayerError outside MIDI range) only when valid_fields includes VGM_VOICE_FREQUENCY and the value is positive. A stored pitch does not imply that the voice is sounding. Check the validity bits for KEY_ON and ACTIVE independently.

| Core | voice_id and name | Available state | Mute point |
|---|---|---|---|
| emu76489 | 0–2 Tone, 3 Noise | L/R routing, attenuation, base Hz for tones with period ≥2 | Input to stereo sum |
| emu2413 | VRC7 FM 0–5 only. YM2413 FM 0–8, last three change roles in rhythm mode | Key-on, melodic base Hz, instrument and attenuation | Mono sum after voice computation |
| ymfm.opll | As for emu2413 on YM2413 | Same as emu2413 | Computes muted groups into a separate sum |
| tetorica.nes | 0/1 Pulse, 2 Triangle, 3 Noise, 4 DMC, 5 Wave only with FDS | Active from gates and lengths, Pulse/Triangle base Hz for periods 8–2047, internal volume except Triangle, DMC read address | Before APU nonlinear lookup or FDS addition |
| mame.c140 | System 2 and 21 use 0–23, ASIC219 uses 0–15 | LEVEL is the larger channel volume, PAN indicates routes. Zero frequency clears ACTIVE. ASIC219 noise has no sample. | Read only |
| mame.multipcm | 0–27 in slot order | Current TL, pan routes and key state. ACTIVE includes release. | Read only |
| mame.rf5c68 / mame.rf5c164 | 0–7 each | Volume register and pan routes. KEY_ON is the channel gate, ACTIVE requires global enable too. | Read only |
| mame.pokey | IDs 0–3 | LEVEL gives the four AUDC volume bits. ACTIVE requires nonzero volume and either running counters or Volume Only. Directly clocked pure tones support base Hz. | Read only |
| mame.huc6280 | IDs 0–5 | LEVEL gives the five volume bits. PAN reflects master and channel balance. ACTIVE requires enabled output and a nonzero route. | Before stereo mixing. Muting the modulator keeps the LFO running. |
| mame.scc | SCC and SCC+ waves 0–4 | KEY_ON reflects the key mask. LEVEL gives the low four volume bits. Period values above 8 have valid Hz. ACTIVE also requires key on and nonzero volume. | Before summation. Shared waves and phase are preserved. |
| emu2149 | AY8910, YM2149 and AY8914 channels A–C use IDs 0–2 | Gate, pan, base Hz and LEVEL from the low five volume register bits (six for AY8914) | Before stereo mixing. Shared noise and envelopes keep running. |
| mame.t6w28 | Tones 0–2 and noise 3 share SN76489 instance 0 | Gate, pan and base Hz for tones | Read only |
| mame.saa1099 | IDs 0–5 | Gate, pan and base Hz for tones | Read only |
| ymfm.opl / ymfm.opl2 / ymfm.y8950 | YM3526, YM3812 and Y8950 FM 1–9 use IDs 0–8 | Key, activity and melodic base Hz | Read only |
| ymfm.opl3 / ymfm.opl4 | YMF262 and YMF278B FM 1–18 use IDs 0–17 | Same fields plus left and right routes (A+C, B+D) | Read only |
| ymfm.opm | FM 1–8 use IDs 0–7 | FM key, activity, pan and KC/KF base Hz. FM8 has no frequency while noise is enabled | Read only |
| ymfm.opn | FM 1–3 use IDs 0–2, SSG A–C use 3–5 | FM and SSG as below | Read only |
| ymfm.opna / ymfm.opnb-b | FM 1–6 use 0–5, SSG uses 6–8 | FM and SSG, FM pan | Read only |
| ymfm.opnb | FM 2, 3, 5, 6 use 1, 2, 4, 5, SSG uses 6–8 | Same fields. Enumeration indices differ from IDs | Read only |
| ymfm.opn2 | YM2612 / YM3438 FM 1–6 use 0–5 | FM and pan. No valid fields for FM6 while DAC is enabled | Read only |

POKEY reports the combined frequency on the upper member (ID 1 or 3) of each joined pair. The lower member, high-pass targets, IDs 0 and 1 in Two-tone mode, polynomial waveforms or gates, Volume Only and stopped counters omit frequency. Filter clock sources are evaluated independently.

HuC6280 uses a 32-sample wave and treats period zero as 4096. ID 0 reports pre-modulation Hz. The modulator (ID 1 during modulation), DDA and noise omit frequency but retain gate and level. Noise changes state.kind to NOISE.

SCC and SCC+ report the rate of complete 32-sample wave cycles using the corrected clock. Multiple periods within the wave can change perceived pitch.

emu2149, mame.t6w28 and mame.saa1099 omit KEY_ON. ACTIVE reflects volume, routing and generator enables, independent of instantaneous waveform and envelope values. PAN reflects the stereo mask on AY chips and the sides with unmuted volume settings on the other two cores. Independent left and right levels have no single LEVEL. Noise alone and zero periods on AY chips and T6W28 have no frequency. SAA1099 frequency register value zero is valid.

These five OPL cores use group 0. Enumeration stays fixed in four-operator mode. When channels 1–3 in either bank pair with channels 4–6 respectively, the second member of each pair has zero valid_fields. In rhythm mode state.kind changes to RHYTHM for IDs 6–8, representing bass drum, hi-hat/snare and tom/cymbal. KEY_ON reflects any key in the group. ACTIVE includes carrier release. The three rhythm groups and voices with zero F-Number have no frequency. Y8950 ADPCM and YMF278B PCM are omitted.

YM2151 and OPN FM voices use group 0. KEY_ON reflects any operator enabled by the latest manual key command. ACTIVE includes carrier envelopes until quiet release. YM2608 FM 4–6 are inactive in three-channel mode. YM2151 pitch reflects the quantized phase table and input clock, excluding operator multipliers, detune and LFO. OPN frequency uses the latched F-Number, Block and prescaler. It is unavailable for zero F-Number and FM3 in special mode. SSG uses group 1. LEVEL gives the low five volume register bits (bit 4 selects envelope). ACTIVE requires tone or noise enabled and nonzero LEVEL. Frequency requires tone enabled and a positive period. These flags do not measure loudness or guarantee audibility. ADPCM and rhythm are omitted.

YM2413 voice 6 becomes bass drum, 7 hi-hat/snare and 8 tom/cymbal. IDs and settings persist. Check state.kind for the current role. Paired key-on means at least one is on. Members cannot be controlled separately.

- Enumerate with voice_count(key) and voice(key, index). Mute and solo report requested settings. voice_control(key, id, field, enabled) combines them within the instance. Multiple solos are allowed, mute wins. Solo requires all voices to support muting.
- voice_state(key, id).time is core time. Changes start with newly generated PCM. Lookahead, device queues and shared NES filter history may retain old sound. Muting keeps computation running. Seeking produces the same result as replaying from the beginning with current settings. It does not replay past control changes.
- Use only valid_fields. Base Hz comes from clock and period registers and excludes effects such as vibrato. See the core table above for the meaning of `level`. For example, NES reports pulse/noise volume, DMC DAC value or FDS gain. Use Voice Peak for the Triangle meter. Triangle has no LEVEL field. Nonlinear mixing can make isolated sums differ from the mix.

## Patches

Set open options. Use `vgm::set_opll_melody` or `vgm::set_vrc7_melody` in C++. In C, set the melody field and `melody_mode = VGM_PLAYER_MELODY_CUSTOM`. Use opll_rhythm to replace YM2413 percussion. See [version and argument checks](player-reference.en.md) and [examples](player-guide.en.md). Core license fields cover code. Track external asset terms separately.

## Voice Peak

50 of 51 built-in cores support peaks, subject to the path limits below. The left and right DACs in tetorica.pwm do not represent independent voices, so this core does not offer the extension.

For VGM and VGZ, tetorica.nes supports mono bus 0 starting with core version 1.1.0. Check availability on older builds. IDs 0–4 report maximum absolute inputs after mute and before nonlinear mixing. Full scale is 15 for pulses and noise, and 127 for DMC. The triangle uses its interpolated maximum of 256 as full scale, so 255 reads about 0.996. ID 5 is present only with FDS and measures the filtered, post-mute FDS signal before addition to the APU. Held DAC values and filter history can produce readings during apparent silence. These values do not indicate relative loudness or the amplitude of the final mix.

Player 1.3 and later support optional peak observation on emu2149, emu76489, mame.t6w28, mame.saa1099, mame.scc, mame.huc6280, mame.pokey, emu2413, ymfm.opll, ymfm.opm, ymfm.opn2, ymfm.opn, ymfm.opna, ymfm.opnb, ymfm.opnb-b, ymfm.opl, ymfm.opl2, ymfm.y8950, ymfm.opl3, ymfm.opl4, mame.c140, mame.multipcm, mame.rf5c68 and mame.rf5c164. YM2203, YM2608 and YM2610/B report FM (including held samples) and SSG, excluding rhythm and ADPCM. SSG peaks precede host gain and include the 2/3 factor on chips that combine the three voices. OPL peaks cover FM, counting coupled operators once at the producing voice. OPL4 routes C/D to buses 0/1 and A/B to 4/5 after mix gain. Y8950 ADPCM and OPL4 PCM are excluded. YM2413 percussion signals are summed by physical voice ID (6–8). RF5C68 peaks precede shared quantization. YM2612 and YM3438 share ID 5 between FM6 and the DAC. Measurements exclude the YM2612 DAC discontinuity, including its idle offset. LEVEL retains its core-specific meaning. Use [Voice Peak](player-reference.en.md) to measure signal amplitude.

These cores provide peaks independently of the Voice extension. IDs follow physical channel order from zero. Display names start at Channel 1. C352 reports four front and rear buses. VSU reports peaks before shared low-bit truncation. MSM5232 combines each voice's taps and applies group gain before measurement.

| ID | Core ID |
|---|---|
| 0 | mame.upd7759, mame.okim6258, mame.msm5205 |
| 0–1 | mame.k007232, mame.k005289 |
| 0–3 | mame.dmg, mame.okim6295, mame.k053260, mame.ga20, laoo.mikey, tetorica.wonderswan |
| 0–5 | rustual.vsu |
| 0–7 | mame.ymz280b, native.msm5232, mame.k054539 |
| 0–11 | pinmame.bsmt2000 |
| 0–15 | mame.segapcm, mame.x1_010, qsound.hle |
| 0–31 | mame.c352, mame.scsp, mame.es5503, mame.es5505, mame.ics2115 |
| 0–47 | mame.ymf271 |

WonderSwan reports separate left and right headphone levels. With only the speaker enabled, both buses report the same per-voice sum scaled by the speaker shift before rounding and 8-bit wrap. A peak can exceed 1 even if the final output is quiet. Headphones take precedence when both paths are enabled.

YMF271 uses fixed slot IDs. For group j (0–11), sync 0 reports one FM voice at j, sync 1 two at j and j+12, sync 2 FM at j and PCM at j+36, and sync 3 PCM at j, j+12, j+24 and j+36. Each FM voice combines its carriers per bus. Other slots contribute zero. Changing modes preserves earlier peaks in the interval.

K005289 averages four signed clock samples. K054539 includes stereo reversal and excludes reverb. SCSP includes master volume and excludes DSP returns. Both effect chips report `VGM_PEAK_DRY_ONLY`.

BSMT2000 reports silence for unused mode slots. ES5503 includes output routing and triple weight for the last enabled oscillator. AM-only voices report silence. ES5505/5506 averages signed contributions per routed bus after filtering and volume. ICS2115 averages the two signed half-frame values before taking the magnitude.

QSound HLE reports the 16 PCM voices as `VGM_PEAK_DRY_ONLY` after voice gain and direct panning. It excludes crossfeed, echo, FIR, shared delays and their output gains. A meter can show activity even when the mix is silent.

```cpp
// On the render worker, after opening a supported track
auto key = player.track(0).key;
auto count = player.peak_count(key);
player.enable_peaks(key, true);
float audio[1024]{};
while (player.pull(audio)) {
    for (uint32_t i = 0; i < count; ++i) {
        auto info = player.peak_info(key, i);
        auto value = player.voice_peak(key, info.voice_id);
        if (value.valid_mask & 1u) {
            // Send value.peak[0] for the first bus to the display as needed.
        }
    }
    player.clear_peaks(key);
}
```

Handle VGM_UNSUPPORTED in C or PlayerError in C++ and continue playback without monitoring when unavailable. The application handles audio delivery, display and history.

## Preparing program input

Player 1.6 provides explicit entry points for KSS, HES, NSF v1, SPC, PSF1, MDX, FMP and ZMD. The standard build supports KSS programs with MSX PSG, SCC, SCC+ and FMPAC. After probing a supported program, select a zero-based song as shown below. Match resource names against names known to the application. Never treat a name from the input as a file path.

```cpp
void start_program(vgm::Player& p, uint32_t song) {
    vgm_player_program_options selection{};
    selection.fields = VGM_PROGRAM_SONG;
    selection.song = song;
    p.open_program(p.options(), selection);
}
```

Before calling this function, use program_info() and resource_name(i), then call add_resource(name, bytes) for each missing resource. You can select a song within first through last even when the count is unknown. See [timing and lifetime](player-reference.en.md).

### Z-MUSIC (ZMD) and ZPD

Player 1.6 builds with ZMD support report format 11, version 0x20 (Ver.2) or 0x30 (Ver.3), and song ID 0. Earlier builds of 1.6 and builds with VGM_ENABLE_ZMD=OFF cannot open ZMD. The default is 180 seconds plus a five-second fade.

After probe, check program_info().resources. For an external bank, pass the exact name from resource_name(0) and the ZPD bytes to add_resource before open_program. Registration copies the bytes. Opening checks the bank structure. Embedded banks need no external input. Register the YM2151 and OKIM6258 cores required by the track assignments. See the [CLI examples](render.en.md) and [limitations](open-issues.en.md).

### FMP and PVI2

Player 1.6 builds with FMP support recognize PC-98 FMC formats 1–3 as format 10. The version is the byte following FMC. Song ID 0 uses the first comment line as its title. Earlier 1.6 libraries and builds with VGM_ENABLE_FMP=OFF lack this support. Inputs that also parse as MDX or PMD are rejected.

After probe, check program_info and resource_name. ADPCM tone references require a PVI2 bank even when start and end addresses come from the song. The player appends .PVI if the name lacks an extension. Pass the exact case-sensitive virtual name and bank bytes to add_resource before open_program. There is no file search. Playback defaults to 180 seconds and a five-second fade.

PVI2 has a 528-byte header with 128 entries and up to 256 KiB of waveform data. Start and end are inclusive 32-byte block numbers. Referencing an external (0,0) entry is unsupported. Supply the separate 8 KiB rhythm ROM through opna_rhythm.

### MDX, PDX and PCM8

Player 1.6 builds with MDX support report format 8, version 0 and one song at ID 0. Earlier 1.6 builds and builds with VGM_ENABLE_MDX=OFF lack this format. MDX has no magic signature, so the parser checks the title delimiter, part table and command boundaries.

After probe, check warnings and the resource list. For a declared name of B, load the matching B.pdx in the application, call `p.add_resource("B", bank);` and then `p.open_program(p.options());`. Do not append a file extension to the declared name. No registration is needed if no name is declared. Pass either an uncompressed external PDX bank or an X68000 LZX 0.42 bank directly. Registration decompresses the latter and checks sample ranges in both cases. Empty referenced samples prevent playback. Single-channel MDX and PCM8 both use 12-bit ADPCM. This choice is specific to MDX.

For PCM8, use `{VGM_PLAYER_PCM8, 0}` for the 62,500 Hz stereo track. Voice IDs 0–7 correspond to parts P–W. Query active and key-on flags, and check valid_fields for pan and sample number (instrument). Frequency and level are unavailable. Use stereo peaks before voice mute to meter each part. Seeking replays from the beginning.

The player uses YM2151 for eight FM voices and OKIM6258 for one ADPCM voice. The built-in YM2151 handles each voice's release and attack even when they share a timestamp. Playback defaults to 180 seconds plus a five-second fade. The chips keep running until the requested end even if all parts finish early. Seeking replays from the beginning.

### PSF1 and MiniPSF playback and metadata

**Repeated seeks within one track** can reuse snapshots automatically in the built-in PSF1 and MiniPSF player. No extra API call is needed. For example, after generating 60 seconds, seeking back to 15 seconds requires only three seconds of replay if the snapshot at 12 seconds is still available. The player must still execute any unvisited interval. The seek limit remains 600 seconds from the start.

- Playback and seeking save up to 20 snapshots at four-second intervals. When full, the player discards the oldest by insertion order. If no usable snapshot exists at or before the target, replay starts at the beginning.
- Each playback uses at most the smaller of 64 MiB and the remaining `memory` budget for snapshot data. Allow 4 MiB for temporary storage and bookkeeping and 3 MiB per snapshot. Less than 7 MiB available disables saving. Allocation failure during capture or restoration disables snapshots for the rest of that playback.
- Seeking to zero discards all snapshots. Changing track gain or track or voice mute or solo also discards them and suspends saving until replay from the beginning with the current settings. Snapshots never carry over to another playback or file.
- Registering an event observer forces replay from the beginning while it is attached. Voice state and peak queries and track PCM taps can still use snapshots without an observer. Obtain fresh sample information after seeking.

Use Player 1.6 `probe` or `vgmplay info song.psf --songs --json` to read the title, artist and times of a PSF1 file. Song ID 0 corresponds to `song.psf,1` or `song.psf,$00` in a playlist. Duration and fade independently prefer explicit values, playlist entries, tags and finally defaults (180 and 5 seconds). `chip(0)` reports VGM_PLAYER_SPU (0xF1, instance 0, 33868800 Hz). `volume(0).effective_main` reports the signed volume factor (default 1) without ReplayGain.

For supported PSF1 programs, use `open_program`, `open_entry` with a playlist, `vgmplay play song.psf` or `vgmplay render song.psf --rate 44100 -o out.wav`. The SPU mixes 24 voices into one 44.1 kHz stereo track and applies volume once. Gain, mute, solo and taps are available. Both standalone files and MiniPSF support state, stereo peaks, mute and solo for voice IDs 0–23. External cores and register notifications are unavailable. Reverb approximates the circuit using shared RAM and 32 register words. Outside the compatibility workarounds below, only InitHeap range registration (no allocation), setjmp (48-byte context save and direct return), HookEntryInt registration and dispatch for VBlank, DMA4 completion and timer 2, ChangeClearPAD(0), ChangeClearPAD(1), ChangeClearRCnt(2,0), ChangeClearRCnt(3,0), ChangeClearRCnt(3,1), `_96_remove()` (A0/72 with CD uninitialized), EnterCriticalSection, ExitCriticalSection, `OpenEvent(0xF0000009, 0x0020, 0x2000, 0)`, `EnableEvent`, `DeliverEvent(0xF0000009, 0x0020)`, immediate `WaitEvent` returns, `TestEvent` and `ReturnFromException` are emulated. One timer 2 event is also supported via `OpenEvent(0xF2000002, 2, 0x1000, callback)` with a nonzero, word-aligned RAM address. Each CPU shares 16 initially disabled slots between SPU and timer events. OpenEvent returns `0xFFFFFFFF` when full. `EnableEvent` enables only an issued handle and returns 1 even for unused or invalid handles. `DeliverEvent` marks all enabled SPU slots ready. Duplicate notifications do not accumulate. Re-enabling preserves readiness. `WaitEvent` consumes only the selected notification, leaves the slot enabled and returns 1. It returns 0 for an issued but disabled slot. Blocking waits are unsupported. `TestEvent` consumes the same notification and returns 1, or returns 0 for a busy or disabled slot. Both calls reject unissued handles. 16-bit writes to ENDX0 and ENDX1 leave the flags unchanged. DEV4 (`0x1F801014`) starts at `0x200931E1` and accepts aligned 32-bit reads and writes. DMA4 always takes four cycles per word. ChangeClearRCnt returns the previous flag. Timer 2 accepts only 0 and VBlank accepts 0 or 1. Both start at 0. Changing a flag does not clear pending interrupts. With an empty normal exception vector, playback stops with a diagnostic if VBlank requires automatic acknowledgement while the flag is 1, even if another interrupt is pending. With an empty normal vector and an enabled timer 2 event, the CPU executes the guest callback and by default acknowledges only IRQ6 on return. With this automatic acknowledgement and a registered hook, timer 2 runs first when it is pending together with a guest-acknowledged VBlank (0x41), DMA4 completion (0x48), or both (0x49). The CPU checks pending requests again on return. If both DMA4 and VBlank remain pending, they share one hook invocation. Explicit ChangeClearRCnt(2,0) routes an isolated IRQ6 to the hook after the callback without acknowledgement. If the timer callback is registered but disabled (including immediately after registration), the default handler acknowledges only IRQ6 and returns without calling the callback or hook, provided IRQ6 was the only unmasked request at acceptance. An isolated IRQ6 goes directly to the hook if no callback is registered or if the callback is disabled and manual acknowledgement is selected. If no timer 2 event is registered, ChangeClearRCnt(2,0) has selected manual acknowledgement and the guest also acknowledges VBlank, the registered hook receives both pending requests in one call when these are the only unmasked sources (0x41). Any requests left pending are checked again on return. `DisableEvent` accepts only the registered timer 2 handle. It stops notifications and returns 1. The same handle can be enabled again. Timer polling is unsupported. Only when the first eight words at the normal exception vector are all zero, SYS(01h) disables interrupts and SYS(02h) enables them. With automatic acknowledgement disabled, VBlank (IRQ0) and DMA4 completion (IRQ3) trigger a single hook entry at this empty vector even when both are pending. Reading the registered 12-word context and entering the hook takes an estimated 13 cycles. The guest acknowledges the interrupt. Other system calls, calls in branch delay slots, other IRQ sources, missing hooks and nested exceptions stop with a diagnostic. No PAD/card handler is running, so neither ChangeClearPAD setting clears pending interrupts. Each CPU retains the guest buffer address until reset or replacement. `ReturnFromException` resumes at the saved EPC only during hook execution outside a branch delay slot. Guest writes and event readiness persist. Other BIOS calls and unsupported instructions or device accesses stop playback with a diagnostic, even after a successful probe. Turning off VGM_ENABLE_PSF1 or VGM_ENABLE_BUILTIN_CORES leaves only metadata access.

Compatibility mode recognizes one driver pattern that passes both master volume values (0x007F) as output addresses. With an empty normal exception vector, it skips the invalid left and right halfword stores once each and issues one warning. Strict mode retains the address exception. Other unaligned stores receive no such workaround. At 44.1 kHz, a fractional final frame repeats the last complete stereo sample without running the guest beyond the specified duration.

In PSF1 compatibility mode, the player warns when it applies a startup workaround. Two specific instruction sequences compare a newly loaded zero in the following branch. One startup loop that patches 27 words also forwards a load to the next XOR and keeps the taken branch when its delay slot contains a jump. The matching generated call to SetMem returns without changing memory. General SetMem calls remain unsupported. Other loads retain their normal delay. Byte reads of the two ADSR settings per SPU voice select the corresponding byte of the little-endian register. CD-ROM support is limited to idle initialization. COMMON_DELAY retains 0x1325 without changing bus timing. During consecutive zero writes from the start of the SPU register file, transfers are unavailable while transfer control is zero, until the driver restores 4. BIOS `strcat` only accepts an empty source. A read-only `open` for `sim:` returns −1 without opening a host file. Strict mode applies none of these workarounds.

During an interrupt, a specific driver instruction sequence can call address zero through table index 75. When the arguments and table entry match and addresses 0 through 0x9F contain only zeros, compatibility mode skips that call and warns only on the first occurrence after each reset. The delay slot still runs, but the intended controller effect may be lost. Strict mode stops and reports the calling PC and index.

The parser checks the compressed CRC32, decoded size (at most 2,033,664 bytes including the header), PS-X EXE placement and entry point. Tags are limited to 50,000 bytes including [TAG]. Use ASCII or UTF-8 with utf8=1. Only compatibility mode accepts unmarked non-ASCII text as Windows-31J, replaces a zero stack pointer with 0x801FFF00 and assumes 60 Hz for an unknown region, with warnings. An explicit _refresh of 50 or 60 overrides the region. PSF2 is unsupported.

For a standalone PSF1 file with a positive declared payload size and nonzero data beyond that size, compatibility mode warns and uses the full decompressed payload. Strict mode rejects the file. Both modes ignore trailing zero padding and reject a declared size of zero or a size larger than the actual payload.

In playlists specify the format explicitly for .minipsf files, as in `song.minipsf::PSF,1`. Use `vgmplay info song.minipsf` to list missing names, then run, for example, `vgmplay render song.minipsf --resource lib/base.psflib base.psflib -o out.wav`. Files are never discovered automatically. Enumerate `resource_name(i)` up to the count in `program_info().resources`. Pass each missing name and the complete PSF1 file to `add_resource(name, bytes)`. Enumerate again after registration, as new names may appear at the end. Supply parents before children on the CLI too. Failed registrations can be retried. Open requires all resources. For each `--resource`, pass the virtual name first and the local file second.

Tag paths use / after backslash conversion, relative to the referring virtual directory. Supply exact case-sensitive UTF-8 names. Absolute paths, colons, empty components, . and .. are invalid. Limits are depth 8 including the root, 64 external names and 256 applications including repeats. Cycles are rejected. Apply `_lib`, the local image and then `_lib2` onwards in numeric order, overwriting gaps in each child span with zeros. PC and SP come from the deepest preceding library. Metadata, volume and timing tags come from the root. Refresh and region prefer the root, then the entry image. Only compatibility mode ignores references after a numbering gap and uses actual payload lengths for layers in a dependency graph with short bodies or nonzero data beyond the declared end. Both corrections produce warnings.

### SPC playback and metadata

Player 1.6 recognizes standalone SPC v0.30 as format 6, version 30, with one song at ID 0. After `probe`, use `open_program` to resume the snapshot. Disabling built-in cores or `VGM_ENABLE_SPC` leaves only metadata access. Run `vgmplay info song.spc --songs --json` to inspect title, artist and times. Use `song.spc,1` or `song.spc,$00` in a playlist.

S-DSP is a single synchronous 32 kHz stereo track. Only for SPC, use `VGM_PLAYER_S_DSP` (0xF0), instance 0, for initial gain, gain changes, mute, solo and taps. Never index the VGM chip list with this key. Voice IDs 0–7 support state, stereo peaks, mute and solo. Core selection and register notifications are unavailable. Seeking replays the snapshot including shared RAM and timers.

Duration and fade resolve independently. A complete xid6 duration and an explicit xid6 fade each take precedence over ID666. If the intro is absent, the player keeps any ID666 duration. If that too is absent and both loop length and repeat count are positive, duration is loop length times repeat count plus the signed end adjustment (default zero). The intro remains unset. Both report VGM_TIME_TAG. Ambiguous all-NUL ID666 time fields are absent. Text digits or identifiable binary fields can specify zero explicitly. By default the player warns and discards a malformed xid6 chunk in full. Strict mode rejects it. Both modes reject a snapshot shorter than 0x10200 bytes.

### NSF selection and playback

In nsf_mix(), declared_mask reports NSF header byte $7B. synchronous_mask identifies the subset mixed into NES APU:0. The rest use separate tracks. apu_gain is 1. In bit order, expansion_gain[0–5] gives calibration factors for VRC6, VRC7, FDS, MMC5, N163 and Sunsoft 5B. Their factors are 1, 4, 1.5, 1.5, 4 and 4 respectively, with zero for absent devices. The reference is the converted DAC signal for VRC6 and MMC5, filtered output for FDS, one full-scale APU pulse for the N163 full range and individual core output for VRC7 and 5B. These values exclude user gains and do not indicate audible activity, measured balance or core availability.

Player 1.6 plays NSF v1 with the internal APU (two pulses, triangle, noise and DMC). After probing, use program_info to check the count and initial song. Use open_program for the initial song or a zero-based ID, or open_entry for a playlist row. Both NTSC and PAL timing are supported. Dual-region files use bit 0 of the region flags (0 for NTSC, 1 for PAL). Files may use any combination of VRC6, VRC7, FDS, MMC5, N163 and Sunsoft 5B. Both modes reject playback if an expansion is unsupported or a required core is missing.

Execution requires VGM_ENABLE_NSF, VGM_ENABLE_BUILTIN_CORES and VGM_CORE_NES. Inspection remains available without them. 5B adds an AY8910:0 track and VRC7 adds a YM2413:0 track. Each requires a compatible core. With emu2413 selected for VRC7, required_bank returns VGM_PLAYER_VRC7 and the same bank options work with playlist entries. The CPU-synchronous NES APU:0 provides one 96 kHz mono track. VRC6 (two pulses and a sawtooth), FDS (wavetable), MMC5 (two pulses and PCM) and N163 (one to eight voices) share this track and its gain and mute controls. Core selection and register notifications are unavailable. The track returns empty strings for core.id, version, revision and license, and zero required and provided capabilities.

NSF track NES APU:0 exposes Voice and peak data for five built-in voices. IDs 0 and 1 are pulses, 2 is triangle, 3 is noise and 4 is DMC. Valid pulse and triangle periods provide base Hz. LEVEL reports pulse or noise volume after the envelope (0–15) or the DMC DAC value (0–127). Triangle omits LEVEL. Its peak uses the same interpolated full scale of 256 as VGM. DMC omits KEY_ON and ACTIVE.

Only declared expansion groups appear. IDs can have gaps, so use the ID returned by voice for controls. Solo on NES APU:0 applies to built-in and synchronous expansion voices on that track. VRC7 and 5B each use a separate track.

| ID | Voice | Base Hz (C is the regional CPU clock) | LEVEL |
|---|---|---|---|
| 5, 6 | VRC6 pulse | C / (16 × (shifted period + 1)), unavailable during halt or constant output | 0–15 |
| 7 | VRC6 saw | C / (14 × (shifted period + 1)), unavailable during halt | Unavailable |
| 8 | FDS wave | C × freq / 4194304 without modulation in this core, unavailable during halt, wave writes or zero frequency | Effective gain 0–32 |
| 9, 10 | MMC5 pulse | C / (16 × (period + 1)), including short periods | Envelope volume 0–15 |
| 11 | MMC5 PCM | Unavailable, as are KEY_ON and ACTIVE | DAC 0–255 |
| 12–19 | N163 wave | C × F / (15 × N × 65536 × L) | 0–15 |

N163 always lists eight slots. IDs 12 through 19 correspond to RAM addresses 0x78 down to 0x40 in steps of eight. N is the current voice count, F the 18-bit phase increment and L the waveform length (4–256 samples). ACTIVE marks slots in the current rotation. KEY_ON is unavailable. Slots outside the rotation or with F=0 have no valid frequency. Mute settings survive a reduction in voice count. The shared DAC holds the previous voice until the next update. Each voice accumulates its signed held values over the entire 96 kHz sample interval. The peak uses the absolute value after division by the total CPU cycles in that interval.

Expansion peaks include nsf_mix gains. VRC6, MMC5 and N163 measure before shared DC removal. FDS measures after its dedicated filter. Muting preserves phase, waveform and volume readback, PCM reads and interrupts.

For the five built-in voices, bus 0 reports the maximum absolute input to the nonlinear mixer after voice mute, relative to full scale for each input. Held DAC values may register during audible silence. These values cannot predict relative loudness or mixed amplitude. A completed sample counts when delivered to the renderer. State reflects CPU lookahead. Muting preserves DMA, interrupts and filter history.

### HES selection and playback

Player 1.6 reads the initial song and checks the MPR mapping and DATA placement in HESM v0. IDs range from 0 to 255. The count is unknown and the internal list is empty. Resolve an external HES entry to supply a title and timing. Strict mode rejects overlaps and nonzero reserved fields. Compatibility mode warns and gives later DATA blocks precedence.

After probing, use open_program for the initial or chosen ID and open_entry for a playlist selection. Duration and fade each use an explicit value, then the playlist value, then the default (180 and 5 seconds respectively). The player runs resident loops or waits for interrupts after initialization and renders the built-in PSG. Playback requires VGM_ENABLE_HES and a HuC6280 sound core. Metadata remains available with execution disabled.

### KSS support

Use uncompressed KSCC or KSSX with zero or 16 extra header bytes. Standard builds use Z80 execution on little-endian systems and an AY8910 at 1,789,773 Hz. No external BIOS or resources are required. With VGM_ENABLE_KSS=OFF, probe and info still work but open_program returns VGM_UNSUPPORTED. Player 1.5 and earlier do not recognize KSS.

- MSX PSG, RAM and 8 / 16 KiB banks are supported. SEGA mode and MSX-AUDIO are unsupported.
- With RAM mode off or extra banks present, probe lists SCC:0 (SCC_PLUS) after the PSG even if the selected song never uses it. Writes to 9800h–988Fh (voices 4 and 5 share a waveform) and B800h–B8AFh (independent waveforms) control the same five voices. RAM mode only forwards writes in windows mapped to extra ROM. Hardware enable sequences are unnecessary. If automatic selection finds no built-in candidate, the track is omitted and the first SCC write fails. Explicit selection failures stop open.
- MSX FMPAC (bit 0 at 0Fh) requires YM2413:0. Select a register with the low six bits at 7Ch and write data at 7Dh. Undeclared use and reads are unsupported. Both emu2413 and ymfm.opll accept built-in and optional external patches. SCC and YM2413 each run at 3,579,545 Hz. Guest operations can fail during pull or seek even after a successful probe.
- Strict mode rejects missing data. Compatibility mode warns for a short KSCC initial payload without banks or a partial last bank, then stops on reads of missing bytes. With unknown song count, selectors 0 through 255 are accepted and some may be silent.
- INIT and each PLAY have a one-second virtual execution limit. PLAY runs at 60 Hz or 50 Hz for PAL KSSX. Deadlines missed before return are skipped with one warning per player.

## Songs and playlists (Player 1.6)

After probe, call catalog(). VGM, VGZ, S98, SPC, PSF1, MDX, FMP and ZMD have one song. A 16-byte KSSX extension declares an inclusive first to last range. Without an extension, has_count and list_count are zero. The range 0–255 describes possible selectors. Use song_at(index) for an internal list position and song_info(id) for a driver selector.

The playlist is independent of the input. This example assumes the first row references KSS. Check row.file and row.format and load the matching file in your application. resolve returns effective times and their sources before playback. Handle failures with PlayerError.

```cpp
// list_bytes: UTF-8 M3U8. kss_bytes: the first row's file, read by the application.
auto rows = vgm::Playlist::parse(list_bytes, VGM_M3U8);
auto row = rows.entry(0);
vgm::Player p;
p.probe(kss_bytes);
auto song = p.resolve(&rows, 0);
p.add_standard();
p.open_entry(p.options(), rows, 0);
```

See [CLI and playlist syntax](render.en.md) and [functions and lifetimes](player-reference.en.md).
