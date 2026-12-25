// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 k005289.cpp / k005289.h.
// Copyright Bryan McPhail. See THIRD_PARTY_NOTICES.md.
// VGM register mapping, sparse PROM and four-clock averaging.
#include "native.hpp"
#include <array>
#include <stdexcept>
namespace vgm {
namespace {
struct K005289 {
    static constexpr unsigned channels = 1, divider = 4, width_bits = 12;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_K005289, 0, VGM_CAP_PACKED | VGM_CAP_RAM | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.k005289",
                                                       "MAME K005289",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        int counter{}, reload{}, latch{}, volume{};
        unsigned wave{}, phase{};
    };
    std::array<Voice, 2> voices{};
    std::array<int8_t, 512> prom{};
    unsigned elapsed{};
    std::array<int, 2> sum{};
    void reset() {
        voices = {};
        prom.fill(-1);
        elapsed = 0;
        sum = {};
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_RAM || m.region_id || m.address > prom.size() ||
            m.byte_count > prom.size() - m.address)
            return false;
        for (size_t i = 0; i < m.byte_count; ++i)
            prom[size_t(m.address) + i] = int8_t(m.bytes[i] & 15);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address > 5)
            return false;
        auto& v = voices[w.address & 1];
        if (w.address < 2) {
            v.volume = int(w.value & 15);
            v.wave = w.value & 0xe0;
        } else if (w.address < 4)
            v.latch = 4095 - int(w.value);
        else
            v.reload = v.latch; // TG does not restart a running period.
        return true;
    }
    void integrate(unsigned until) {
        for (; elapsed < until; ++elapsed) {
            for (unsigned i = 0; i < 2; ++i) {
                auto& v = voices[i];
                if (--v.counter < 0) {
                    v.phase = (v.phase + 1) & 31;
                    v.counter = v.reload;
                }
                if (!v.volume)
                    continue;
                const int value = prom[256 * i + v.wave + v.phase];
                if (value < 0)
                    throw std::out_of_range("missing K005289 PROM byte");
                sum[i] += (value - 8) * v.volume;
            }
        }
    }
    static constexpr unsigned peak_voices = 2;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        integrate(divider);
        out[0] = float(sum[0] + sum[1]) / (512 * divider);
        if (peaks)
            for (unsigned i = 0; i < 2; ++i)
                peaks[i][0] = std::max(peaks[i][0], float(std::abs(sum[i])) / (512 * divider));
        elapsed = 0;
        sum = {};
    }
};
} // namespace
extern const vgm_get_plugin_api_fn k005289_entry = Native<K005289>::entry;
} // namespace vgm
