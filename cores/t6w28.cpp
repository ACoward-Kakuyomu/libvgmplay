// SPDX-License-Identifier: BSD-3-Clause
// Copyright Wilbert Pol. Adapted from MAME 0.289 t6w28.cpp and t6w28.h.
// Standalone, continuously clocked stereo synthesis.
#include "native.hpp"

namespace vgm {
namespace {
struct T6w28 {
    static constexpr uint32_t channels = 2, divider = 16;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_SN76489, VGM_VARIANT_T6W28, VGM_CAP_REG8 | VGM_CAP_PORT | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{
        sizeof(vgm_core_descriptor_v1), 1, "mame.t6w28", "MAME T6W28", "1.2.0",
        "f34f02505e32c1993c6a782b6814232cbfc74e36", "BSD-3-Clause", &support};
    static bool flags(uint64_t v) { return v == 0x100006; }

    unsigned latch[2]{}, reg[2][8]{};
    unsigned level[16]{}, period[4]{}, count[4]{}, seed{};
    bool high[3]{};

    unsigned voice_count() const { return 4; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Tone 1", "Tone 2", "Tone 3", "Noise"};
        return {sizeof(vgm_voice_info_v1), i, uint32_t(i == 3 ? VGM_VOICE_NOISE : VGM_VOICE_TONE),
                0, VGM_VOICE_INFO_STATE, names[i]};
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) const {
        s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_PAN;
        const unsigned volume = 2 * i + 1;
        s.pan_mask = (reg[1][volume] < 15 ? 1u : 0u) | (reg[0][volume] < 15 ? 2u : 0u);
        s.active = s.pan_mask != 0;
        if (i < 3 && reg[1][2 * i]) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock / (2.0 * divider * period[i]);
        }
    }
    void reset() {
        *this = {};
        for (auto& bank : reg)
            for (unsigned i = 1; i < 8; i += 2)
                bank[i] = 15;
        double gain = 32767 / 3;
        for (unsigned i = 0; i < 15; ++i) {
            level[i] = unsigned(gain);
            gain /= 1.258925412;
        }
        for (unsigned i = 0; i < 4; ++i)
            count[i] = period[i] = 1;
        seed = 0x4000;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_PORT || w.port > 1 || w.address)
            return false;
        auto& index = latch[w.port];
        if (w.value & 128)
            index = (w.value >> 4) & 7;
        auto& value = reg[w.port][index];
        const bool tone = !(index & 1) && index < 6;
        if (tone && !(w.value & 128))
            value = (value & 15) | ((w.value & 63) << 4);
        else
            value = (value & 0x3f0) | (w.value & 15);
        if (w.port == 1 && tone)
            period[index / 2] = std::max(1u, value);
        if (w.port == 0) {
            const unsigned mode = reg[0][6] & 3;
            if (index == 6)
                seed = 0x8000;
            if (index == 6 || (index == 4 && mode == 3))
                period[3] = mode == 3 ? 2 * std::max(1u, reg[0][4]) : 32u << mode;
        }
        return true;
    }
    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        // All periods are whole native frames. Emit the interval before its closing edge.
        unsigned left = 0, right = 0;
        for (unsigned i = 0; i < 4; ++i) {
            if (i < 3 ? high[i] : (seed & 1) != 0) {
                const auto l = level[reg[1][2 * i + 1]], r = level[reg[0][2 * i + 1]];
                left += l;
                right += r;
                if (peaks) {
                    peaks[i][0] = std::max(peaks[i][0], float(l) / 32768);
                    peaks[i][1] = std::max(peaks[i][1], float(r) / 32768);
                }
            }
            if (--count[i] == 0) {
                count[i] = period[i];
                if (i < 3)
                    high[i] = !high[i];
                else {
                    unsigned feedback = (reg[0][6] & 4) ? (seed >> 1) ^ (seed >> 2) : seed;
                    seed = (seed >> 1) | ((feedback & 1) << 15);
                }
            }
        }
        out[0] = float(std::min(left, 32767u)) / 32768;
        out[1] = float(std::min(right, 32767u)) / 32768;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn t6w28_entry = Native<T6w28>::entry;
} // namespace vgm
