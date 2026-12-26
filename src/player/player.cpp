// SPDX-License-Identifier: MIT
#include <vgm/player.h>
#include "pcm_period.hpp"
#include <vgm/render.hpp>
#include "../audio/file_volume.hpp"
#include <cstddef>
#include "../backend/opll_melody.hpp"
#include <algorithm>
#include <cmath>
#include <ostream>
#include <streambuf>

using namespace vgm;

vgm_status VGM_CALL identify_copy(uint32_t, const int16_t*, uint64_t, vgm_player_sample_key*) noexcept;

struct vgm_player {
    Registry registry;
    Choices choices;
    std::map<ChipKey, double> gain;
    std::optional<Song> song;
    std::optional<Renderer> renderer; // destroyed before the borrowed song
    std::vector<Diagnostic> skipped;
    std::span<const Diagnostic> playback_warnings() const {
        return renderer ? renderer->warnings() : std::span<const Diagnostic>(skipped);
    }
    Status error;
    vgm_status code{};
    vgm_player_observer observer{};
    struct Seen {
        uint32_t id;
        uint64_t trigger, material;
    };
    std::map<ChipKey, std::vector<Seen>> monitored;
    vgm_player_pcm_observer pcm_observer{};
    void* pcm_user{};
    void* user{};
};

