// SPDX-License-Identifier: MIT
// Diagnostic byte-to-level lookup. This is not PSG emulation.
#include <vgm/plugin_api.h>
#include <array>
#include <algorithm>
#include <new>

struct vgm_instance {
    vgm_time_v1 time{};
    std::array<uint8_t, 256> table{};
    uint8_t index{};
    bool failed{};
    vgm_instance() noexcept {
        for (unsigned i = 0; i < table.size(); ++i)
            table[i] = static_cast<uint8_t>(i);
    }
};

namespace {
constexpr vgm_chip_support_v1 support{VGM_CHIP_SN76489, 0,
                                      VGM_CAP_REG8 | VGM_CAP_RAM | VGM_CAP_TIMING_SAMPLE};
uint32_t VGM_CALL count() { return 1; }
vgm_status VGM_CALL describe(uint32_t index, vgm_core_descriptor_v1* d) {
    if (index || !d || d->struct_size < sizeof(*d)) return VGM_INVALID_ARGUMENT;
    *d = {sizeof(*d), 1, "example.table", "Diagnostic table", "1", "", "MIT", &support};
    return VGM_OK;
}
vgm_status VGM_CALL create(uint32_t index, const vgm_chip_config_v1* c, vgm_instance** out) {
    if (!out) return VGM_INVALID_ARGUMENT;
    *out = nullptr;
    if (index || !c || c->struct_size < sizeof(*c) || c->reserved || c->instance_index > 1 ||
        !c->clock_hz || (c->option_count && !c->options)) return VGM_INVALID_ARGUMENT;
    if (c->chip_id != support.chip_id || c->variant || (c->required_caps & ~support.capabilities))
        return VGM_UNSUPPORTED;
    for (uint32_t i = 0; i < c->option_count; ++i) {
        auto& o = c->options[i];
        if (o.struct_size != sizeof(o) || o.reserved || (o.flags & ~uint32_t(VGM_OPTION_REQUIRED)))
            return VGM_INVALID_ARGUMENT;
        if (o.flags & VGM_OPTION_REQUIRED) return VGM_UNSUPPORTED;
    }
    *out = new (std::nothrow) vgm_instance;
    return *out ? VGM_OK : VGM_OUT_OF_MEMORY;
}
void VGM_CALL destroy(vgm_instance* s) { delete s; }
vgm_status VGM_CALL reset(vgm_instance* s) {
    if (!s) return VGM_INVALID_ARGUMENT;
    *s = vgm_instance{};
    return VGM_OK;
}
vgm_status VGM_CALL format(vgm_instance* s, vgm_pcm_format_v1* f) {
    if (!s || !f || f->struct_size < sizeof(*f)) return VGM_INVALID_ARGUMENT;
    *f = {sizeof(*f), 1, 44100, 1, {VGM_OUTPUT_MONO}};
    return VGM_OK;
}
vgm_status VGM_CALL advance(vgm_instance* s, const vgm_time_v1* t, vgm_emit_pcm_v1 emit, void* user) {
    if (!s || !t || !emit || t->reserved || t->tick < s->time.tick ||
        (t->tick == s->time.tick && t->frac < s->time.frac)) return VGM_INVALID_ARGUMENT;
    if (s->failed) return VGM_FAILED_INSTANCE;
    const float level = s->table[s->index] / 256.f;
    while (s->time.tick < t->tick) {
        if (emit(user, s->time.tick, &level, 1) != VGM_OK) {
            s->failed = true;
            return VGM_SINK_ERROR;
        }
        ++s->time.tick;
    }
    s->time = *t;
    return VGM_OK;
}
vgm_status VGM_CALL reg(vgm_instance* s, const vgm_write_v1* w) {
    if (!s || !w || w->struct_size < sizeof(*w) || w->flags || w->reserved || w->value > 255)
        return VGM_INVALID_ARGUMENT;
    if (s->failed) return VGM_FAILED_INSTANCE;
    if (w->kind != VGM_WRITE_REG || w->port || w->address || w->width_bits != 8)
        return VGM_UNSUPPORTED;
    s->index = static_cast<uint8_t>(w->value);
    return VGM_OK;
}
vgm_status VGM_CALL memory(vgm_instance* s, const vgm_memory_v1* m) {
    if (!s || !m || m->struct_size < sizeof(*m) || m->flags || (m->byte_count && !m->bytes) ||
        m->image_size > s->table.size() || m->address > m->image_size ||
        m->byte_count > m->image_size - m->address) return VGM_INVALID_ARGUMENT;
    if (s->failed) return VGM_FAILED_INSTANCE;
    if (m->region_kind != VGM_REGION_RAM || m->region_id) return VGM_UNSUPPORTED;
    if (m->byte_count) std::copy_n(m->bytes, m->byte_count, s->table.data() + m->address);
    return VGM_OK;
}
}

VGM_API const vgm_plugin_api_v1* VGM_CALL vgm_get_plugin_api(
    uint32_t major, uint32_t minor, const vgm_host_api_v1* host) {
    if (!host || host->struct_size < sizeof(*host) || host->reserved || major != VGM_ABI_MAJOR ||
        minor != VGM_ABI_MINOR || host->abi_major != major || host->abi_minor != minor) return nullptr;
    static constexpr vgm_plugin_api_v1 api{sizeof(api), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0, count, describe, create, destroy,
                                           reset, format, advance, reg, memory, nullptr};
    return &api;
}
