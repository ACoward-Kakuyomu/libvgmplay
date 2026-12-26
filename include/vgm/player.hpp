// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/player.h>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace vgm {
class PlayerError : public std::runtime_error {
    vgm_player_diagnostic detail_;
  public:
    explicit PlayerError(vgm_player_diagnostic d)
        : std::runtime_error(d.message ? d.message : ""), detail_(d) {
        detail_.message = nullptr;
    }
    vgm_player_diagnostic diagnostic() const noexcept {
        auto d = detail_;
        d.message = what();
        return d;
    }
};

class Player {
    const vgm_player_api_v1* api_;
    vgm_player* handle_{};

    void check(vgm_status status) const {
        if (status == VGM_OK)
            return;
        vgm_player_diagnostic d{};
        d.struct_size = sizeof(d);
        if (!handle_ || api_->last_error(handle_, &d) != VGM_OK || d.status != status) {
            d.status = status;
            d.message = "player API request failed";
        }
        throw PlayerError(d);
    }

    template<class T, class F, class... Args> T get(F fn, Args... args) const {
        T out{};
        out.struct_size = sizeof(out);
        check(fn(handle_, args..., &out));
        return out;
    }

  public:
    Player() : api_(vgm_get_player_api(VGM_PLAYER_MAJOR, VGM_PLAYER_MINOR)) {
        if (!api_ || api_->struct_size < sizeof(*api_) || api_->minor != VGM_PLAYER_MINOR || api_->major != VGM_PLAYER_MAJOR)
            throw std::runtime_error("incompatible Player ABI");
        check(api_->create(&handle_));
    }
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;
    Player(Player&& other) noexcept : api_(other.api_), handle_(std::exchange(other.handle_, nullptr)) {}
    ~Player() { api_->destroy(handle_); }

    vgm_player_options options() const {
        vgm_player_options o{};
        o.struct_size = sizeof(o);
        check(api_->defaults(nullptr, &o));
        return o;
    }
    vgm_player_limits limits() const {
        vgm_player_limits l{};
        l.struct_size = sizeof(l);
        check(api_->defaults(&l, nullptr));
        return l;
    }
    void add_standard() { check(api_->add_standard(handle_)); }
    void load(const char* path) { check(api_->load(handle_, path)); }
    uint64_t core_count() const { return api_->core_count(handle_); }
    auto core(uint64_t i) const { return get<vgm_player_core>(api_->core, i); }
    void probe(std::span<const uint8_t> bytes, uint32_t mode = VGM_PLAYER_COMPAT,
               const vgm_player_limits* limits = nullptr) {
        check(api_->probe(handle_, {bytes.data(), bytes.size()}, mode, limits));
    }
    auto info() const { return get<vgm_player_info>(api_->info); }
    auto chip(uint64_t i) const { return get<vgm_player_chip>(api_->chip, i); }
    auto volume(uint64_t i) const { return get<vgm_player_volume>(api_->volume, i); }
    void choose(vgm_player_key key, const char* id, bool config = false) {
        check(api_->choose(handle_, key, id, config));
    }
    void initial_gain(vgm_player_key key, double gain) { check(api_->initial_gain(handle_, key, gain)); }
    uint32_t required_bank() const {
        uint32_t bank{};
        check(api_->required_bank(handle_, &bank));
        return bank;
    }
    void open() { check(api_->open(handle_, nullptr)); }
    void open(const vgm_player_options& o) { check(api_->open(handle_, &o)); }
    void open(const vgm_player_options& o, std::span<const uint8_t> opl4_rom,
              std::optional<uint32_t> expected_crc32 = std::nullopt) {
        check(api_->open_with_opl4_rom(handle_, &o, {opl4_rom.data(), opl4_rom.size()},
                                       expected_crc32 ? &*expected_crc32 : nullptr));
    }
    auto position() const { return get<vgm_player_position>(api_->position); }
    size_t pull(std::span<float> samples, std::span<const vgm_player_tap> taps = {}) {
        if (samples.size() % 2 || taps.size() > UINT32_MAX)
            throw std::invalid_argument("invalid stereo or tap count");
        uint64_t frames{};
        check(api_->pull(handle_, samples.data(), samples.size() / 2, &frames, taps.data(), uint32_t(taps.size())));
        return size_t(frames);
    }
    void seek(uint64_t frame) { check(api_->seek(handle_, frame)); }
    void seek_seconds(double seconds) { check(api_->seek_seconds(handle_, seconds)); }
    auto track(uint64_t i) const { return get<vgm_player_track>(api_->track, i); }
    void control(vgm_player_key key, uint32_t field, double value) {
        check(api_->control(handle_, key, field, value));
    }
    void observe(vgm_player_observer fn, void* user = nullptr) { check(api_->observe(handle_, fn, user)); }
    uint32_t peak_count(vgm_player_key key) const {
        uint32_t n{};
        check(peak_api()->count(handle_, key, &n));
        return n;
    }
    auto peak_info(vgm_player_key key, uint32_t index) const {
        return get<vgm_peak_info_v1>(peak_api()->info, key, index);
    }
    void enable_peaks(vgm_player_key key, bool enabled) {
        check(peak_api()->enable(handle_, key, enabled));
    }
    auto voice_peak(vgm_player_key key, uint32_t id) const {
        return get<vgm_voice_peak_v1>(peak_api()->read, key, id);
    }
    void clear_peaks(vgm_player_key key) { check(peak_api()->clear(handle_, key)); }
    uint32_t voice_count(vgm_player_key key) const {
        uint32_t n{};
        check(api_->voice_count(handle_, key, &n));
        return n;
    }
    auto voice(vgm_player_key key, uint32_t index) const {
        return get<vgm_player_voice>(api_->voice, key, index);
    }
  private:
    const vgm_player_peak_api_v1* peak_api() const {
        auto* a = api_->peaks ? api_->peaks(1, 0) : nullptr;
        if (!a || a->struct_size < sizeof(*a) || a->major != 1 || a->minor || a->reserved ||
            !a->count || !a->info || !a->enable || !a->read || !a->clear)
            check_pcm(VGM_UNSUPPORTED, "Voice Peak API unavailable");
        return a;
    }
    static void check_pcm(vgm_status rc, const char* message) {
        if (rc != VGM_OK) {
            vgm_player_diagnostic d{};
            d.struct_size = sizeof(d);
            d.status = rc;
            d.message = message;
            throw PlayerError(d);
        }
    }
    const vgm_player_pcm_api_v1* pcm_api() const {
        const auto* pcm = api_->pcm ? api_->pcm(1, 0) : nullptr;
        if (!pcm || pcm->struct_size < sizeof(*pcm) || pcm->major != 1 || pcm->minor || pcm->reserved ||
            !pcm->identify_copy || !pcm->state || !pcm->copy || !pcm->identify || !pcm->observe || !pcm->relative ||
            !pcm->define_reference || !pcm->define_cycles || !pcm->resolve || !pcm->analyze)
            check_pcm(VGM_UNSUPPORTED, "PCM API unavailable");
        return pcm;
    }

