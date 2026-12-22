// SPDX-License-Identifier: MIT
#include "native.hpp"
#include <emu2149.h>

namespace vgm {
struct Ay {
    static constexpr uint32_t channels = 2;
    static constexpr uint64_t caps =
        VGM_CAP_REG8 | VGM_CAP_STEREO_MASK | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_AY8910, 0, caps};
    static constexpr uint32_t ay8914 = 0x104; // 0x100 + VGM type
    static constexpr vgm_chip_support_v1 variants[] = {
        support, {VGM_CHIP_AY8910, VGM_VARIANT_YM2149, caps}, {VGM_CHIP_AY8910, ay8914, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       3,
                                                       "emu2149",
                                                       "emu2149",
                                                       "1.0.0",
                                                       "02fc5f0b411c35e3d69cc7f161595b56b4fda4f2",
                                                       "MIT",
                                                       variants};
    static bool flags(uint64_t v) { return !(v & ~uint64_t{0x91}); }

    // Exact ratio: one internal step per call. Native schedules the optional /2.
    std::unique_ptr<PSG, decltype(&PSG_delete)> chip{PSG_new(8, 1), PSG_delete};
    uint32_t divider = 8, initial_mask = 63, mask = 63;
    bool extended_envelope{};
    unsigned envelope_shift[3]{};
    bool configure(uint32_t variant, uint64_t options) {
        if (!chip)
            throw std::bad_alloc();
        if (options & 16) {
            if (variant != VGM_VARIANT_YM2149)
                return false;
            divider = 16;
        }
        extended_envelope = variant == ay8914;
        PSG_setVolumeMode(chip.get(), variant == VGM_VARIANT_YM2149 ? 1 : 2);
        if (options & 128)
            initial_mask = 0x2d; // A left, B center, C right
        return true;
    }
    void reset() {
        PSG_reset(chip.get());
        // Upstream clears register 7 but retains the decoded tone and noise masks.
        PSG_writeReg(chip.get(), 7, 0);
        mask = initial_mask;
        for (auto& shift : envelope_shift)
            shift = 0;
    }
    bool write(const vgm_write_v1& w) {
        if (w.port)
            return false;
        if (w.kind == VGM_WRITE_STEREO && !w.address && w.value <= 63) {
            mask = w.value;
            return true;
        }
        if (w.kind != VGM_WRITE_REG || w.address > 15)
            return false;
        auto value = w.value;
        if (extended_envelope && w.address >= 8 && w.address <= 10) {
            const auto mode = (value >> 4) & 3;
            envelope_shift[w.address - 8] = mode ? 3 - mode : 0;
            if (mode)
                value = 16; // Let emu2149 apply the envelope and tone/noise gates.
        }
        PSG_writeReg(chip.get(), w.address, value);
        return true;
    }
    void sample(float* out) {
        PSG_calc(chip.get());
        out[0] = out[1] = 0;
        for (unsigned i = 0; i < 3; ++i) {
            float value = chip->ch_out[i] / 32768.f;
            // The AY table duplicates each level. Zero stays zero after attenuation.
            if (envelope_shift[i] && chip->ch_out[i])
                value = chip->voltbl[chip->env_ptr >> envelope_shift[i]] / 2048.f;
            if (mask & (1u << (2 * i)))
                out[0] += value;
            if (mask & (2u << (2 * i)))
                out[1] += value;
        }
    }
};
extern const vgm_get_plugin_api_fn ay_entry = Native<Ay>::entry;
} // namespace vgm