namespace {
template<class T> bool fits(const T* out) { return out && out->struct_size >= sizeof(T); }
bool valid(vgm_player_key k) { return k.chip <= VGM_CHIP_ICS2115 && k.instance < 2; }
ChipKey key(vgm_player_key k) { return {ChipId(k.chip), uint8_t(k.instance)}; }
vgm_player_key external(ChipKey k) { return {uint32_t(k.id), k.instance}; }
vgm_status status(ErrorCode code) {
    switch (code) {
    case ErrorCode::invalid_input: return VGM_INVALID_ARGUMENT;
    case ErrorCode::unsupported: return VGM_UNSUPPORTED;
    case ErrorCode::overflow: return VGM_OVERFLOW;
    default: return VGM_CORE_ERROR;
    }
}
vgm_status fail(vgm_player& p, Diagnostic d) {
    p.error = std::move(d);
    return status(p.error->code);
}
vgm_status result(vgm_player& p, Status d) {
    return d ? fail(p, std::move(*d)) : VGM_OK;
}
template<class F> vgm_status call(vgm_player* p, F fn) noexcept {
    if (!p)
        return VGM_INVALID_ARGUMENT;
    p->error.reset();
    try {
        p->code = fn();
    } catch (const std::bad_alloc&) {
        p->code = VGM_OUT_OF_MEMORY;
    } catch (...) {
        p->code = VGM_CORE_ERROR;
    }
    return p->code;
}
void describe(const Diagnostic& d, vgm_player_diagnostic& out) {
    auto pos = d.source.value_or(FilePosition{});
    out = {sizeof(out), status(d.code), d.message.c_str(), d.source.has_value(), d.chip.has_value(),
           d.opcode.has_value(), d.opcode.value_or(0), pos.offset, pos.tick, pos.order,
           external(d.chip.value_or(ChipKey{}))};
}
vgm_status VGM_CALL last_error(const vgm_player* p, vgm_player_diagnostic* out) {
    if (!p || !fits(out))
        return VGM_INVALID_ARGUMENT;
    *out = {};
    out->struct_size = sizeof(*out);
    out->status = p->code;
    if (p->error)
        describe(*p->error, *out);
    else
        out->message = p->code == VGM_OK ? "" : p->code == VGM_OUT_OF_MEMORY ? "out of memory" :
                       p->code == VGM_SINK_ERROR ? "WAV write failed" :
                       p->code == VGM_UNSUPPORTED ? "unsupported player operation" :
                       p->code == VGM_OVERFLOW ? "player limit exceeded" :
                       p->code == VGM_FAILED_INSTANCE ? "failed player instance" :
                       p->code == VGM_CORE_ERROR ? "player failure" : "invalid player argument or state";
    return VGM_OK;
}
uint64_t VGM_CALL warning_count(const vgm_player* p) {
    if (!p || !p->song)
        return 0;
    return p->song->warnings.size() + p->playback_warnings().size();
}
vgm_status VGM_CALL warning(const vgm_player* p, uint64_t i, vgm_player_diagnostic* out) {
    if (!fits(out) || i >= warning_count(p))
        return VGM_INVALID_ARGUMENT;
    const auto& list = p->song->warnings;
    describe(i < list.size() ? list[size_t(i)] : p->playback_warnings()[size_t(i - list.size())], *out);
    return VGM_OK;
}
vgm_status VGM_CALL create(vgm_player** out) {
    if (!out)
        return VGM_INVALID_ARGUMENT;
    *out = nullptr;
    try {
        *out = new vgm_player;
        return VGM_OK;
    } catch (const std::bad_alloc&) {
        return VGM_OUT_OF_MEMORY;
    } catch (...) {
        return VGM_CORE_ERROR;
    }
}
void VGM_CALL destroy(vgm_player* p) { delete p; }
vgm_status VGM_CALL defaults(vgm_player_limits* l, vgm_player_options* o) {
    if ((!l && !o) || (l && !fits(l)) || (o && !fits(o)))
        return VGM_INVALID_ARGUMENT;
    if (l) {
        Limits x;
        *l = {sizeof(*l), x.input, x.decoded, x.gd3, x.banks, x.memory, x.commands, x.same_tick, x.stream_writes};
    }
    if (o) {
        *o = {};
        o->struct_size = sizeof(*o);
        o->rate = 48000;
        o->master_gain = 1;
    }
    return VGM_OK;
}
vgm_status VGM_CALL add_standard(vgm_player* p) {
    return call(p, [&] { return p->renderer ? VGM_INVALID_ARGUMENT : result(*p, p->registry.add_standard()); });
}
vgm_status VGM_CALL load(vgm_player* p, const char* path) {
    return call(p, [&]() -> vgm_status {
        if (p->renderer || !path)
            return VGM_INVALID_ARGUMENT;
        std::u8string utf8;
        while (*path)
            utf8.push_back(char8_t(*path++));
        return result(*p, p->registry.load(std::filesystem::path(utf8)));
    });
}
uint64_t VGM_CALL core_count(const vgm_player* p) {
    uint64_t count = 0;
    if (p)
        for (auto& f : p->registry.factories())
            count += f.descriptor.support_count;
    return count;
}
vgm_status VGM_CALL core(vgm_player* p, uint64_t i, vgm_player_core* out) {
    return call(p, [&] {
        if (!fits(out))
            return VGM_INVALID_ARGUMENT;
        for (auto& f : p->registry.factories()) {
            const auto& d = f.descriptor;
            if (i < d.support_count) {
                auto& s = d.support[i];
                *out = {sizeof(*out), s.chip_id, s.variant, bool(f.module), s.capabilities,
                        d.core_id, d.version, d.upstream_revision, d.license_spdx};
                return VGM_OK;
            }
            i -= d.support_count;
        }
        return VGM_INVALID_ARGUMENT;
    });
}
vgm_status VGM_CALL parse(vgm_player* p, vgm_player_bytes data, uint32_t mode, const vgm_player_limits* l) {
    return call(p, [&]() -> vgm_status {
        if (p->song || !data.data || data.size > PTRDIFF_MAX || mode > VGM_PLAYER_COMPAT)
            return VGM_INVALID_ARGUMENT;
        Limits limits;
        if (l) {
            if (!fits(l) || std::max({l->input, l->decoded, l->gd3, l->banks, l->memory, l->commands,
                                      l->same_tick}) > SIZE_MAX)
                return VGM_INVALID_ARGUMENT;
            limits = {size_t(l->input), size_t(l->decoded), size_t(l->gd3), size_t(l->banks),
                      size_t(l->memory), size_t(l->commands), size_t(l->same_tick), l->stream_writes};
        }
        auto song = probe({data.data, size_t(data.size)}, Mode(mode), limits);
        if (auto* d = std::get_if<Diagnostic>(&song))
            return fail(*p, std::move(*d));
        p->song.emplace(std::get<Song>(std::move(song)));
        return VGM_OK;
    });
}
vgm_status VGM_CALL info(vgm_player* p, vgm_player_info* out) {
    return call(p, [&] {
        if (!p->song || !fits(out))
            return VGM_INVALID_ARGUMENT;
        const auto& s = *p->song;
        const auto& m = s.metadata;
        *out = {sizeof(*out), m.version, m.declared_ticks, m.declared_loop, s.ticks, s.loop_ticks,
                s.chips.size(), {}};
        for (size_t i = 0; i < m.gd3.size(); ++i)
            out->gd3[i] = m.gd3[i].c_str();
        return VGM_OK;
    });
}
vgm_status VGM_CALL chip(vgm_player* p, uint64_t i, vgm_player_chip* out) {
    return call(p, [&] {
        if (!fits(out) || !p->song || i >= p->song->chips.size())
            return VGM_INVALID_ARGUMENT;
        const auto& c = p->song->chips[size_t(i)];
        *out = {sizeof(*out), uint32_t(c.variant), external(c.chip), c.clock_hz, c.required_caps};
        return VGM_OK;
    });
}
vgm_status note_from_hz(double hz, double a4, vgm_player_pitch* out) {
    const double note = 69 + 12 * (std::log2(hz) - std::log2(a4));
    if (note < -1 || note >= 128)
        return VGM_OVERFLOW;
    // Compare in Hz so rounding log2 cannot move a tie to the lower note.
    const int lower = int(std::floor(note));
    const int midi = lower + (hz >= a4 * std::exp2((lower + 0.5 - 69) / 12));
    if (midi < 0 || midi > 127)
        return VGM_OVERFLOW;
    constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const auto* name = names[midi % 12];
    *out = {sizeof(*out), uint32_t(midi), midi / 12 - 1, {name[0], name[1]}, (note - midi) * 100};
    return VGM_OK;
}
vgm_status VGM_CALL pitch(vgm_player* p, const vgm_voice_state_v1* state, double a4, vgm_player_pitch* out) {
    return call(p, [&]() -> vgm_status {
        if (!fits(state) || !fits(out) || !(state->valid_fields & VGM_VOICE_FREQUENCY) ||
            !std::isfinite(a4) || a4 <= 0 || !std::isfinite(state->frequency_hz) || state->frequency_hz <= 0)
            return VGM_INVALID_ARGUMENT;
        return note_from_hz(state->frequency_hz, a4, out);
    });
}
vgm_status VGM_CALL volume(vgm_player* p, uint64_t i, vgm_player_volume* out) {
    return call(p, [&]() -> vgm_status {
        if (!fits(out) || !p->song || i >= p->song->chips.size())
            return VGM_INVALID_ARGUMENT;
        const auto key = p->song->chips[size_t(i)].chip;
        const auto& m = p->song->metadata;
        FileLevel main, ssg;
        for (const auto& v : m.volumes)
            if (v.chip == key)
                (v.paired ? ssg : main).apply(v);
        const auto mode = [](FileLevel level) -> uint32_t {
            return (level.absolute ? VGM_VOLUME_ABSOLUTE : 0) |
                   (level.relative ? VGM_VOLUME_RELATIVE : 0);
        };
        const double master = file_master(m);
        const bool has_ssg = key.id == ChipId::ym2203 || key.id == ChipId::ym2608 || key.id == ChipId::ym2610;
        const double main_level = master * main.gain, file_paired = master * ssg.gain;
        const double paired = builtin_paired_level(p->song->mode, key.id, main_level, file_paired);
        if (!std::isfinite(main_level) || !std::isfinite(file_paired) || !std::isfinite(paired))
            return result(*p, Diagnostic{ErrorCode::invalid_input, "non-finite file volume", {}, key});
        *out = {sizeof(*out), m.volume_modifier, volume_modifier(m.volume_modifier),
                mode(main), mode(ssg), uint32_t(has_ssg), master, main.gain, ssg.gain,
                has_ssg ? 1. : 0., main_level, has_ssg ? paired : 0.};
        return VGM_OK;
    });
}
vgm_status VGM_CALL choose(vgm_player* p, vgm_player_key k, const char* id, uint32_t config) {
    return call(p, [&] {
        if (p->renderer || !id || !*id || config > 1 || k.chip > VGM_CHIP_ICS2115)
            return VGM_INVALID_ARGUMENT;
        auto& choices = config ? p->choices.config : p->choices.cli;
        bool added = k.instance == VGM_PLAYER_ALL_INSTANCES
            ? choices.chip.emplace(ChipId(k.chip), CoreId{id}).second
            : valid(k) && choices.instance.emplace(key(k), CoreId{id}).second;
        return added ? VGM_OK : VGM_INVALID_ARGUMENT;
    });
}
vgm_status VGM_CALL initial_gain(vgm_player* p, vgm_player_key k, double value) {
    return call(p, [&] {
        if (p->renderer || !valid(k) || !std::isfinite(value) || value < 0)
            return VGM_INVALID_ARGUMENT;
        p->gain[key(k)] = value;
        return VGM_OK;
    });
}
uint32_t selected_bank(vgm_player* p) {
    for (auto& req : p->song->chips) {
        if (req.chip.id != ChipId::ym2413)
            continue;
        auto* id = p->choices.requested(req.chip);
        for (auto& f : p->registry.factories()) {
            auto& d = f.descriptor;
            if ((id ? id->value == d.core_id : !f.module) && needs_opll_melody(req.chip, d.core_id) &&
                std::ranges::any_of(std::span(d.support, d.support_count),
                                    [&](auto& s) { return s.variant == uint32_t(req.variant); })) {
                return req.variant == Variant(VGM_VARIANT_VRC7) ? VGM_PLAYER_VRC7 : VGM_PLAYER_YM2413;
            }
        }
    }
    return VGM_PLAYER_NO_BANK;
}
vgm_status VGM_CALL required_bank(vgm_player* p, uint32_t* bank) {
    return call(p, [&] {
        if (!bank || !p->song)
            return VGM_INVALID_ARGUMENT;
        *bank = selected_bank(p);
        return VGM_OK;
    });
}
vgm_status open_impl(vgm_player* p, const vgm_player_options* opts, const vgm_player_bytes* rom,
                     const uint32_t* crc) {
    return call(p, [&]() -> vgm_status {
        if (!p->song || p->renderer)
            return VGM_INVALID_ARGUMENT;
        p->skipped.clear();
        RenderOptions o;
        if (rom) {
            if (!rom->data || rom->size != 0x200000)
                return VGM_INVALID_ARGUMENT;
            o.opl4_rom.assign(rom->data, rom->data + rom->size);
            if (crc)
                o.opl4_crc32 = *crc;
        }
        if (opts) {
            if (!fits(opts) || opts->loop_mode > VGM_PLAYER_UNBOUNDED || opts->quality > VGM_PLAYER_LINEAR ||
                opts->check_crc > 1 || opts->melody_mode > 1)
                return VGM_INVALID_ARGUMENT;
            o.rate = opts->rate;
            o.master_gain = opts->master_gain;
            o.fade_seconds = opts->fade_seconds;
            o.quality = opts->quality ? Quality::linear : Quality::band_limited;
            if (opts->limit_ticks)
                o.limit_ticks = opts->limit_ticks;
            if (opts->loop_mode == VGM_PLAYER_REPEAT)
                o.loops = opts->repeats;
            if (opts->loop_mode == VGM_PLAYER_UNBOUNDED)
                o.loops = UnboundedLoops{};
            if (opts->check_crc)
                o.opna_crc32 = opts->opna_crc32;
            auto copy = [](auto& dest, vgm_player_bytes src, unsigned size) {
                if (!src.size)
                    return true;
                if (src.size != size || !src.data)
                    return false;
                dest.assign(src.data, src.data + size);
                return true;
            };
            if (opts->opll_bank.size) {
                const auto bank = opts->opll_bank;
                if (!bank.data || bank.size != 144 || opts->melody_mode || opts->opll_melody.size ||
                    opts->vrc7_melody.size || opts->opll_rhythm.size)
                    return VGM_INVALID_ARGUMENT;
                o.opll_melody.assign(bank.data, bank.data + 120);
                o.opll_rhythm.assign(bank.data + 120, bank.data + 144);
                o.custom_melody = true;
            } else if (!copy(o.opll_melody, opts->opll_melody, 120) ||
                       !copy(o.vrc7_melody, opts->vrc7_melody, 120) ||
                       !copy(o.opll_rhythm, opts->opll_rhythm, 24)) {
                return VGM_INVALID_ARGUMENT;
            } else {
                o.custom_melody = opts->melody_mode != 0;
            }
            if (!copy(o.opna_rhythm, opts->opna_rhythm, 8192))
                return VGM_INVALID_ARGUMENT;
        }
        if (o.custom_melody || !o.opll_rhythm.empty() || !o.opll_melody.empty() || !o.vrc7_melody.empty()) {
            const auto bank = selected_bank(p);
            if ((!o.opll_rhythm.empty() && bank != VGM_PLAYER_YM2413) ||
                (!o.opll_melody.empty() && bank != VGM_PLAYER_YM2413) ||
                (!o.vrc7_melody.empty() && bank != VGM_PLAYER_VRC7) ||
                (o.custom_melody && o.opll_melody.empty() && o.vrc7_melody.empty()))
                return VGM_INVALID_ARGUMENT;
        }
        o.choices = p->choices;
        o.gain = p->gain;
        auto r = Renderer::open(*p->song, p->registry, o);
        if (auto* d = std::get_if<Diagnostic>(&r))
            return fail(*p, std::move(*d));
        if (!p->song->chips.empty() && std::get<Renderer>(r).tracks().empty()) {
            auto warnings = std::get<Renderer>(r).warnings();
            p->skipped.assign(warnings.begin(), warnings.end());
            return fail(*p, {ErrorCode::unsupported, "no playable tracks: all requested chips were skipped", {}, {}});
        }
        if ((o.custom_melody || !o.opll_rhythm.empty()) && std::ranges::none_of(std::get<Renderer>(r).tracks(), [](const auto& t) {
                return needs_opll_melody(t.chip, t.core_id);
            }))
            return VGM_UNSUPPORTED;
        p->renderer.emplace(std::get<Renderer>(std::move(r)));
        return VGM_OK;
    });
}
vgm_status VGM_CALL start(vgm_player* p, const vgm_player_options* opts) {
    return open_impl(p, opts, nullptr, nullptr);
}
vgm_status VGM_CALL start_opl4(vgm_player* p, const vgm_player_options* opts, vgm_player_bytes rom,
                               const uint32_t* crc) {
    return open_impl(p, opts, &rom, crc);
}
vgm_status VGM_CALL position(vgm_player* p, vgm_player_position* out) {
    return call(p, [&] {
        if (!p->renderer || !fits(out))
            return VGM_INVALID_ARGUMENT;
        auto& r = *p->renderer;
        auto current = r.playback_position();
        *out = {sizeof(*out), r.rate(), current.fading, current.ended, current.frame, current.play_tick,
                current.file_tick, current.completed_loops, current.total_frames.value_or(UINT64_MAX),
                r.tracks().size(), r.peak(), current.total_frames.has_value()};
        return VGM_OK;
    });
}
vgm_status VGM_CALL pull(vgm_player* p, float* stereo, uint64_t n, uint64_t* frames,
                         const vgm_player_tap* taps, uint32_t count) {
    if (frames)
        *frames = 0;
    return call(p, [&]() -> vgm_status {
        constexpr uint64_t max_frames = PTRDIFF_MAX / (2 * sizeof(float));
        if (!p->renderer || !frames || !stereo || !n || n > max_frames || (count && !taps))
            return VGM_INVALID_ARGUMENT;
        std::vector<TrackTap> buffers;
        buffers.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& t = taps[i];
            if (!valid(t.key) || t.point > VGM_PLAYER_AFTER || !t.samples || t.capacity_frames < n ||
                t.capacity_frames > max_frames)
                return VGM_INVALID_ARGUMENT;
            buffers.push_back({key(t.key), TapPoint(t.point), {t.samples, size_t(t.capacity_frames * 2)}});
        }
        auto got = p->renderer->pull({stereo, size_t(n * 2)}, buffers);
        if (auto* d = std::get_if<Diagnostic>(&got))
            return fail(*p, std::move(*d));
        *frames = std::get<size_t>(got);
        return VGM_OK;
    });
}
vgm_status VGM_CALL track(vgm_player* p, uint64_t i, vgm_player_track* out) {
    return call(p, [&]() -> vgm_status {
        if (!fits(out) || !p->renderer || i >= p->renderer->tracks().size())
            return VGM_INVALID_ARGUMENT;
        const auto& t = p->renderer->tracks()[size_t(i)];
        auto mix = p->renderer->track_mix(t.chip);
        if (auto* d = std::get_if<Diagnostic>(&mix))
            return fail(*p, std::move(*d));
        auto m = std::get<TrackMix>(mix);
        *out = {sizeof(*out), uint32_t(t.selection), t.channels, external(t.chip),
                {sizeof(out->core), uint32_t(t.chip.id), uint32_t(t.variant), t.external, t.provided_caps,
                 t.core_id.c_str(), t.version.c_str(), t.revision.c_str(), t.license.c_str()},
                t.clock_hz, t.required_caps, t.rate_num, t.rate_den, m.gain, m.mute, m.solo};
        return VGM_OK;
    });
}
vgm_status VGM_CALL control(vgm_player* p, vgm_player_key k, uint32_t field, double x) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !valid(k))
            return VGM_INVALID_ARGUMENT;
        auto& r = *p->renderer;
        if (field == VGM_PLAYER_GAIN)
            return result(*p, r.set_track_gain(key(k), x));
        if (x != 0 && x != 1)
            return VGM_INVALID_ARGUMENT;
        if (field == VGM_PLAYER_MUTE)
            return result(*p, r.set_track_mute(key(k), x != 0));
        if (field == VGM_PLAYER_SOLO)
            return result(*p, r.set_track_solo(key(k), x != 0));
        return VGM_INVALID_ARGUMENT;
    });
}
vgm_status snapshot(vgm_player& p, vgm_player_key k, uint32_t id, vgm_player_pcm_state& out) {
    if (!p.renderer || !valid(k))
        return VGM_INVALID_ARGUMENT;
    out = {sizeof(out), 0, k, &p, p.renderer->playback_generation(), {}};
    return p.renderer->pcm_state(key(k), id, out.state);
}
vgm_status finish_seek(vgm_player& p, Status error) {
    if (error)
        return result(p, std::move(error));
    // Reset counters need not start at zero, even on tracks without replay writes.
    for (auto& [chip, voices] : p.monitored)
        for (auto& seen : voices) {
            vgm_player_pcm_state now{};
            if (snapshot(p, external(chip), seen.id, now) == VGM_OK)
                seen = {seen.id, now.state.trigger, now.state.material};
        }
    return VGM_OK;
}
vgm_status VGM_CALL seek(vgm_player* p, uint64_t frame) {
    return call(p, [&] { return p->renderer ? finish_seek(*p, p->renderer->seek(frame)) : VGM_INVALID_ARGUMENT; });
}
vgm_status VGM_CALL seconds(vgm_player* p, double time) {
    return call(p, [&] { return p->renderer ? finish_seek(*p, p->renderer->seek_seconds(time)) : VGM_INVALID_ARGUMENT; });
}
vgm_status VGM_CALL pcm_state(vgm_player* p, vgm_player_key k, uint32_t id, vgm_player_pcm_state* out) {
    return call(p, [&]() -> vgm_status {
        if (!fits(out))
            return VGM_INVALID_ARGUMENT;
        return snapshot(*p, k, id, *out);
    });
}
vgm_status current(vgm_player& p, const vgm_player_pcm_state* t, vgm_player_pcm_state& now) {
    if (!fits(t) || t->reserved || !fits(&t->state) || t->owner != &p || !p.renderer || t->playback != p.renderer->playback_generation())
        return VGM_INVALID_ARGUMENT;
    auto rc = snapshot(p, t->key, t->state.voice_id, now);
    if (rc != VGM_OK)
        return rc;
    if (now.state.trigger != t->state.trigger || now.state.material != t->state.material)
        return VGM_INVALID_ARGUMENT;
    return now.state.valid_fields & VGM_PCM_RANGE ? VGM_OK : VGM_UNSUPPORTED;
}
vgm_status read_range(vgm_player& p, const vgm_player_pcm_state* ticket, uint64_t offset, uint64_t count,
                      int16_t* dst, uint64_t capacity) {
    if (!count || count > PTRDIFF_MAX / sizeof(int16_t) || offset > UINT64_MAX - count)
        return VGM_INVALID_ARGUMENT;
    vgm_player_pcm_state now{};
    auto rc = current(p, ticket, now);
    if (rc != VGM_OK)
        return rc;
    if ((now.state.valid_fields & VGM_PCM_COMPLETE) && offset + count > now.state.length)
        return VGM_INVALID_ARGUMENT;
    if (capacity < count)
        return VGM_OVERFLOW;
    if (!dst)
        return VGM_INVALID_ARGUMENT;
    return p.renderer->copy_samples(key(now.key), now.state.voice_id, offset, count, dst);
}
vgm_status VGM_CALL read_event(const vgm_player_pcm_state* ticket, uint64_t offset, uint64_t count, int16_t* dst) noexcept try {
    // The borrowed ticket is only valid inside the synchronous notification.
    if (!fits(ticket) || !ticket->owner)
        return VGM_INVALID_ARGUMENT;
    return read_range(*ticket->owner, ticket, offset, count, dst, count);
} catch (const std::bad_alloc&) {
    return VGM_OUT_OF_MEMORY;
} catch (...) {
    return VGM_CORE_ERROR;
}
vgm_status VGM_CALL copy_samples(vgm_player* p, const vgm_player_pcm_state* ticket, uint64_t offset,
                                 uint64_t count, int16_t* dst, uint64_t capacity, uint64_t* needed) {
    return call(p, [&]() -> vgm_status {
        if (!needed || !count)
            return VGM_INVALID_ARGUMENT;
        *needed = count;
        return read_range(*p, ticket, offset, count, dst, capacity);
    });
}
vgm_status VGM_CALL identify(vgm_player* p, const vgm_player_pcm_state* t, vgm_player_sample_key* out) {
    return call(p, [&]() -> vgm_status {
        if (!fits(out))
            return VGM_INVALID_ARGUMENT;
        vgm_player_pcm_state now{};
        auto rc = current(*p, t, now);
        if (rc != VGM_OK)
            return rc;
        const auto& s = now.state;
        if (!(s.valid_fields & VGM_PCM_COMPLETE))
            return VGM_UNSUPPORTED;
        if (s.length > std::vector<int16_t>().max_size())
            return VGM_OVERFLOW;
        std::vector<int16_t> samples(size_t(s.length));
        rc = p->renderer->copy_samples(key(now.key), s.voice_id, 0, s.length, samples.data());
        if (rc != VGM_OK)
            return rc;
        return identify_copy(s.format, samples.data(), s.length, out);
    });
}
void notify(void* data, const PlaybackEvent& e) noexcept {
    auto& p = *static_cast<vgm_player*>(data);
    if (p.pcm_observer && e.operation && !e.replay) {
        auto k = e.operation->chip;
        auto it = p.monitored.find(k);
        if (it != p.monitored.end())
            for (auto& seen : it->second) {
                vgm_player_pcm_state t{};
                if (snapshot(p, external(k), seen.id, t) != VGM_OK)
                    continue;
                auto& s = t.state;
                if (s.trigger == seen.trigger && s.material == seen.material)
                    continue;
                seen = {seen.id, s.trigger, s.material};
                if (s.valid_fields & VGM_PCM_RANGE)
                    p.pcm_observer(p.pcm_user, &t, read_event);
            }
    }
    if (!p.observer)
        return;
    vgm_player_event event{};
    event.struct_size = sizeof(event);
    event.file_tick = e.file_tick;
    event.stream = e.stream;
    event.replay = e.replay;
    vgm_write_v1 write{};
    vgm_memory_v1 memory{};
    if (auto* op = e.operation) {
        event.time = {op->time.tick, op->time.frac, 0};
        event.key = external(op->chip);
        event.variant = uint32_t(op->variant);
        event.offset = op->source.offset;
        event.source_tick = op->source.tick;
        event.order = op->source.order;
        if (auto* w = std::get_if<RegisterWrite>(&op->payload)) {
            write = {sizeof(write), uint32_t(w->kind), w->port, w->address, w->value, w->width_bits, 0, 0};
            event.write = &write;
        } else {
            auto& m = std::get<MemoryWrite>(op->payload);
            memory = {sizeof(memory), uint32_t(m.region), m.region_id, 0, m.image_size, m.address,
                      m.bytes.size(), reinterpret_cast<const uint8_t*>(m.bytes.data())};
            event.memory = &memory;
        }
    }
    p.observer(p.user, &event);
}
vgm_status VGM_CALL observe(vgm_player* p, vgm_player_observer fn, void* user) {
    return call(p, [&] {
        if (!p->renderer)
            return VGM_INVALID_ARGUMENT;
        p->observer = fn;
        p->user = user;
        p->renderer->observe((fn || p->pcm_observer) ? notify : nullptr, p);
        return VGM_OK;
    });
}
vgm_status VGM_CALL observe_pcm(vgm_player* p, vgm_player_pcm_observer fn, void* user) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer)
            return VGM_INVALID_ARGUMENT;
        decltype(p->monitored) watched;
        if (fn) {
            for (auto& track : p->renderer->tracks()) {
                auto result = p->renderer->voices(track.chip);
                auto list = std::get_if<std::span<const VoiceInfo>>(&result);
                if (!list)
                    continue;
                for (auto& voice : *list) {
                    if (voice.kind != VGM_VOICE_PCM)
                        continue;
                    vgm_player_pcm_state now{};
                    auto rc = snapshot(*p, external(track.chip), voice.id, now);
                    if (rc == VGM_UNSUPPORTED)
                        continue;
                    if (rc != VGM_OK)
                        return rc;
                    watched[track.chip].push_back({voice.id, now.state.trigger, now.state.material});
                }
            }
            if (watched.empty())
                return VGM_UNSUPPORTED;
        }
        p->monitored = std::move(watched);
        p->pcm_user = user;
        p->pcm_observer = fn;
        p->renderer->observe((fn || p->observer) ? notify : nullptr, p);
        return VGM_OK;
    });
}
bool valid_key(const vgm_player_sample_key* k) {
    return fits(k) && k->schema == 1 && k->decoder_version == 1 && k->sample_count &&
           k->format >= VGM_PCM_SIGNED_8 && k->format <= VGM_PCM_MULTIPCM_12;
}
bool same_sample(const vgm_player_sample_key& a, const vgm_player_sample_key& b) {
    return a.format == b.format && a.sample_count == b.sample_count && std::ranges::equal(a.sha256, b.sha256);
}
bool complete_scope(const vgm_pcm_voice_state_v1* s, uint64_t count) {
    constexpr unsigned required = VGM_PCM_RANGE | VGM_PCM_COMPLETE | VGM_PCM_START | VGM_PCM_END;
    return fits(s) && (s->valid_fields & required) == required &&
           s->origin <= s->start && s->start < s->end && s->end - s->origin == s->length &&
           s->length == count &&
           (!(s->valid_fields & VGM_PCM_LOOP) || (s->origin <= s->loop && s->loop < s->end));
}
bool valid_scope(const vgm_player_sample_key* k, const vgm_pcm_voice_state_v1* s) {
    return valid_key(k) && complete_scope(s, k->sample_count) && s->format == k->format;
}
vgm_player_pcm_definition definition_scope(const vgm_player_sample_key& key, const vgm_pcm_voice_state_v1& s,
                                           uint32_t source) {
    const bool loop = (s.valid_fields & VGM_PCM_LOOP) != 0;
    vgm_player_pcm_definition d{};
    d.struct_size = sizeof(d);
    d.source = source;
    d.key = key;
    d.key.struct_size = sizeof(d.key);
    d.start = s.start - s.origin;
    d.has_loop = loop;
    d.loop = loop ? s.loop - s.origin : 0;
    return d;
}
vgm_status make_definition(const vgm_player_sample_key* k, const vgm_pcm_voice_state_v1* s,
                           uint32_t source, double cycles, vgm_player_pcm_definition* out) {
    if (!fits(out) || !valid_scope(k, s) || !std::isfinite(cycles) || cycles <= 0)
        return VGM_INVALID_ARGUMENT;
    *out = definition_scope(*k, *s, source);
    out->cycles_per_sample = cycles;
    out->has_pitch = 1;
    return VGM_OK;
}
vgm_status VGM_CALL define_reference(const vgm_player_sample_key* k, const vgm_pcm_voice_state_v1* s,
                                     double hz, double rate, vgm_player_pcm_definition* out) {
    if (!std::isfinite(rate) || rate <= 0 || !std::isfinite(hz) || hz <= 0)
        return VGM_INVALID_ARGUMENT;
    return make_definition(k, s, VGM_PCM_REFERENCE, hz / rate, out);
}
vgm_status VGM_CALL define_cycles(const vgm_player_sample_key* k, const vgm_pcm_voice_state_v1* s,
                                  double cycles, vgm_player_pcm_definition* out) {
    return make_definition(k, s, VGM_PCM_EXTERNAL_ANALYSIS, cycles, out);
}
constexpr uint32_t analysis_version = 1;
constexpr uint64_t analysis_limit = 4096;
vgm_status VGM_CALL analyze_pcm(const vgm_pcm_voice_state_v1* s, const int16_t* samples, uint64_t count,
                                vgm_player_pcm_definition* out) {
    if (!fits(out) || !complete_scope(s, count))
        return VGM_INVALID_ARGUMENT;
    vgm_player_sample_key key{};
    key.struct_size = sizeof(key);
    const auto status = identify_copy(s->format, samples, count, &key);
    if (status != VGM_OK)
        return status;
    auto d = definition_scope(key, *s, VGM_PCM_AUTOCORRELATION);
    d.analysis_version = analysis_version;
    d.analysis_offset = d.has_loop ? d.loop : d.start;
    d.analysis_count = std::min(analysis_limit, count - d.analysis_offset);
    const double period = pcm_period({samples + d.analysis_offset, size_t(d.analysis_count)}, d.periodicity);
    if (period > 0) {
        d.has_periodicity = 1;
        d.has_pitch = 1;
        d.cycles_per_sample = 1 / period;
    }
    *out = d;
    return VGM_OK;
}
bool valid_definition(const vgm_player_pcm_definition* d) {
    if (!fits(d) || !valid_key(&d->key) || d->reserved || d->has_loop > 1 ||
        d->start >= d->key.sample_count || d->loop >= d->key.sample_count || (!d->has_loop && d->loop) ||
        d->has_pitch > 1 || !std::isfinite(d->cycles_per_sample) ||
        d->has_confidence > 1 || !std::isfinite(d->confidence) || d->confidence < 0 || d->confidence > 1 ||
        (!d->has_confidence && d->confidence != 0) ||
        (d->has_confidence && d->source != VGM_PCM_EXTERNAL_ANALYSIS))
        return false;
    if (d->source == VGM_PCM_AUTOCORRELATION) {
        const auto offset = d->has_loop ? d->loop : d->start;
        const auto count = std::min(analysis_limit, d->key.sample_count - offset);
        if (d->analysis_version != analysis_version || d->analysis_offset != offset || d->analysis_count != count)
            return false;
        if (!d->has_pitch)
            return d->cycles_per_sample == 0 && !d->has_periodicity && d->periodicity == 0;
        return d->has_periodicity == 1 && d->periodicity >= .90 && d->periodicity <= 1 &&
               count >= 32 && d->cycles_per_sample >= 1 / std::min(512., double(count) / 4) &&
               d->cycles_per_sample <= 1. / 8;
    }
    return (d->source == VGM_PCM_REFERENCE || d->source == VGM_PCM_EXTERNAL_ANALYSIS) &&
           !d->has_periodicity && d->periodicity == 0 &&
           !d->analysis_version && !d->analysis_offset && !d->analysis_count && d->has_pitch && d->cycles_per_sample > 0;
}
vgm_status VGM_CALL resolve_pcm(const vgm_player_sample_key* k, const vgm_pcm_voice_state_v1* s,
                                const vgm_player_pcm_definition* d, double a4, vgm_player_pcm_pitch* out) {
    if (!fits(out) || !valid_scope(k, s) || !valid_definition(d) ||
        !(s->valid_fields & VGM_PCM_SPEED) || !std::isfinite(s->speed) || s->speed <= 0 ||
        !std::isfinite(a4) || a4 <= 0)
        return VGM_INVALID_ARGUMENT;
    if (!same_sample(*k, d->key) || d->start != s->start - s->origin ||
        bool(d->has_loop) != bool(s->valid_fields & VGM_PCM_LOOP) || (d->has_loop && d->loop != s->loop - s->origin))
        return VGM_UNSUPPORTED;
    if (!d->has_pitch) {
        *out = {sizeof(*out), d->source, 0, 0, 0, {}};
        return VGM_OK;
    }
    const double hz = s->speed * d->cycles_per_sample;
    if (!std::isfinite(hz) || hz <= 0)
        return VGM_OVERFLOW;
    vgm_player_pitch note{};
    const bool valid = note_from_hz(hz, a4, &note) == VGM_OK;
    *out = {sizeof(*out), d->source, valid, 1, hz, note};
    return VGM_OK;
}
vgm_status VGM_CALL relative(const vgm_player_sample_key* a, double speed, const vgm_player_sample_key* b,
                             double reference, double* semitones) {
    if (!valid_key(a) || !valid_key(b) || !same_sample(*a, *b) || !semitones ||
        !std::isfinite(speed) || speed <= 0 || !std::isfinite(reference) || reference <= 0)
        return VGM_INVALID_ARGUMENT;
    // Two finite positive rates can have an overflowing or underflowing ratio.
    *semitones = 12 * (std::log2(speed) - std::log2(reference));
    return VGM_OK;
}
const vgm_player_pcm_api_v1* VGM_CALL player_pcm_api(uint32_t major, uint32_t minor) {
    static constexpr vgm_player_pcm_api_v1 api{sizeof(api), 1, 0, 0, identify_copy, pcm_state,
                                               copy_samples, identify, observe_pcm, relative,
                                               define_reference, define_cycles, resolve_pcm, analyze_pcm};
    return major == 1 && minor == 0 ? &api : nullptr;
}
vgm_status VGM_CALL voice_count(vgm_player* p, vgm_player_key k, uint32_t* count) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !valid(k) || !count)
            return VGM_INVALID_ARGUMENT;
        auto list = p->renderer->voices(key(k));
        if (auto* d = std::get_if<Diagnostic>(&list))
            return fail(*p, std::move(*d));
        *count = uint32_t(std::get<std::span<const VoiceInfo>>(list).size());
        return VGM_OK;
    });
}
vgm_status VGM_CALL voice(vgm_player* p, vgm_player_key k, uint32_t i, vgm_player_voice* out) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !valid(k) || !fits(out))
            return VGM_INVALID_ARGUMENT;
        auto list = p->renderer->voices(key(k));
        if (auto* d = std::get_if<Diagnostic>(&list))
            return fail(*p, std::move(*d));
        auto voices = std::get<std::span<const VoiceInfo>>(list);
        if (i >= voices.size())
            return VGM_INVALID_ARGUMENT;
        auto& v = voices[i];
        *out = {sizeof(*out), v.id, v.kind, v.group, v.capabilities, v.mute, v.solo, v.name.c_str()};
        return VGM_OK;
    });
}
vgm_status VGM_CALL voice_state(vgm_player* p, vgm_player_key k, uint32_t id, vgm_voice_state_v1* out) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !valid(k) || !fits(out))
            return VGM_INVALID_ARGUMENT;
        auto s = p->renderer->voice_state(key(k), id);
        if (auto* d = std::get_if<Diagnostic>(&s))
            return fail(*p, std::move(*d));
        *out = std::get<vgm_voice_state_v1>(s);
        return VGM_OK;
    });
}
vgm_status VGM_CALL voice_control(vgm_player* p, vgm_player_key k, uint32_t id, uint32_t field, uint32_t x) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !valid(k) || x > 1)
            return VGM_INVALID_ARGUMENT;
        if (field == VGM_PLAYER_MUTE)
            return result(*p, p->renderer->set_voice_mute(key(k), id, x != 0));
        if (field == VGM_PLAYER_SOLO)
            return result(*p, p->renderer->set_voice_solo(key(k), id, x != 0));
        return VGM_INVALID_ARGUMENT;
    });
}
// Buffer the engine's byte-oriented RIFF writer before crossing the C boundary.
class WavBuffer final : public std::streambuf {
    char bytes[8192];
    vgm_player_sink sink;
    void* user;
  public:
    WavBuffer(vgm_player_sink fn, void* context) : sink(fn), user(context) {
        setp(bytes, bytes + sizeof(bytes));
    }
    int sync() override {
        if (pptr() != pbase() && sink(user, reinterpret_cast<const uint8_t*>(bytes),
                                     uint64_t(pptr() - pbase())) != VGM_OK)
            return -1;
        setp(bytes, bytes + sizeof(bytes));
        return 0;
    }
    int_type overflow(int_type c) override {
        if (sync() != 0)
            return traits_type::eof();
        if (!traits_type::eq_int_type(c, traits_type::eof()))
            return sputc(traits_type::to_char_type(c));
        return traits_type::not_eof(c);
    }
};
vgm_status VGM_CALL wav(vgm_player* p, uint32_t format, vgm_player_sink fn, void* user) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !fn || format > VGM_PLAYER_F32)
            return VGM_INVALID_ARGUMENT;
        WavBuffer buf(fn, user);
        std::ostream out(&buf);
        auto err = write_wav(out, *p->renderer, WavFormat(format));
        if (!out || (!err && !out.flush()))
            return VGM_SINK_ERROR;
        return result(*p, std::move(err));
    });
}
vgm_status VGM_CALL peak_count(vgm_player* p, vgm_player_key k, uint32_t* n) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !valid(k) || !n)
            return VGM_INVALID_ARGUMENT;
        std::span<const vgm_peak_info_v1> list;
        auto rc = p->renderer->peak_info(key(k), list);
        if (rc == VGM_OK)
            *n = uint32_t(list.size());
        return rc;
    });
}
vgm_status VGM_CALL peak_info(vgm_player* p, vgm_player_key k, uint32_t index, vgm_peak_info_v1* out) {
    return call(p, [&]() -> vgm_status {
        if (!p->renderer || !valid(k) || !fits(out))
            return VGM_INVALID_ARGUMENT;
        std::span<const vgm_peak_info_v1> list;
        auto rc = p->renderer->peak_info(key(k), list);
        if (rc != VGM_OK)
            return rc;
        if (index >= list.size())
            return VGM_INVALID_ARGUMENT;
        *out = list[index];
        return VGM_OK;
    });
}
vgm_status VGM_CALL enable_peaks(vgm_player* p, vgm_player_key k, uint32_t on) {
    return call(p, [&] {
        return p->renderer && valid(k) && on <= 1 ? p->renderer->enable_peaks(key(k), on != 0) : VGM_INVALID_ARGUMENT;
    });
}
vgm_status VGM_CALL voice_peak(vgm_player* p, vgm_player_key k, uint32_t id, vgm_voice_peak_v1* out) {
    return call(p, [&] {
        return p->renderer && valid(k) && fits(out) ? p->renderer->voice_peak(key(k), id, *out) : VGM_INVALID_ARGUMENT;
    });
}
vgm_status VGM_CALL clear_peaks(vgm_player* p, vgm_player_key k) {
    return call(p, [&] { return p->renderer && valid(k) ? p->renderer->clear_peaks(key(k)) : VGM_INVALID_ARGUMENT; });
}
const vgm_player_peak_api_v1* VGM_CALL peak_api(uint32_t major, uint32_t minor) {
    static constexpr vgm_player_peak_api_v1 table{
        sizeof(table), 1, 0, 0, peak_count, peak_info, enable_peaks, voice_peak, clear_peaks};
    return major == 1 && minor == 0 ? &table : nullptr;
}
constexpr vgm_player_api_v1 api{
    sizeof(vgm_player_api_v1), VGM_PLAYER_MAJOR, VGM_PLAYER_MINOR, create, destroy, defaults,
    add_standard, load, core_count, core, parse, info, chip, choose, initial_gain, required_bank, start,
    position, pull, seek, seconds, track, control, observe, voice_count, voice, voice_state, voice_control,
    wav, warning_count, warning, last_error, volume, pitch, player_pcm_api, peak_api, start_opl4};