  public:
    auto analyze_pcm(const vgm_pcm_voice_state_v1& state, std::span<const int16_t> samples) const {
        vgm_player_pcm_definition out{};
        out.struct_size = sizeof(out);
        check_pcm(pcm_api()->analyze(&state, samples.data(), samples.size(), &out), "PCM analysis failed");
        return out;
    }
    auto define_reference(const vgm_player_sample_key& key, const vgm_pcm_voice_state_v1& s,
                          double hz, double samples_per_second) const {
        vgm_player_pcm_definition out{};
        out.struct_size = sizeof(out);
        check_pcm(pcm_api()->define_reference(&key, &s, hz, samples_per_second, &out), "invalid PCM reference");
        return out;
    }
    auto define_cycles(const vgm_player_sample_key& key, const vgm_pcm_voice_state_v1& s, double cycles) const {
        vgm_player_pcm_definition out{};
        out.struct_size = sizeof(out);
        check_pcm(pcm_api()->define_cycles(&key, &s, cycles, &out), "invalid PCM cycles per sample");
        return out;
    }
    auto resolve_pcm(const vgm_player_sample_key& key, const vgm_pcm_voice_state_v1& s,
                     const vgm_player_pcm_definition& definition, double a4_hz = 440.) const {
        vgm_player_pcm_pitch out{};
        out.struct_size = sizeof(out);
        check_pcm(pcm_api()->resolve(&key, &s, &definition, a4_hz, &out), "invalid or inapplicable PCM definition");
        return out;
    }
    double relative(const vgm_player_sample_key& current, double speed,
                    const vgm_player_sample_key& reference, double reference_speed) const {
        double semitones{};
        auto rc = pcm_api()->relative(&current, speed, &reference, reference_speed, &semitones);
        check_pcm(rc, "relative pitch requires matching PCM samples and positive speeds");
        return semitones;
    }
    auto pcm_state(vgm_player_key key, uint32_t id) const {
        return get<vgm_player_pcm_state>(pcm_api()->state, key, id);
    }
    void copy_samples(const vgm_player_pcm_state& ticket, uint64_t offset, std::span<int16_t> dst) const {
        uint64_t needed{};
        check(pcm_api()->copy(handle_, &ticket, offset, dst.size(), dst.data(), dst.size(), &needed));
    }
    auto identify(const vgm_player_pcm_state& ticket) const {
        return get<vgm_player_sample_key>(pcm_api()->identify, &ticket);
    }
    void observe_pcm(vgm_player_pcm_observer fn, void* user = nullptr) {
        check(pcm_api()->observe(handle_, fn, user));
    }
    auto identify_copy(uint32_t format, std::span<const int16_t> samples) const {
        const auto* pcm = pcm_api();
        vgm_player_sample_key out{};
        out.struct_size = sizeof(out);
        auto rc = pcm->identify_copy(format, samples.data(), samples.size(), &out);
        check_pcm(rc, "PCM sample identification failed");
        return out;
    }
    auto pitch(const vgm_voice_state_v1& state, double a4_hz = 440.) const {
        return get<vgm_player_pitch>(api_->pitch, &state, a4_hz);
    }
    auto voice_state(vgm_player_key key, uint32_t id) const {
        return get<vgm_voice_state_v1>(api_->voice_state, key, id);
    }
    void voice_control(vgm_player_key key, uint32_t id, uint32_t field, bool enabled) {
        check(api_->voice_control(handle_, key, id, field, enabled));
    }
    void write_wav(uint32_t format, vgm_player_sink sink, void* user) {
        check(api_->write_wav(handle_, format, sink, user));
    }
    uint64_t warning_count() const { return api_->warning_count(handle_); }
    auto warning(uint64_t i) const { return get<vgm_player_diagnostic>(api_->warning, i); }
};
} // namespace vgm
