// SPDX-License-Identifier: MIT
#include "native.hpp"
#include "nes_core.h"
#include <stdexcept>

bool vgm_nes_missing(void*);
void vgm_nes_peaks(void*, float (*)[1]);
namespace vgm {
namespace {
struct Nes {
    static constexpr unsigned channels = 1, divider = 1, fixed_rate = 96000;
    static constexpr auto caps = VGM_CAP_REG8 | VGM_CAP_RAM | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_NES_APU, 0, caps};
    static constexpr vgm_chip_support_v1 variants[]{support, {VGM_CHIP_NES_APU, VGM_VARIANT_NES_FDS, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{
        sizeof(vgm_core_descriptor_v1), 2,       "tetorica.nes",
        "Tetorica NES APU / FDS",       "1.1.0", "cd57151d84d443e9e507c9ac0c63e47c723baeeb",
        "Apache-2.0 AND MIT",           variants};
    static bool flags(uint64_t v) { return !v; }
    static bool accepts_clock(uint32_t hz) { return hz >= 1600000 && hz <= 1900000; }
    std::unique_ptr<void, decltype(&native_nes_destroy)> instance{nullptr, native_nes_destroy};
    uint32_t initial_clock{};
    bool fds{};
    bool configure(uint32_t variant, uint64_t) {
        fds = variant == VGM_VARIANT_NES_FDS;
        return true;
    }
    void reset() {
        if (instance)
            native_nes_reset(instance.get());
        else {
            instance.reset(native_nes_create(fixed_rate, initial_clock, fds));
            if (!instance)
                throw std::bad_alloc();
        }
        apply_mute(muted);
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_RAM || m.region_id || m.address > 65536 ||
            m.byte_count > 65536 - m.address)
            return false;
        return native_nes_load(instance.get(), m.bytes, uint32_t(m.address), uint32_t(m.byte_count)) != 0;
    }
    void check_dmc() const {
        if (vgm_nes_missing(instance.get()))
            throw std::out_of_range("missing DMC RAM");
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address > 127)
            return false;
        unsigned a = w.address;
        if (a >= 32 && !fds)
            return false;
        unsigned addr = a == 0x3f ? 0x4023 : a >= 0x20 && a < 0x3f ? 0x4060 + a : 0x4000 + a;
        native_nes_write(instance.get(), uint16_t(addr), uint8_t(w.value));
        check_dmc();
        return true;
    }
    unsigned muted{};
    unsigned voice_count() const { return fds ? 6 : 5; }
    void apply_mute(unsigned mask) {
        muted = mask;
        native_nes_set_mute(instance.get(), uint8_t(mask));
    }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Pulse 1", "Pulse 2", "Triangle", "Noise", "DMC", "FDS"};
        constexpr unsigned kinds[]{VGM_VOICE_PULSE, VGM_VOICE_PULSE, VGM_VOICE_TRIANGLE,
                                   VGM_VOICE_NOISE, VGM_VOICE_DMC, VGM_VOICE_WAVE};
        return {sizeof(vgm_voice_info_v1), i, kinds[i], unsigned(i == 5),
                VGM_VOICE_INFO_STATE | VGM_VOICE_INFO_MUTE, names[i]};
    }
    void voice_state(unsigned i, unsigned, vgm_voice_state_v1& s) {
        NativeNesState data{};
        native_nes_get_state(instance.get(), &data);
        s.valid_fields = VGM_VOICE_ACTIVE;
        s.active = (native_nes_active_mask(instance.get()) >> i) & 1;
        if (i < 3 && data.periods[i] > 7 && data.periods[i] <= 0x7ff) {
            s.frequency_hz = double(initial_clock) / ((i == 2 ? 32. : 16.) * (1. + data.periods[i]));
            s.valid_fields |= VGM_VOICE_FREQUENCY;
        }
        if (i == 4) {
            s.valid_fields |= VGM_VOICE_POSITION;
            s.sample_position = data.dmc_address;
        }
        if (i != 2) {
            s.valid_fields |= VGM_VOICE_LEVEL;
            s.level = i == 5 ? data.fds_gain : i == 4 ? data.dmc_output : data.volumes[i];
        }
    }
    static constexpr unsigned peak_voices = 6;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        float right;
        native_nes_sample(instance.get(), out, &right);
        check_dmc();
        if (peaks)
            vgm_nes_peaks(instance.get(), peaks);
    }
};
} // namespace
extern const vgm_get_plugin_api_fn nes_entry = Native<Nes>::entry;
} // namespace vgm
