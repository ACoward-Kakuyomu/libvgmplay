# Player API 1.2

[日本語](player-api.md)

[Quick start](quickstart.en.md) · [Functions and types](player-reference.en.md) · [Examples](player-guide.en.md) · [Deployment and licensing](distribution.en.md)

Starting with 1.0.0, the C ABI remains backward compatible within a major version for the same OS, CPU and calling convention. This covers `vgm_get_player_api` and shared types. The C++20 wrapper targets source compatibility. When migrating from a development build, rebuild with the released headers and libraries.

## Using an installation

For 1.1.0-rc.1 use `find_package(libvgmplay CONFIG REQUIRED)`. Versioned searches exclude RCs. For multiple installations point `libvgmplay_DIR` to the desired prefix's lib/cmake/libvgmplay and verify VERSION.txt.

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
    p.open(); // This song needs no external data.
    float stereo[1024];
    while (auto frames = p.pull(stereo)) {
        // Output the first frames * 2 samples from stereo.
    }
}
```

The C11 and C++20 examples under `share/libvgmplay/examples/player` compare the first 800 frames with playback after seeking. Use a file smaller than 64 KiB containing at least 800 frames. Pass input and raw output paths. For cpp_shared also pass the absolute shared library path to check which library loaded.

## C11 calling convention and ownership

- Include `<vgm/player.h>`. The only exported symbol is `vgm_get_player_api`. VGM_CALL is __cdecl on Windows. Use default structure packing. Request 1, 1 and reject NULL, wrong versions and short tables. The library owns the table until unload. Destroy all handles first.
- Create a handle per song and destroy it through the same table even on failure. destroy(NULL) is safe. Use one owner thread with sequential calls. Never reenter or throw from callbacks. C++ Player uses RAII. The caller-side wrapper converts failures to PlayerError. Exceptions never cross the C ABI.
- Zero-initialize sized inputs and outputs and set the first field struct_size to sizeof the type. Shorter buffers than 1.0 requires fail. defaults fills limits, options or both. Pass NULL for default probe limits or open options.
- Keep input bytes and NUL-terminated UTF-8 strings alive during the call. probe and open copy required data. Copy borrowed output strings before the next handle operation. The caller owns PCM output. Events, memory and WAV chunks are valid only during synchronous notifications. Keep user alive until unregistration or destruction.
- After a non-VGM_OK result, call last_error before another operation for status, message and locations or IDs indicated by has_source, has_chip and has_opcode. Read song and playback warnings through warning_count and warning. Use return values for invalid arguments to create, defaults and queries.

## Operations

| Task | Calls and conventions |
|---|---|
| Register and select | add_standard, load trusted absolute paths, enumerate combinations with core_count and core. choose takes a chip and instance or VGM_PLAYER_ALL_INSTANCES. Explicit failures have no fallback. |
| Read | probe holds one VGM or VGZ. info, chip and warning work without registered cores. C++ defaults to compatibility mode. Use `player.probe(bytes, VGM_PLAYER_STRICT)` for strict mode. C requires an explicit mode. |
| vgm_player_options | defaults or C++ options() gives 48 kHz, band-limited SRC and unity gain. YM2413/VRC7 include presets. For overrides query required_bank after registration and selection. Supply 8192 OPNA bytes in opna_rhythm and set check_crc to 1 for CRC validation. Set initial_gain before open. |
| Render | After open use position, track, control, pull, seek and seek_seconds. C capacities and actual lengths count stereo frames. C++ spans count interleaved floats. Successful zero output means end. Each tap requires separate storage at least as large as the master. |
| Loop | AUTO follows the song. REPEAT uses repeats extra passes. Unlimited UNBOUNDED returns has_total=0 and total_frames=UINT64_MAX. limit_ticks counts 44100 Hz ticks, zero for no limit. |
| Monitor | Pass NULL to observe to unregister. A notification with both write and memory NULL resets on seek. Distinguish replay from stream. Use voice_count and voice to enumerate, voice_state and voice_control on supporting cores. Mute and solo take 0 or 1. |
| write_wav | Synchronously write the finite remainder as S16 or F32. Any sink result other than VGM_OK stops with VGM_SINK_ERROR. |

The DAC stream limit defaults to 2^30 writes per session even for unlimited playback. At 88,200 writes per second it lasts about 3 hours 23 minutes. All streams and channel selections count. For long sessions adjust `vgm_player_limits.stream_writes` at probe time.

After probe, call Player::volume(i) for each chip index to inspect file gains and the built-in SSG correction without opening a core. See the [volume reference](player-reference.en.md). This requires Player ABI 1.1. Released 1.0 clients still receive the original table.

## Voice support (optional extension 1.0)

All 48 IDs support host track controls and PCM capture. Twenty-five standard cores expose voice state. Four also support controls. Query VGM_EXT_VOICE for external cores. See the [extension contract](plugin-sdk.en.md).

For C140 variants, MultiPCM and RF5C68/164, [PCM voice observation](player-reference.en.md) also provides sample position, playback speed and sample access. Speed is not a pitch in Hz.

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

#### Saving and correcting PCM pitch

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
| tetorica.nes | 0/1 Pulse, 2 Triangle, 3 Noise, 4 DMC, 5 Wave only with FDS | Active from gates and lengths, Pulse/Triangle base Hz, internal volume except Triangle, DMC read address | Before APU nonlinear lookup or FDS addition |
| mame.c140 | System 2 and 21 use 0–23, ASIC219 uses 0–15 | LEVEL is the larger channel volume, PAN indicates routes. Zero frequency clears ACTIVE. ASIC219 noise has no sample. | Read only |
| mame.multipcm | 0–27 in slot order | Current TL, pan routes and key state. ACTIVE includes release. | Read only |
| mame.rf5c68 / mame.rf5c164 | 0–7 each | Volume register and pan routes. KEY_ON is the channel gate, ACTIVE requires global enable too. | Read only |
| mame.pokey | IDs 0–3 | LEVEL gives the four AUDC volume bits. ACTIVE requires nonzero volume and either running counters or Volume Only. Directly clocked pure tones support base Hz. | Read only |
| mame.huc6280 | IDs 0–5 | LEVEL gives the five volume bits. PAN reflects master and channel balance. ACTIVE requires enabled output and a nonzero route. | Read only |
| mame.scc | SCC and SCC+ waves 0–4 | KEY_ON reflects the key mask. LEVEL gives the low four volume bits. Period values above 8 have valid Hz. ACTIVE also requires key on and nonzero volume. | Read only |
| emu2149 | AY8910, YM2149 and AY8914 channels A–C use IDs 0–2 | Gate, pan, base Hz and LEVEL from the low five volume register bits (six for AY8914) | Read only |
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
- voice_state(key, id).time is core time. Changes start with newly generated PCM. Lookahead, device queues and shared NES filter history may retain old sound. Muting keeps computation running. Seeking replays from the beginning with current settings, without replaying past control changes.
- Use only valid_fields. Base Hz comes from clock and period registers and excludes effects such as vibrato. Level means PSG/FM attenuation, NES Pulse/Noise volume, DMC DAC value or FDS gain. Measured peaks are unavailable. Nonlinear mixing can make isolated sums differ from the mix.

## Patches

Set open options. Use melody_mode = 1 for custom melodies and opll_rhythm to replace YM2413 percussion. See [version and argument checks](player-reference.en.md) and [examples](player-guide.en.md). Core license fields cover code. Track external asset terms separately.
