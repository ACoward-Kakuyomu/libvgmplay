// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 src/devices/sound/k051649.cpp and k051649.h.
// Copyright Bryan McPhail. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>

namespace vgm {
namespace {
struct Scc {
    static constexpr unsigned channels = 1, clocks_per_sample = 8;
    unsigned divider = clocks_per_sample;
    static constexpr auto caps = VGM_CAP_REG8 | VGM_CAP_PORT | VGM_CAP_WAVETABLE | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_SCC, 0, caps};
    static constexpr vgm_chip_support_v1 variants[]{support, {VGM_CHIP_SCC, VGM_VARIANT_SCC_PLUS, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       2,
                                                       "mame.scc",
                                                       "MAME K051649 / K052539",
                                                       "1.3.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       variants};
    struct Channel {
        std::array<int8_t, 32> wave{};
        int frequency{}, clock{}, level = 15, sample{};
        unsigned position{};
        bool key{};
    };
    std::array<Channel, 5> voices;
    bool plus{};
    unsigned test{};
    static bool flags(uint64_t value) { return !value; }
    bool configure(uint32_t variant, uint64_t) {
        plus = variant == VGM_VARIANT_SCC_PLUS;
        return true;
    }
    void set_clock(uint32_t hz) {
        // eight chip clocks span four input clocks for half-clock MSX logs.
        divider = (hz == 1789772 || hz == 1789773) ? clocks_per_sample / 2 : clocks_per_sample;
    }
    unsigned muted{};
    void apply_mute(unsigned bits) { muted = bits; }
    unsigned voice_count() const { return 5; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Wave 1", "Wave 2", "Wave 3", "Wave 4", "Wave 5"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_WAVE, 0, VGM_VOICE_INFO_STATE | VGM_VOICE_INFO_MUTE, names[i]};
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) const {
        const auto& v = voices[i];
        s.valid_fields = VGM_VOICE_KEY_ON | VGM_VOICE_ACTIVE | VGM_VOICE_LEVEL;
        s.key_on = v.key;
        s.level = unsigned(v.level);
        if (v.frequency > 8) {
            s.active = v.key && v.level;
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = double(clock) * clocks_per_sample / (divider * 32.0 * (v.frequency + 1));
        }
    }
    void reset() {
        voices = {};
        test = 0;
    }
    void wave(bool independent, unsigned a, uint8_t value) {
        if ((test & 64) || (!independent && (test & 128) && a >= 96))
            return;
        voices[a / 32].wave[a % 32] = int8_t(value);
        if (!independent && a >= 96)
            voices[4].wave[a % 32] = int8_t(value);
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_WAVETABLE || m.region_id || m.image_size > (plus ? 160u : 128u))
            return false;
        for (unsigned i = 0; i < m.byte_count; ++i)
            wave(plus, unsigned(m.address) + i, m.bytes[i]);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_PORT)
            return false;
        auto a = w.address, d = w.value;
        switch (w.port) {
        case 0:
        case 4:
            if (w.port == 4 ? (!plus || a >= 160) : a >= 128)
                return false;
            wave(w.port == 4, a, uint8_t(d));
            return true;
        case 1: {
            if (a >= 10)
                return false;
            auto& v = voices[a / 2];
            v.frequency = (a & 1) ? (v.frequency & 255) | int((d & 15) << 8) : (v.frequency & 0xf00) | int(d);
            if (test & 32)
                v.position = 0;
            v.clock = -1;
            return true;
        }
        case 2:
            if (a >= 5)
                return false;
            voices[a].level = int(d & 15);
            return true;
        case 3: // One key mask for all voices, independent of the address byte.
            for (unsigned i = 0; i < 5; ++i)
                voices[i].key = (d & (1u << i)) != 0;
            return true;
        case 5:
            if (a)
                return false;
            test = d;
            return true;
        default:
            return false;
        }
    }
    static constexpr unsigned peak_voices = 5;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        int sum = 0;
        for (unsigned id = 0; id < peak_voices; ++id) {
            auto& v = voices[id];
            int contribution = 0;
            for (unsigned i = 0; i < clocks_per_sample; ++i) {
                if (v.frequency > 8) {
                    if (++v.clock > v.frequency) {
                        v.position = (v.position + 1) & 31;
                        v.clock = 0;
                    }
                    if (!v.clock)
                        v.sample = v.key ? v.wave[v.position] * v.level : 0;
                }
                contribution += v.sample >> 4;
            }
            if (muted & (1u << id))
                contribution = 0;
            sum += contribution;
            if (peaks) {
                float& peak = (*peaks++)[0];
                peak = std::max(peak, std::abs(float(contribution)) / (1024 * clocks_per_sample));
            }
        }
        *out = float(sum) / (1024 * clocks_per_sample);
    }
};
} // namespace
extern const vgm_get_plugin_api_fn scc_entry = Native<Scc>::entry;
} // namespace vgm
