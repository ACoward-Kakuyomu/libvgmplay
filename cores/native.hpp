// SPDX-License-Identifier: MIT
#pragma once
#include "../src/backend/abi_validation.hpp"
#include <vgm/plugin_api.h>
#include <vgm/time_base.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <span>

namespace vgm {
template <unsigned Voices, unsigned Buses> struct PeakLevels {
    uint64_t begin{};
    float values[Voices][Buses]{};
    bool enabled{};
};
template <unsigned Buses> struct PeakLevels<0, Buses> {};

template <class Chip> struct Native {
    static constexpr unsigned peak_count = [] {
        if constexpr (requires { Chip::peak_voices; })
            return Chip::peak_voices;
        return 0u;
    }();
    static constexpr bool has_voices = requires(Chip& c) { c.voice_count(); };
    static unsigned peak_slots(Chip& chip) {
        if constexpr (has_voices)
            return chip.voice_count();
        return peak_count;
    }
    static bool valid_peak(Chip& chip, unsigned id) {
        if (id >= peak_count)
            return false;
        if constexpr (has_voices)
            return voice_index(chip, id) != chip.voice_count();
        return true;
    }
    PeakLevels<peak_count, Chip::channels> peaks;
    Chip chip;
    uint32_t clock;
    Time now{};
    uint64_t frame{};
    bool failed{};
    static Native* get(vgm_instance* p) { return reinterpret_cast<Native*>(p); }
    static uint32_t VGM_CALL count() { return 1; }
    static vgm_status VGM_CALL describe(uint32_t i, vgm_core_descriptor_v1* d) {
        if (i || !d || d->struct_size < sizeof(*d))
            return VGM_INVALID_ARGUMENT;
        *d = Chip::descriptor;
        return VGM_OK;
    }
    static vgm_status VGM_CALL create(uint32_t i, const vgm_chip_config_v1* c, vgm_instance** out) {
        if (!out)
            return VGM_INVALID_ARGUMENT;
        *out = nullptr;
        if (i || !c || c->struct_size < sizeof(*c) || c->reserved || c->instance_index > 1 || !c->clock_hz ||
            (!c->options && c->option_count))
            return VGM_INVALID_ARGUMENT;
        if (c->clock_hz > UINT32_MAX || !abi::supports(Chip::descriptor, *c))
            return VGM_UNSUPPORTED;
        uint64_t flags = 0;
        auto options = std::span(c->options, c->option_count);
        for (size_t i = 0; i < options.size(); ++i) {
            const auto& o = options[i];
            for (const auto& prior : options.first(i))
                if (prior.key == o.key)
                    return VGM_INVALID_ARGUMENT;
            if (o.struct_size != sizeof(o) || o.reserved || (o.flags & ~uint32_t(VGM_OPTION_REQUIRED)))
                return VGM_INVALID_ARGUMENT;
            if (o.key == VGM_CONFIG_CHIP_FLAGS) {
                flags = o.value;
                if (!Chip::flags(o.value))
                    return VGM_UNSUPPORTED;
            } else if (o.key != VGM_CONFIG_VGM_VERSION && (o.flags & VGM_OPTION_REQUIRED))
                return VGM_UNSUPPORTED;
        }
        try {
            auto p = std::make_unique<Native>();
            p->clock = uint32_t(c->clock_hz);
            if constexpr (requires { Chip::accepts_clock(p->clock); }) {
                if (!Chip::accepts_clock(p->clock))
                    return VGM_UNSUPPORTED;
            }
            if constexpr (requires { p->chip.configure(c->variant, flags); }) {
                if (!p->chip.configure(c->variant, flags))
                    return VGM_UNSUPPORTED;
            }
            if constexpr (requires { p->chip.set_clock(p->clock); })
                p->chip.set_clock(p->clock);
            if constexpr (requires { Chip::fixed_rate; }) {
                p->chip.initial_clock = p->clock;
                p->clock = Chip::fixed_rate;
            }
            p->chip.reset();
            *out = reinterpret_cast<vgm_instance*>(p.release());
            return VGM_OK;
        } catch (const std::bad_alloc&) {
            return VGM_OUT_OF_MEMORY;
        } catch (...) {
            return VGM_CORE_ERROR;
        }
    }
    static void VGM_CALL destroy(vgm_instance* p) { delete get(p); }
    static vgm_status VGM_CALL reset(vgm_instance* p) {
        if (!p)
            return VGM_INVALID_ARGUMENT;
        auto& s = *get(p);
        try {
            s.chip.reset();
            s.now = {};
            s.frame = 0;
            if constexpr (peak_count)
                s.peaks = {0, {}, s.peaks.enabled};
            s.failed = false;
            return VGM_OK;
        } catch (...) {
            s.failed = true;
            return VGM_CORE_ERROR;
        }
    }
    unsigned output_count() const {
        if constexpr (requires { chip.outputs; })
            return chip.outputs;
        return Chip::channels;
    }
    static vgm_status VGM_CALL format(vgm_instance* p, vgm_pcm_format_v1* f) {
        if (!p || !f || f->struct_size < sizeof(*f))
            return VGM_INVALID_ARGUMENT;
        if (get(p)->failed)
            return VGM_FAILED_INSTANCE;
        *f = {sizeof(*f), get(p)->output_count(), get(p)->clock, get(p)->chip.divider, {}};
        if constexpr (requires { get(p)->chip.roles(f->channel_roles); })
            get(p)->chip.roles(f->channel_roles);
        else if constexpr (Chip::channels == 1)
            f->channel_roles[0] = VGM_OUTPUT_MONO;
        else {
            f->channel_roles[0] = VGM_OUTPUT_LEFT;
            f->channel_roles[1] = VGM_OUTPUT_RIGHT;
        }
        return VGM_OK;
    }
    static vgm_status VGM_CALL advance(vgm_instance* p, const vgm_time_v1* t, vgm_emit_pcm_v1 emit,
                                       void* user) {
        if (!p)
            return VGM_INVALID_ARGUMENT;
        auto& s = *get(p);
        if (s.failed)
            return VGM_FAILED_INSTANCE;
        s.failed = true;
        if (!t || !emit || t->reserved || Time{t->tick, t->frac} < s.now)
            return VGM_INVALID_ARGUMENT;
        if constexpr (Chip::support.chip_id == VGM_CHIP_YM2413) {
            if (!s.chip.ready && (t->tick || t->frac))
                return VGM_UNSUPPORTED;
        }
        s.now = {t->tick, t->frac};
        auto cycles = frames_at(s.now, s.clock);
        if (!cycles)
            return VGM_OVERFLOW;
        auto end = *cycles / s.chip.divider;
        float block[256 * Chip::channels];
        const auto stride = s.output_count();
        try {
            while (s.frame < end) {
                auto n = uint32_t(std::min<uint64_t>(256, end - s.frame));
                if constexpr (peak_count) {
                    if (s.peaks.enabled) {
                        for (uint32_t j = 0; j < n; ++j)
                            s.chip.sample(block + j * stride, s.peaks.values);
                    } else {
                        for (uint32_t j = 0; j < n; ++j)
                            s.chip.sample(block + j * stride);
                    }
                } else {
                    for (uint32_t j = 0; j < n; ++j)
                        s.chip.sample(block + j * stride);
                }
                if (emit(user, s.frame, block, n) != VGM_OK)
                    return VGM_SINK_ERROR;
                s.frame += n;
            }
            // Preserve elapsed clocks if a write splits an averaging interval.
            if constexpr (requires { s.chip.integrate(0u); })
                s.chip.integrate(unsigned(*cycles % s.chip.divider));
        } catch (...) {
            return VGM_CORE_ERROR;
        }
        s.failed = false;
        return VGM_OK;
    }
    static vgm_status VGM_CALL write(vgm_instance* p, const vgm_write_v1* w) {
        if (!p)
            return VGM_INVALID_ARGUMENT;
        auto& s = *get(p);
        if (s.failed)
            return VGM_FAILED_INSTANCE;
        s.failed = true;
        constexpr unsigned width = [] {
            if constexpr (requires { Chip::width_bits; })
                return Chip::width_bits;
            else
                return 8u;
        }();
        if (!w || w->struct_size < sizeof(*w) || w->reserved || w->flags)
            return VGM_INVALID_ARGUMENT;
        if (w->kind == VGM_WRITE_CLOCK) {
            if (!(Chip::support.capabilities & VGM_CAP_RUNTIME_CLOCK))
                return VGM_UNSUPPORTED;
            if (w->port || w->address || w->width_bits != 32 || !w->value)
                return VGM_INVALID_ARGUMENT;
        } else if (w->kind == VGM_WRITE_BANK) {
            if (!(Chip::support.capabilities & VGM_CAP_BANK))
                return VGM_UNSUPPORTED;
            if (w->port || w->width_bits != 16 || w->value > 65535 || w->address > 255)
                return VGM_INVALID_ARGUMENT;
        } else if constexpr (Chip::support.chip_id == VGM_CHIP_MSM5205) {
            if (w->kind != VGM_WRITE_REG || w->port || w->address > 255 ||
                (w->width_bits != 4 && w->width_bits != 8) || w->value >= (1u << w->width_bits))
                return VGM_INVALID_ARGUMENT;
        } else if constexpr (Chip::support.chip_id == VGM_CHIP_ES5505) {
            if (w->kind != VGM_WRITE_REG || w->port || w->address >= 128 ||
                (w->width_bits != 8 && w->width_bits != 16) || w->value >= (1u << w->width_bits))
                return VGM_INVALID_ARGUMENT;
        } else if (w->width_bits != width || w->value >= (1u << width) ||
                   w->address > (w->kind == VGM_WRITE_MMIO ? 65535u :
                                 (Chip::support.chip_id == VGM_CHIP_K054539 ||
                                  Chip::support.chip_id == VGM_CHIP_C140 ||
                                  Chip::support.chip_id == VGM_CHIP_VSU ||
                                  Chip::support.chip_id == VGM_CHIP_C352) ? 32767u : 255u))
            return VGM_INVALID_ARGUMENT;
        try {
            if (!s.chip.write(*w))
                return VGM_UNSUPPORTED;
        } catch (...) {
            return VGM_CORE_ERROR;
        }
        s.failed = false;
        return VGM_OK;
    }
    static vgm_status VGM_CALL memory(vgm_instance* p, const vgm_memory_v1* m) {
        if (!p)
            return VGM_INVALID_ARGUMENT;
        auto& s = *get(p);
        if (s.failed)
            return VGM_FAILED_INSTANCE;
        s.failed = true;
        if (!m || m->struct_size < sizeof(*m) || m->flags || (m->byte_count && !m->bytes) ||
            m->address > m->image_size || m->byte_count > m->image_size - m->address)
            return VGM_INVALID_ARGUMENT;
        try {
            if (!s.chip.memory(*m))
                return VGM_UNSUPPORTED;
        } catch (const std::bad_alloc&) {
            return VGM_OUT_OF_MEMORY;
        } catch (...) {
            return VGM_CORE_ERROR;
        }
        s.failed = false;
        return VGM_OK;
    }
    static constexpr decltype(vgm_plugin_api_v1::write_memory) memory_callback() {
        if constexpr ((Chip::support.capabilities & (VGM_CAP_ROM | VGM_CAP_RAM | VGM_CAP_WAVETABLE)) != 0)
            return memory;
        return nullptr;
    }
    static unsigned voice_index(Chip& chip, uint32_t id) {
        unsigned i = 0;
        while (i < chip.voice_count() && chip.voice_info(i).voice_id != id)
            ++i;
        return i;
    }
    // Keep exceptions inside the plugin even for optional observation callbacks.
    template <auto Fn, class... Args>
    static vgm_status VGM_CALL guarded(vgm_instance* v, Args... args) noexcept {
        if (!v)
            return VGM_INVALID_ARGUMENT;
        if (get(v)->failed)
            return VGM_FAILED_INSTANCE;
        try {
            return Fn(v, args...);
        } catch (const std::bad_alloc&) {
            return VGM_OUT_OF_MEMORY;
        } catch (...) {
            return VGM_CORE_ERROR;
        }
    }
    static vgm_status VGM_CALL pcm_state(vgm_instance* v, uint32_t id, vgm_pcm_voice_state_v1* s) {
        if (!v || !s || s->struct_size < sizeof(*s) || id >= get(v)->chip.voice_count())
            return VGM_INVALID_ARGUMENT;
        auto& n = *get(v);
        if (n.failed)
            return VGM_FAILED_INSTANCE;
        *s = {};
        s->struct_size = sizeof(*s);
        s->voice_id = id;
        s->voice.struct_size = sizeof(s->voice);
        s->voice.kind = VGM_VOICE_PCM;
        s->voice.time = {n.now.tick, n.now.frac, 0};
        n.chip.pcm_state(id, n.clock, *s);
        return VGM_OK;
    }
    static vgm_status VGM_CALL pcm_copy(vgm_instance* v, uint32_t id, uint64_t offset, uint64_t count,
                                         int16_t* out) {
        if (!out || !count)
            return VGM_INVALID_ARGUMENT;
        vgm_pcm_voice_state_v1 s{};
        s.struct_size = sizeof(s);
        auto rc = pcm_state(v, id, &s);
        if (rc != VGM_OK)
            return rc;
        if (!(s.valid_fields & VGM_PCM_RANGE))
            return VGM_UNSUPPORTED;
        const auto limit = s.format == VGM_PCM_RF_SIGN_MAGNITUDE ? UINT64_C(65536) : s.length;
        if (offset >= limit || count > limit - offset)
            return VGM_INVALID_ARGUMENT;
        return get(v)->chip.copy_samples(id, unsigned(s.origin + offset), std::span(out, size_t(count)));
    }
    static vgm_status VGM_CALL query(vgm_instance* p, uint32_t id, uint32_t major, uint32_t,
                                     const void** out) noexcept {
        if (!out)
            return VGM_INVALID_ARGUMENT;
        *out = nullptr;
        if (!p)
            return VGM_INVALID_ARGUMENT;
        if (get(p)->failed)
            return VGM_FAILED_INSTANCE;
        if constexpr (Chip::support.chip_id == VGM_CHIP_YM2413) {
            if (id == VGM_EXT_OPLL_RHYTHM && major == 1 && !get(p)->chip.vrc7) {
                static constexpr vgm_opll_rhythm_api_v1 rhythm{
                    sizeof(vgm_opll_rhythm_api_v1), 1, 0, 0,
                    [](vgm_instance* v, const uint8_t* data, uint32_t size) -> vgm_status {
                        if (!v || !data || size != 24)
                            return VGM_INVALID_ARGUMENT;
                        auto& s = *get(v);
                        if (s.failed)
                            return VGM_FAILED_INSTANCE;
                        if (s.chip.vrc7 || s.chip.ready || s.chip.has_rhythm)
                            return VGM_UNSUPPORTED;
                        std::copy_n(data, 24, s.chip.bank + 128);
                        s.chip.has_rhythm = true;
                        return VGM_OK;
                    }};
                *out = &rhythm;
                return VGM_OK;
            }
            if (id == VGM_EXT_OPLL_MELODY && major == 1) {
                static constexpr vgm_opll_melody_api_v1 melody{
                    sizeof(vgm_opll_melody_api_v1), 1, 0, 0,
                    [](vgm_instance* v, const uint8_t* data, uint32_t size) -> vgm_status {
                        if (!v || !data || size != 120)
                            return VGM_INVALID_ARGUMENT;
                        auto& s = *get(v);
                        if (s.failed)
                            return VGM_FAILED_INSTANCE;
                        // Both OPLL cores reject invalid banks before changing chip state.
                        vgm_memory_v1 m{sizeof(m), VGM_REGION_ROM, 0, 0, size, 0, size, data};
                        try {
                            if (!s.chip.memory(m, true))
                                return VGM_UNSUPPORTED;
                        } catch (...) {
                            s.failed = true;
                            return VGM_CORE_ERROR;
                        }
                        return VGM_OK;
                    }};
                *out = &melody;
                return VGM_OK;
            }
        }
        if constexpr (peak_count) {
            if (id == VGM_EXT_VOICE_PEAK && major == 1) {
                static constexpr vgm_peak_api_v1 api{
                    sizeof(api), 1, 0, 0,
                    guarded<[](vgm_instance* v, uint32_t* n) -> vgm_status {
                        if (!n)
                            return VGM_INVALID_ARGUMENT;
                        *n = peak_slots(get(v)->chip);
                        return VGM_OK;
                    }>,
                    guarded<[](vgm_instance* v, uint32_t i, vgm_peak_info_v1* d) -> vgm_status {
                        auto& n = *get(v);
                        if (!d || d->struct_size < sizeof(*d) || i >= peak_slots(n.chip))
                            return VGM_INVALID_ARGUMENT;
                        unsigned slot = i;
                        const char* name;
                        if constexpr (has_voices) {
                            auto voice = n.chip.voice_info(i);
                            slot = voice.voice_id;
                            name = voice.name;
                        } else {
                            static constexpr const char* names[]{
                                "Channel 1", "Channel 2", "Channel 3", "Channel 4",
                                "Channel 5", "Channel 6", "Channel 7", "Channel 8",
                                "Channel 9", "Channel 10", "Channel 11", "Channel 12",
                                "Channel 13", "Channel 14", "Channel 15", "Channel 16",
                                "Channel 17", "Channel 18", "Channel 19", "Channel 20",
                                "Channel 21", "Channel 22", "Channel 23", "Channel 24",
                                "Channel 25", "Channel 26", "Channel 27", "Channel 28",
                                "Channel 29", "Channel 30", "Channel 31", "Channel 32",
                                "Channel 33", "Channel 34", "Channel 35", "Channel 36",
                                "Channel 37", "Channel 38", "Channel 39", "Channel 40",
                                "Channel 41", "Channel 42", "Channel 43", "Channel 44",
                                "Channel 45", "Channel 46", "Channel 47", "Channel 48"};
                            static_assert(peak_count <= std::size(names));
                            name = names[i];
                        }
                        vgm_pcm_format_v1 f{};
                        f.struct_size = sizeof(f);
                        auto rc = format(v, &f);
                        if (rc != VGM_OK)
                            return rc;
                        *d = {sizeof(*d), slot, VGM_PEAK_DIRECT, (1u << f.channels) - 1, {}, name};
                        if constexpr (requires { Chip::peak_path; })
                            d->path = Chip::peak_path;
                        std::copy_n(f.channel_roles, f.channels, d->channel_roles);
                        return VGM_OK;
                    }>,
                    guarded<[](vgm_instance* v, uint32_t on) -> vgm_status {
                        auto& n = *get(v);
                        if (on != 0 && on != 1)
                            return VGM_INVALID_ARGUMENT;
                        if (n.peaks.enabled != bool(on))
                            n.peaks = {n.frame, {}, bool(on)};
                        return VGM_OK;
                    }>,
                    guarded<[](vgm_instance* v, uint32_t id, vgm_voice_peak_v1* d) -> vgm_status {
                        auto& n = *get(v);
                        if (!d || d->struct_size < sizeof(*d) || !valid_peak(n.chip, id))
                            return VGM_INVALID_ARGUMENT;
                        *d = {};
                        d->struct_size = sizeof(*d);
                        d->end = n.frame;
                        d->begin = n.peaks.enabled ? n.peaks.begin : n.frame;
                        if (!n.peaks.enabled)
                            d->state = VGM_PEAK_DISABLED;
                        else if (d->begin == d->end)
                            d->state = VGM_PEAK_EMPTY;
                        else {
                            d->state = VGM_PEAK_VALID;
                            d->valid_mask = (1u << n.output_count()) - 1;
                            std::copy_n(n.peaks.values[id], n.output_count(), d->peak);
                        }
                        return VGM_OK;
                    }>,
                    guarded<[](vgm_instance* v) -> vgm_status {
                        auto& n = *get(v);
                        n.peaks = {n.frame, {}, n.peaks.enabled};
                        return VGM_OK;
                    }>};
                *out = &api;
                return VGM_OK;
            }
        }
        if constexpr (requires { &Chip::pcm_state; }) {
            if (id == VGM_EXT_PCM_VOICE && major == 1) {
                static constexpr vgm_pcm_voice_api_v1 pcm{sizeof(pcm), 1, 0, 0,
                                                          guarded<pcm_state>, guarded<pcm_copy>};
                *out = &pcm;
                return VGM_OK;
            }
        }
        if constexpr (has_voices)
            if (id == VGM_EXT_VOICE && major == 1)
                return query_voice(out);
        return VGM_UNSUPPORTED;
    }
    static vgm_status query_voice(const void** out) noexcept {
        static constexpr vgm_voice_api_v1 table{
            sizeof(vgm_voice_api_v1), 1, 0, 0,
            [](vgm_instance* v) noexcept -> uint32_t {
                try {
                    return v && !get(v)->failed ? get(v)->chip.voice_count() : 0;
                } catch (...) {
                    return 0;
                }
            },
            guarded<[](vgm_instance* v, uint32_t i, vgm_voice_info_v1* info) -> vgm_status {
                if (!v || !info || info->struct_size < sizeof(*info) || i >= get(v)->chip.voice_count())
                    return VGM_INVALID_ARGUMENT;
                *info = get(v)->chip.voice_info(i);
                return VGM_OK;
            }>,
            guarded<[](vgm_instance* v, uint32_t i, uint32_t* value) -> vgm_status {
                if (!value || voice_index(get(v)->chip, i) == get(v)->chip.voice_count())
                    return VGM_INVALID_ARGUMENT;
                if constexpr (requires { get(v)->chip.muted; }) {
                    *value = (get(v)->chip.muted >> i) & 1;
                    return VGM_OK;
                } else
                    return VGM_UNSUPPORTED;
            }>,
            guarded<[](vgm_instance* v, uint32_t i, uint32_t value) -> vgm_status {
                if ((value != 0 && value != 1) || voice_index(get(v)->chip, i) == get(v)->chip.voice_count())
                    return VGM_INVALID_ARGUMENT;
                if constexpr (requires { get(v)->chip.muted; }) {
                    auto& c = get(v)->chip;
                    get(v)->failed = true;
                    c.apply_mute((c.muted & ~(1u << i)) | (value << i));
                    get(v)->failed = false;
                    return VGM_OK;
                } else
                    return VGM_UNSUPPORTED;
            }>,
            guarded<[](vgm_instance* v, uint32_t i, vgm_voice_state_v1* s) -> vgm_status {
                if (!v || !s || s->struct_size < sizeof(*s))
                    return VGM_INVALID_ARGUMENT;
                auto& n = *get(v);
                if (n.failed)
                    return VGM_FAILED_INSTANCE;
                const auto index = voice_index(n.chip, i);
                if (index == n.chip.voice_count())
                    return VGM_INVALID_ARGUMENT;
                *s = {};
                s->struct_size = sizeof(*s);
                s->time = {n.now.tick, n.now.frac, 0};
                s->kind = n.chip.voice_info(index).kind;
                if constexpr (requires { &Chip::pcm_state; }) {
                    vgm_pcm_voice_state_v1 snapshot{};
                    snapshot.struct_size = sizeof(snapshot);
                    auto rc = pcm_state(v, i, &snapshot);
                    if (rc != VGM_OK)
                        return rc;
                    *s = snapshot.voice;
                } else
                    n.chip.voice_state(i, n.clock, *s);
                return VGM_OK;
            }>};
        *out = &table;
        return VGM_OK;
    }
    static constexpr decltype(vgm_plugin_api_v1::query_extension) extensions() {
        if constexpr (has_voices || peak_count != 0)
            return query;
        return nullptr;
    }
    static const vgm_plugin_api_v1* VGM_CALL entry(uint32_t major, uint32_t minor,
                                                   const vgm_host_api_v1* host) {
        static constexpr vgm_plugin_api_v1 api{sizeof(api), VGM_ABI_MAJOR, VGM_ABI_MINOR,    0,     count,
                                               describe,    create,        destroy,          reset, format,
                                               advance,     write,         memory_callback(), extensions()};
        return major == VGM_ABI_MAJOR && minor == VGM_ABI_MINOR && host && host->struct_size >= sizeof(*host) &&
                       host->abi_major == major && host->abi_minor == minor && !host->reserved
                   ? &api
                   : nullptr;
    }
};
} // namespace vgm
