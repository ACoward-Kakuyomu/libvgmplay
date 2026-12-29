// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 c6280.cpp / c6280.h.
// Copyright Charles MacDonald. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Hudson {
    static constexpr unsigned channels = 2, divider = 4;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_HUC6280, 0,
                                                 VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE | VGM_CAP_STEREO};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.huc6280",
                                                       "MAME HuC6280",
                                                       "1.3.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }

    struct Voice {
        int frequency{}, timer{}, noise_timer{}, dda{};
        unsigned control{}, balance{}, noise{}, seed{1}, index{};
        std::array<int, 32> wave{};
        int period() const { return frequency ? frequency : 4096; }
        void clock(int step) {
            if (--timer <= 0) {
                timer = step;
                index = (index + 1) & 31;
            }
        }
    };
    std::array<Voice, 8> voices{};
    std::array<int, 32> volume{};
    unsigned selected{}, master{}, depth{}, elapsed{};
    int lfo{};
    static constexpr unsigned peak_voices = 6;
    std::array<std::array<int, 2>, peak_voices> partial{};
    Hudson() {
        double gain = 65535. / 6 / 32;
        for (unsigned i = 0; i < 31; ++i) {
            volume[i] = int(gain);
            gain /= std::pow(10., 1.5 / 20);
        }
    }
    void reset() {
        voices = {};
        selected = master = depth = elapsed = 0;
        partial = {};
        lfo = 0;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        auto& c = voices[selected];
        auto v = w.value;
        switch (w.address & 15) {
        case 0:
            selected = v & 7;
            break;
        case 1:
            master = v;
            break;
        case 2:
            c.frequency = (c.frequency & 3840) | int(v);
            break;
        case 3:
            c.frequency = (c.frequency & 255) | int((v & 15) << 8);
            break;
        case 4:
            if ((c.control & 64) && !(v & 64))
                c.index = 0;
            if (!(c.control & 128) && (v & 128))
                c.timer = c.frequency;
            c.control = v;
            break;
        case 5:
            c.balance = v;
            break;
        case 6:
            if (c.control & 64)
                c.dda = int(v & 31);
            else {
                c.wave[c.index] = int(v & 31);
                if (!(c.control & 128))
                    c.index = (c.index + 1) & 31;
            }
            break;
        case 7:
            c.noise = v;
            break;
        case 8:
            lfo = int(v);
            break;
        case 9:
            depth = v;
            break;
        default:
            return false;
        }
        return true;
    }
    int value(unsigned i, Voice& c) {
        if (i >= 4 && (c.noise & 128)) {
            auto bits = c.seed;
            if (--c.noise_timer <= 0) {
                c.noise_timer = int(31 - (c.noise & 31)) * 64;
                unsigned feedback = bits ^ (bits >> 1) ^ (bits >> 11) ^ (bits >> 12) ^ (bits >> 17);
                c.seed = (bits >> 1) | ((feedback & 1) << 17);
            }
            return bits & 1 ? 15 : -16;
        }
        if (c.control & 64)
            return c.dda - 16;
        int step = c.period();
        if ((depth & 3) && i == 0) {
            auto& mod = voices[1];
            if (depth & 128) {
                mod.index = 0;
                mod.timer = mod.period() * lfo;
            } else {
                step += (mod.wave[mod.index] - 16) * (1 << (2 * ((depth & 3) - 1)));
                mod.clock(mod.period() * lfo);
            }
        }
        int v = c.wave[c.index] - 16;
        if (i != 1 || !(depth & 3))
            c.clock(step);
        return v;
    }
    int gain(const Voice& c, unsigned shift) const {
        static constexpr int scale[]{0, 3, 5, 7, 9, 11, 13, 15, 16, 19, 21, 23, 25, 27, 29, 31};
        int attenuation = 93 - scale[(master >> shift) & 15] - scale[(c.balance >> shift) & 15] -
                          int(c.control & 31);
        return volume[std::min(31, attenuation)];
    }
    unsigned muted{};
    void apply_mute(unsigned bits) { muted = bits; }
    unsigned voice_count() const { return 6; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Wave 1", "Wave 2", "Wave 3", "Wave 4", "Wave 5", "Wave 6"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_WAVE, 0, VGM_VOICE_INFO_STATE | VGM_VOICE_INFO_MUTE, names[i]};
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) const {
        const auto& c = voices[i];
        s.valid_fields = VGM_VOICE_LEVEL | VGM_VOICE_PAN | VGM_VOICE_ACTIVE;
        s.level = c.control & 31;
        s.pan_mask = (gain(c, 4) ? 1u : 0u) | (gain(c, 0) ? 2u : 0u);
        s.active = (c.control & 128) && s.pan_mask;
        if (i >= 4 && (c.noise & 128))
            s.kind = VGM_VOICE_NOISE;
        else if (!(c.control & 64) && !(i == 1 && (depth & 3))) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock / (32.0 * c.period());
        }
    }
    void integrate(unsigned until) {
        for (; elapsed < until; ++elapsed) {
            for (unsigned i = 0; i < 6; ++i) {
                auto& c = voices[i];
                if (!(c.control & 128))
                    continue;
                int v = value(i, c);
                partial[i][0] += v * gain(c, 4);
                partial[i][1] += v * gain(c, 0);
            }
        }
    }
    void sample(float* out, float (*peaks)[2] = nullptr) {
        integrate(divider);
        for (unsigned bus = 0; bus < 2; ++bus) {
            int total = 0;
            for (unsigned i = 0; i < peak_voices; ++i) {
                const int value = (muted & (1u << i)) ? 0 : partial[i][bus];
                total += value;
                if (peaks)
                    peaks[i][bus] = std::max(peaks[i][bus], std::abs(float(value)) / (32768 * divider));
            }
            out[bus] = float(total) / (32768 * divider);
        }
        partial = {};
        elapsed = 0;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn huc6280_entry = Native<Hudson>::entry;
} // namespace vgm
