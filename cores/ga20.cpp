// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 iremga20.cpp / iremga20.h.
// Copyright Acho A. Tang, R. Belmont, Valley Bell. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Irem {
    static constexpr unsigned channels = 2, divider = 4;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_GA20, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_TIMING_SAMPLE | VGM_CAP_STEREO};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.ga20",
                                                       "MAME GA20",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        unsigned position{}, count{}, volume{};
        bool active{};
    };
    std::array<Voice, 4> voices{};
    std::array<uint8_t, 32> regs{};
    std::vector<uint8_t> rom;
    void reset() {
        voices = {};
        regs = {};
        rom.clear();
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x100000)
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        unsigned a = w.address & 31;
        auto& voice = voices[a / 8];
        regs[a] = uint8_t(w.value);
        if ((a & 7) == 5)
            voice.volume = w.value * 256 / (w.value + 10);
        if ((a & 7) == 6) {
            voice.active = w.value & 2;
            if (voice.active) {
                voice.position = (regs[a - 6] + 256u * regs[a - 5]) * 16;
                voice.count = 256;
            }
        }
        return true;
    }
    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int sum = 0;
        for (unsigned i = 0; i < 4; ++i) {
            auto& v = voices[i];
            if (!v.active)
                continue;
            auto data = rom.at(v.position);
            if (!data) {
                v.active = false;
                continue;
            }
            int value = (int(data) - 128) * int(v.volume);
            sum += value;
            if (peaks)
                peaks[i][0] = peaks[i][1] = std::max(peaks[i][0], std::abs(float(value)) / 131072);
            if (--v.count <= regs[8 * i + 4]) {
                ++v.position;
                v.count = 256;
            }
        }
        out[0] = out[1] = float(sum) / 131072;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn ga20_entry = Native<Irem>::entry;
} // namespace vgm
