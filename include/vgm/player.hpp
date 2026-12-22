// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/player.h>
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
    void observe(vgm_player_observer fn, void* user) { check(api_->observe(handle_, fn, user)); }
    uint32_t voice_count(vgm_player_key key) const {
        uint32_t n{};
        check(api_->voice_count(handle_, key, &n));
        return n;
    }
    auto voice(vgm_player_key key, uint32_t index) const {
        return get<vgm_player_voice>(api_->voice, key, index);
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
