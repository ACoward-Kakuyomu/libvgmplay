// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/registry.hpp>
#include <vgm/format.hpp>
#include <iosfwd>
namespace vgm {
enum class Quality { linear, band_limited };
struct AutomaticLoops {};
struct UnboundedLoops {};
enum class Selection { automatic, cli_instance, config_instance, cli_chip, config_chip };
struct VoiceInfo {
    uint32_t id, kind, group, capabilities;
    std::string name;
    bool mute{}, solo{};
};
struct TrackMix {
    double gain = 1;
    bool mute{}, solo{};
};
enum class TapPoint { before, after };
struct TrackTap {
    ChipKey chip;
    TapPoint point;
    std::span<float> samples;
};
struct PlaybackEvent {
    const TypedOperation* operation; // null marks seek reset
    uint64_t file_tick;
    bool stream, replay;
};
using OperationObserver = void (*)(void*, const PlaybackEvent&) noexcept;
struct TrackInfo {
    ChipKey chip;
    Variant variant;
    std::string core_id, version, revision, license;
    Selection selection;
    bool external;
    uint64_t clock_hz, required_caps, provided_caps, rate_num, rate_den;
    uint32_t channels;
};
struct PlaybackPosition {
    uint64_t frame, play_tick, file_tick, completed_loops;
    std::optional<uint64_t> total_frames;
    bool fading, ended;
};
struct RenderOptions {
    uint32_t rate = 48000;
    // Finite counts are extra repetitions. nullopt requires limit_ticks.
    std::variant<AutomaticLoops, std::optional<uint64_t>, UnboundedLoops> loops;
    std::optional<uint64_t> limit_ticks;
    double fade_seconds = 0;
    Quality quality = Quality::band_limited;
    // Optional 8 KiB OPNA rhythm image, shared by both instances.
    std::vector<uint8_t> opna_rhythm;
    std::optional<uint32_t> opna_crc32;
    std::vector<uint8_t> opl4_rom;
    std::optional<uint32_t> opl4_crc32;
    Choices choices;
    std::map<ChipKey, double> gain;
    // Optional overrides. Empty fields select the original MIT presets.
    std::vector<uint8_t> opll_melody;
    std::vector<uint8_t> opll_rhythm;
    // Linear output gain after mixing and fade. Track taps are unaffected.
    double master_gain = 1.;
    // VRC7 accepts its own 120-byte melody override.
    std::vector<uint8_t> vrc7_melody;
    bool custom_melody{};
};
struct ProgramRender;
class Renderer {
    struct State;
    std::unique_ptr<State> state;
    Renderer();
    static Result<Renderer> open_impl(const Song&, const Registry&, const RenderOptions&, ProgramRender*);
    Status control_voice(ChipKey, uint32_t id, bool value, bool solo);

  public:
    ~Renderer();
    Renderer(Renderer&&) noexcept;
    // Borrows the immutable Song until destruction. The registry may be released.
    static Result<Renderer> open(const Song&, const Registry&, const RenderOptions& = {});
    // Borrows only the immutable routing metadata, not a command sequence.
    static Result<Renderer> open_program(const Song&, const Registry&, const RenderOptions&, ProgramRender);
    bool synchronous() const;
    // Interleaved stereo. Returns frames, zero at EOS. Discard after error.
    Result<size_t> pull(std::span<float>);
    Result<size_t> pull(std::span<float>, std::span<const TrackTap>);
    Result<std::span<const VoiceInfo>> voices(ChipKey);
    Result<vgm_voice_state_v1> voice_state(ChipKey, uint32_t id);
    vgm_status peak_info(ChipKey, std::span<const vgm_peak_info_v1>&);
    vgm_status enable_peaks(ChipKey, bool);
    vgm_status clear_peaks(ChipKey);
    vgm_status voice_peak(ChipKey, uint32_t, vgm_voice_peak_v1&);
    vgm_status pcm_state(ChipKey, uint32_t, vgm_pcm_voice_state_v1&);
    // Call pcm_state successfully for this voice first. The destination holds count samples.
    vgm_status copy_samples(ChipKey, uint32_t, uint64_t offset, uint64_t count, int16_t*);
    uint64_t playback_generation() const;
    Status set_voice_mute(ChipKey, uint32_t id, bool);
    Status set_voice_solo(ChipKey, uint32_t id, bool);
    Result<TrackMix> track_mix(ChipKey) const;
    Status set_track_gain(ChipKey, double);
    Status set_track_mute(ChipKey, bool);
    Status set_track_solo(ChipKey, bool);
    // Synchronous, non-reentrant. The event and operation are borrowed only during the call.
    void observe(OperationObserver, void* user = nullptr);
    uint32_t rate() const;
    std::span<const TrackInfo> tracks() const;
    PlaybackPosition playback_position() const;
    uint64_t frames() const; // UINT64_MAX when unbounded
    uint64_t position() const;
    uint64_t play_tick() const;
    uint64_t file_tick() const;
    // Replay from the start or a compatible PSF snapshot. Out-of-range requests preserve position.
    Status seek(uint64_t frame);
    Status seek_seconds(double seconds);
    double peak() const;
    std::span<const Diagnostic> warnings() const;
};
enum class WavFormat { s16, f32 };
Status write_wav(std::ostream&, Renderer&, WavFormat);
} // namespace vgm
