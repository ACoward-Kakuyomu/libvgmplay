# Player API 1.0

[日本語](player-api.md)

[Quick start](quickstart.en.md) · [Functions and types](player-reference.en.md) · [Examples](player-guide.en.md) · [Deployment and licensing](distribution.en.md)

Starting with 1.0.0, the C ABI remains backward compatible within a major version for the same OS, CPU and calling convention. This covers `vgm_get_player_api` and shared types. The C++20 wrapper targets source compatibility. When migrating from a development build, rebuild with the released headers and libraries.

## Using an installation

Use `find_package(libvgmplay 1.0 CONFIG REQUIRED)` for a compatible 1.x release or `find_package(libvgmplay 1.0.1 EXACT CONFIG REQUIRED)` for 1.0.1 only. For multiple installations point `libvgmplay_DIR` to the desired prefix's lib/cmake/libvgmplay and verify VERSION.txt.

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

- Include `<vgm/player.h>`. The only exported symbol is `vgm_get_player_api`. VGM_CALL is __cdecl on Windows. Use default structure packing. Request 1, 0 and reject NULL, wrong versions and short tables. The library owns the table until unload. Destroy all handles first.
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

## Voice support (optional extension 1.0)

All 48 IDs support host track controls and PCM capture. Only these four standard cores provide per-voice enumeration, state and controls. Query VGM_EXT_VOICE for external cores. See the [extension contract](plugin-sdk.en.md).

| Core | voice_id and name | Available state | Mute point |
|---|---|---|---|
| emu76489 | 0–2 Tone, 3 Noise | L/R routing, attenuation, base Hz for tones with period ≥2 | Input to stereo sum |
| emu2413 | VRC7 FM 0–5 only. YM2413 FM 0–8, last three change roles in rhythm mode | Key-on, melodic base Hz, instrument and attenuation | Mono sum after voice computation |
| ymfm.opll | As for emu2413 on YM2413 | Same as emu2413 | Computes muted groups into a separate sum |
| tetorica.nes | 0/1 Pulse, 2 Triangle, 3 Noise, 4 DMC, 5 Wave only with FDS | Active from gates and lengths, Pulse/Triangle base Hz, internal volume except Triangle, DMC read address | Before APU nonlinear lookup or FDS addition |

YM2413 voice 6 becomes bass drum, 7 hi-hat/snare and 8 tom/cymbal. IDs and settings persist. Check state.kind for the current role. Paired key-on means at least one is on. Members cannot be controlled separately.

- Enumerate with voice_count(key) and voice(key, index). Mute and solo report requested settings. voice_control(key, id, field, enabled) combines them within the instance. Multiple solos are allowed, mute wins. Solo requires all voices to support muting.
- voice_state(key, id).time is core time. Changes start with newly generated PCM. Lookahead, device queues and shared NES filter history may retain old sound. Muting keeps computation running. Seeking replays from the beginning with current settings, without replaying past control changes.
- Use only valid_fields. Base Hz comes from clock and period registers and excludes effects such as vibrato. Level means PSG/FM attenuation, NES Pulse/Noise volume, DMC DAC value or FDS gain. Measured peaks are unavailable. Nonlinear mixing can make isolated sums differ from the mix.

## Patches

Set open options. Use melody_mode = 1 for custom melodies and opll_rhythm to replace YM2413 percussion. See [version and argument checks](player-reference.en.md) and [examples](player-guide.en.md). Core license fields cover code. Track external asset terms separately.
