// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/player.h>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <string_view>
#include <string>

namespace vgm {
// Borrow one 120-byte bank until open, open_program or open_entry returns.
inline void set_opll_melody(vgm_player_options& options, std::span<const uint8_t> bytes) {
    options.opll_melody = {bytes.data(), bytes.size()};
    options.melody_mode = VGM_PLAYER_MELODY_CUSTOM;
}
inline void set_vrc7_melody(vgm_player_options& options, std::span<const uint8_t> bytes) {
    options.vrc7_melody = {bytes.data(), bytes.size()};
    options.melody_mode = VGM_PLAYER_MELODY_CUSTOM;
}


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

struct SongInfo {
    uint32_t song_id;
    uint64_t valid_fields;
    std::string title, artist;
    uint64_t duration_ms, fade_ms, intro_ms, loop_ms;
    uint32_t repeat_count, raw_type;
    uint32_t title_source, artist_source, duration_source, fade_source;
    uint32_t intro_source, loop_source, repeat_source, type_source;

    explicit SongInfo(const vgm_player_song& s)
        : song_id(s.song_id), valid_fields(s.valid_fields), title(text(s.title)), artist(text(s.artist)),
          duration_ms(s.duration_ms), fade_ms(s.fade_ms), intro_ms(s.intro_ms), loop_ms(s.loop_ms),
          repeat_count(s.repeat_count), raw_type(s.raw_type), title_source(s.title_source),
          artist_source(s.artist_source), duration_source(s.duration_source), fade_source(s.fade_source),
          intro_source(s.intro_source), loop_source(s.loop_source), repeat_source(s.repeat_source),
          type_source(s.type_source) {}
  private:
    friend class Playlist;
    static std::string text(vgm_player_bytes b) {
        return b.size ? std::string(reinterpret_cast<const char*>(b.data), size_t(b.size)) : std::string{};
    }
};

struct PlaylistEntry {
    std::string file, format, number;
    bool has_song;
    SongInfo song;
};

class Playlist {
    friend class Player;
    const vgm_player_song_api_v1* api_;
    vgm_playlist* handle_{};
    explicit Playlist(const vgm_player_song_api_v1* api) : api_(api) {}
    static const vgm_player_song_api_v1* table(const vgm_player_api_v1* player) {
        auto* a = player && player->struct_size >= sizeof(*player) && player->songs ? player->songs(1,0) : nullptr;
        if (!a || a->struct_size < sizeof(*a) || a->major != 1 || a->minor ||
            !a->catalog || !a->song_at || !a->song_info || !a->parse_playlist || !a->destroy_playlist ||
            !a->playlist_count || !a->playlist_entry || !a->resolve || !a->open_entry) {
            vgm_player_diagnostic d{};
            d.struct_size = sizeof(d);
            d.status = VGM_UNSUPPORTED;
            d.message = "Song API unavailable";
            throw PlayerError(d);
        }
        return a;
    }
  public:
    Playlist(const Playlist&) = delete;
    Playlist& operator=(const Playlist&) = delete;
    Playlist(Playlist&& other) noexcept : api_(other.api_), handle_(std::exchange(other.handle_,nullptr)) {}
    ~Playlist() { api_->destroy_playlist(handle_); }

    static Playlist parse(std::span<const uint8_t> bytes, uint32_t encoding) {
        Playlist list(table(vgm_get_player_api(VGM_PLAYER_MAJOR,VGM_PLAYER_MINOR)));
        vgm_playlist_diagnostic d{};
        d.struct_size=sizeof(d);
        auto rc=list.api_->parse_playlist({bytes.data(),bytes.size()},encoding,&list.handle_,&d);
        if (rc != VGM_OK) {
            vgm_player_diagnostic error{};
            error.struct_size=sizeof(error);
            error.status=rc;
            error.has_source=1;
            error.offset=d.offset;
            auto message="playlist line " + std::to_string(d.line) + ": " + (d.message ? d.message : "parse error");
            error.message=message.c_str();
            throw PlayerError(error);
        }
        return list;
    }
    uint32_t size() const {
        uint32_t n{};
        if (api_->playlist_count(handle_,&n)!=VGM_OK)
            throw std::logic_error("invalid playlist");
        return n;
    }
    PlaylistEntry entry(uint32_t index) const {
        vgm_playlist_entry e{};
        e.struct_size=sizeof(e);
        if (auto rc=api_->playlist_entry(handle_,index,&e); rc!=VGM_OK) {
            vgm_player_diagnostic d{};
            d.struct_size=sizeof(d);
            d.status=rc;
            d.message="playlist index out of range";
            throw PlayerError(d);
        }
        return {SongInfo::text(e.file),SongInfo::text(e.format),SongInfo::text(e.number),
                e.has_song!=0,SongInfo(e.song)};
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
    auto format_info() const { return get<vgm_player_format_info>(api_->format_info); }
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
    auto catalog() const { return get<vgm_player_catalog>(song_api()->catalog); }
    SongInfo song_info(uint32_t id) const { return SongInfo(get<vgm_player_song>(song_api()->song_info,id)); }
    SongInfo song_at(uint32_t index) const { return SongInfo(get<vgm_player_song>(song_api()->song_at,index)); }
    SongInfo resolve(const Playlist* list = nullptr, uint32_t index = 0,
                     vgm_player_program_options program = {}) const {
        program.struct_size = sizeof(program);
        return SongInfo(get<vgm_player_song>(song_api()->resolve, list ? list->handle_ : nullptr, index, &program));
    }
    void open_entry(const vgm_player_options& options, const Playlist& list, uint32_t index,
                    vgm_player_program_options program = {}) {
        program.struct_size = sizeof(program);
        check(song_api()->open_entry(handle_, &options, &program, list.handle_, index));
    }
    auto nsf_mix() const { return get<vgm_player_nsf_mix>(api_->nsf_mix); }
    auto program_info() const { return get<vgm_player_program_info>(api_->program_info); }
    auto resource_name(uint32_t index) const { return get<vgm_player_resource>(api_->resource_name, index); }
    void add_resource(std::string_view name, std::span<const uint8_t> bytes) {
        check(api_->add_resource(handle_, {reinterpret_cast<const uint8_t*>(name.data()), name.size()},
                                 {bytes.data(), bytes.size()}));
    }
    void open_program(const vgm_player_options& options, vgm_player_program_options program = {}) {
        program.struct_size = sizeof(program);
        check(api_->open_program(handle_, &options, &program));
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
    const vgm_player_song_api_v1* song_api() const {
        return Playlist::table(api_);
    }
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
