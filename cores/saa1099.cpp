// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 saa1099.cpp / saa1099.h.
// Copyright Juergen Buchmueller, Manuel Abadia. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Philips {
    static constexpr unsigned channels = 2, divider = 256;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_SAA1099, 0,
                                                 VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE | VGM_CAP_STEREO};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.saa1099",
                                                       "MAME SAA1099",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Group {
        unsigned step{}, bits{0x3ffff};
        int noiseTime{}, level[2]{};
    };
    std::array<Group, 2> groups{};
    std::array<unsigned, 29> regs{};
    std::array<int, 6> timer{};
    unsigned high{};
    void reset() {
        groups = {};
        regs = {};
        timer = {};
        high = 0;
    }
    int period(unsigned i) const {
        unsigned octave = (regs[16 + i / 2] >> (4 * (i & 1))) & 7;
        return int((511 - regs[8 + i]) << (8 - octave));
    }
    unsigned voice_count() const { return 6; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Tone 1", "Tone 2", "Tone 3", "Tone 4", "Tone 5", "Tone 6"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_TONE, 0, VGM_VOICE_INFO_STATE, names[i]};
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) const {
        s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_PAN;
        s.pan_mask = (regs[i] & 15 ? 1u : 0u) | (regs[i] & 240 ? 2u : 0u);
        const unsigned bit = 1u << i;
        s.active = (regs[28] & 1) && s.pan_mask && ((regs[20] | regs[21]) & bit);
        if (regs[20] & bit) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock / (2.0 * period(i));
        } else if (regs[21] & bit)
            s.kind = VGM_VOICE_NOISE;
    }
    void clockEnvelope(unsigned i) {
        auto& g = groups[i];
        auto control = regs[24 + i];
        if (!(control & 128)) {
            g.level[0] = g.level[1] = 16;
            return;
        }
        g.step = ((g.step + 1) & 63) | (g.step & 32);
        int ramp = int(g.step & 15);
        int triangle = (g.step & 16) ? 15 - ramp : ramp;
        int levels[]{0,
                     15,
                     g.step < 16 ? 15 - ramp : 0,
                     15 - ramp,
                     g.step < 32 ? triangle : 0,
                     triangle,
                     g.step < 16 ? ramp : 0,
                     ramp};
        int level = levels[(control >> 1) & 7], mask = control & 16 ? 14 : 15;
        g.level[0] = level & mask;
        g.level[1] = (control & 1 ? 15 - level : level) & mask;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        auto a = w.address;
        // CMS logs may clear the entire five-bit register space.
        if (a >= regs.size())
            return a <= 0x1f && w.value == 0;
        if (a == 24 || a == 25) {
            // BD selects the register before writing its value. Both banks see this edge.
            for (unsigned i = 0; i < 2; ++i)
                if (regs[24 + i] & 32)
                    clockEnvelope(i);
            groups[a - 24].step = 0;
        }
        if (a == 28 && (w.value & 2)) {
            high = 0;
            for (unsigned i = 0; i < 6; ++i)
                timer[i] = period(i);
        }
        regs[a] = w.value;
        return true;
    }
    static constexpr unsigned peak_voices = 6;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        out[0] = out[1] = 0;
        if (!(regs[28] & 1))
            return;
        int total[2]{};
        for (unsigned i = 0; i < 6; ++i) {
            unsigned bank = i / 3, bit = 1u << i;
            auto& g = groups[bank];
            if (timer[i] <= 0) {
                timer[i] += period(i);
                high ^= bit;
                if (i % 3 == 1 && !(regs[24 + bank] & 32))
                    clockEnvelope(bank);
            }
            timer[i] -= 256;
            bool tone = regs[20] & bit, noise = regs[21] & bit;
            if (tone ? !(high & bit) : !(noise && (g.bits & 1)))
                continue;
            for (unsigned side = 0; side < 2; ++side) {
                int amp = int((regs[i] >> (4 * side)) & 15) * 32767 / 16;
                const int gain = (regs[24 + bank] & 128) ? g.level[side] : 16;
                const int signal = amp * gain / 16 / (tone && noise && (g.bits & 1) ? 2 : 1);
                total[side] += signal;
                if (peaks)
                    peaks[i][side] = std::max(peaks[i][side], float(signal) / (32768 * 6));
            }
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto& g = groups[i];
            if (g.noiseTime <= 0) {
                unsigned speed = (regs[22] >> (4 * i)) & 3;
                g.noiseTime += speed == 3 ? period(i * 3) : 256 << speed;
                g.bits = ((g.bits << 1) & 0x3ffff) | (((g.bits >> 17) ^ (g.bits >> 10)) & 1);
            }
            g.noiseTime -= 256;
            out[i] = float(total[i]) / (32768 * 6);
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn saa1099_entry = Native<Philips>::entry;
} // namespace vgm