constexpr auto api_1_3 = [] {
    auto prefix = api;
    prefix.struct_size = offsetof(vgm_player_api_v1, open_with_opl4_rom);
    prefix.minor = 3;
    prefix.open_with_opl4_rom = nullptr;
    return prefix;
}();
constexpr auto api_1_2 = [] {
    auto prefix = api_1_3;
    prefix.struct_size = offsetof(vgm_player_api_v1, peaks);
    prefix.minor = 2;
    prefix.peaks = nullptr;
    return prefix;
}();
constexpr auto api_1_1 = [] {
    auto prefix = api_1_2;
    prefix.struct_size = offsetof(vgm_player_api_v1, pcm);
    prefix.minor = 1;
    prefix.pcm = nullptr;
    return prefix;
}();
constexpr auto api_1_0 = [] {
    auto prefix = api_1_1;
    prefix.struct_size = offsetof(vgm_player_api_v1, volume);
    prefix.minor = 0;
    prefix.volume = nullptr;
    prefix.pitch = nullptr;
    return prefix;
}();
} // namespace
extern "C" VGM_PLAYER_API const vgm_player_api_v1* VGM_CALL vgm_get_player_api(uint32_t major, uint32_t minor) {
    if (major != VGM_PLAYER_MAJOR)
        return nullptr;
    if (minor == 0)
        return &api_1_0;
    if (minor == 1)
        return &api_1_1;
    if (minor == 2)
        return &api_1_2;
    if (minor == 3)
        return &api_1_3;
    return minor == VGM_PLAYER_MINOR ? &api : nullptr;
}
