// SPDX-License-Identifier: MIT
#include "native.hpp"
#include <emu2149.h>

namespace vgm {
struct Ay {
    static constexpr uint32_t channels = 2;
    static constexpr uint64_t caps =
        VGM_CAP_REG8 | VGM_CAP_STEREO_MASK | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_AY8910, 0, caps};
    static constexpr vgm_chip_support_v1 variants[] = {
        support, {VGM_CHIP_AY8910, VGM_VARIANT_YM2149, caps}, {VGM_CHIP_AY8910, VGM_VARIANT_AY8914, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       3,
                                                       "emu2149",
                                                       "emu2149",
                                                       "1.3.0",
                                                       "02fc5f0b411c35e3d69cc7f161595b56b4fda4f2",
                                                       "MIT",
                                                       variants};
    static bool flags(uint64_t v) { return !(v & ~uint64_t{0x91}); }

    // Exact ratio: one internal step per call. Native schedules the optional /2.
    std::unique_ptr<PSG, decltype(&PSG_delete)> chip{PSG_new(8, 1), PSG_delete};
    uint32_t divider = 8, initial_mask = 63, mask = 63;
    bool extended_envelope{};
    unsigned envelope_shift[3]{};
    unsigned raw_level[3]{};
    unsigned muted{};
    void apply_mute(unsigned bits) { muted = bits; }
    unsigned voice_count() const { return 3; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Tone A", "Tone B", "Tone C"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_TONE, 0, VGM_VOICE_INFO_STATE | VGM_VOICE_INFO_MUTE, names[i]};
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) const {
        s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_PAN | VGM_VOICE_LEVEL;
        s.level = raw_level[i];
        s.pan_mask = (mask >> (2 * i)) & 3;
        s.active = s.pan_mask && s.level && (!chip->tmask[i] || !chip->nmask[i]);
        if (!chip->tmask[i] && chip->freq[i]) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock / (2.0 * divider * chip->freq[i]);
        }
    }
    bool configure(uint32_t variant, uint64_t options) {
        if (!chip)
            throw std::bad_alloc();
        if (options & 16) {
            if (variant != VGM_VARIANT_YM2149)
                return false;
            divider = 16;
        }
        extended_envelope = variant == VGM_VARIANT_AY8914;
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
        for (unsigned i = 0; i < 3; ++i)
            envelope_shift[i] = raw_level[i] = 0;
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
        // Preserve the AY8914 mode bits before translating the envelope request.
        if (w.address >= 8 && w.address <= 10)
            raw_level[w.address - 8] = value & (extended_envelope ? 63 : 31);
        if (extended_envelope && w.address >= 8 && w.address <= 10) {
            const auto mode = (value >> 4) & 3;
            envelope_shift[w.address - 8] = mode ? 3 - mode : 0;
            if (mode)
                value = 16; // Let emu2149 apply the envelope and tone/noise gates.
        }
        PSG_writeReg(chip.get(), w.address, value);
        return true;
    }
    static constexpr unsigned peak_voices = 3;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        PSG_calc(chip.get());
        out[0] = out[1] = 0;
        for (unsigned i = 0; i < 3; ++i) {
            if (muted & (1u << i))
                continue;
            float value = chip->ch_out[i] / 32768.f;
            // The AY table duplicates each level. Zero stays zero after attenuation.
            if (envelope_shift[i] && chip->ch_out[i])
                value = chip->voltbl[chip->env_ptr >> envelope_shift[i]] / 2048.f;
            if (mask & (1u << (2 * i)))
                out[0] += value;
            if (mask & (2u << (2 * i)))
                out[1] += value;
            if (peaks) {
                for (unsigned b = 0; b < 2; ++b)
                    if (mask & (1u << (2 * i + b)))
                        peaks[i][b] = std::max(peaks[i][b], std::abs(value));
            }
        }
    }
};
extern const vgm_get_plugin_api_fn ay_entry = Native<Ay>::entry;
} // namespace vgm
