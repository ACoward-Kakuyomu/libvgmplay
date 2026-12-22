/* SPDX-License-Identifier: MIT */
/* SDK wiring demonstration. These diagnostic levels do not emulate a PSG. */
#include <vgm/plugin_api.h>
#include <stdlib.h>

struct vgm_instance {
    vgm_time_v1 time;
    float level, sign;
    int failed;
};
static uint32_t VGM_CALL count(void) {
    return 2;
}
static vgm_status VGM_CALL describe(uint32_t i, vgm_core_descriptor_v1* out) {
    static const vgm_chip_support_v1 row = {VGM_CHIP_SN76489, 0, VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE};
    if (i >= count() || !out || out->struct_size < sizeof(*out))
        return VGM_INVALID_ARGUMENT;
    const vgm_core_descriptor_v1 d = {
        sizeof(d), 1, i ? "example.inverted" : "example.level", "Diagnostic level", "1", "", "MIT", &row};
    *out = d;
    return VGM_OK;
}
static vgm_status VGM_CALL create(uint32_t i, const vgm_chip_config_v1* c, vgm_instance** out) {
    if (!out)
        return VGM_INVALID_ARGUMENT;
    *out = NULL;
    if (i >= count() || !c || c->struct_size < sizeof(*c) || !c->clock_hz || c->instance_index > 1 ||
        c->reserved || (c->option_count && !c->options))
        return VGM_INVALID_ARGUMENT;
    if (c->chip_id != VGM_CHIP_SN76489 || c->variant ||
        c->required_caps & ~(VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE))
        return VGM_UNSUPPORTED;
    for (uint32_t j = 0; j < c->option_count; ++j) {
        const vgm_config_option_v1* o = &c->options[j];
        if (o->struct_size != sizeof(*o) || o->reserved || (o->flags & ~VGM_OPTION_REQUIRED))
            return VGM_INVALID_ARGUMENT;
        if (o->flags & VGM_OPTION_REQUIRED)
            return VGM_UNSUPPORTED;
    }
    *out = calloc(1, sizeof(**out));
    if (!*out)
        return VGM_OUT_OF_MEMORY;
    (*out)->sign = i ? -1.f : 1.f;
    return VGM_OK;
}
static void VGM_CALL destroy(vgm_instance* s) {
    free(s);
}
static vgm_status VGM_CALL reset(vgm_instance* s) {
    if (!s)
        return VGM_INVALID_ARGUMENT;
    s->time.tick = 0;
    s->time.frac = 0;
    s->failed = 0;
    s->level = 0;
    return VGM_OK;
}
static vgm_status VGM_CALL format(vgm_instance* s, vgm_pcm_format_v1* out) {
    if (!s || !out || out->struct_size < sizeof(*out))
        return VGM_INVALID_ARGUMENT;
    const vgm_pcm_format_v1 f = {sizeof(f), 1, 44100, 1, {VGM_OUTPUT_MONO}};
    *out = f;
    return VGM_OK;
}
static vgm_status VGM_CALL advance(vgm_instance* s, const vgm_time_v1* t, vgm_emit_pcm_v1 emit, void* user) {
    if (!s || !t || t->reserved || !emit || s->time.tick > t->tick ||
        (s->time.tick == t->tick && s->time.frac > t->frac))
        return VGM_INVALID_ARGUMENT;
    if (s->failed)
        return VGM_FAILED_INSTANCE;
    while (s->time.tick < t->tick) {
        if (emit(user, s->time.tick, &s->level, 1) != VGM_OK) {
            s->failed = 1;
            return VGM_SINK_ERROR;
        }
        ++s->time.tick;
    }
    s->time = *t;
    return VGM_OK;
}
static vgm_status VGM_CALL write_reg(vgm_instance* s, const vgm_write_v1* w) {
    if (!s || !w || w->struct_size < sizeof(*w) || w->reserved || w->flags || w->value > 255)
        return VGM_INVALID_ARGUMENT;
    if (s->failed)
        return VGM_FAILED_INSTANCE;
    if (w->kind != VGM_WRITE_REG || w->width_bits != 8 || w->port || w->address)
        return VGM_UNSUPPORTED;
    s->level = s->sign * (float)w->value / 256.f;
    return VGM_OK;
}
VGM_API const vgm_plugin_api_v1* VGM_CALL vgm_get_plugin_api(uint32_t major, uint32_t minor,
                                                             const vgm_host_api_v1* h) {
    static const vgm_plugin_api_v1 a = {sizeof(a), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0, count,
                                        describe,  create,        destroy,       reset, format,
                                        advance,   write_reg,     NULL, NULL};
    if (!h || h->struct_size < sizeof(*h) || major != VGM_ABI_MAJOR || major != h->abi_major ||
        minor != VGM_ABI_MINOR || minor != h->abi_minor || h->reserved)
        return NULL;
    return &a;
}
