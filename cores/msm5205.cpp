// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 msm5205.cpp / msm5205.h.
// Copyright Aaron Giles. ADPCM library by Mirko Buffoni. See THIRD_PARTY_NOTICES.md.
// VGM register mapping and initial silence until the first DATA write.
#include "native.hpp"
#include "oki_adpcm.hpp"
#include "../src/backend/msm5205.hpp"
#include <vgm/registry.hpp>
namespace vgm {
namespace {
struct Msm5205 {
    static constexpr unsigned channels = 1;
    unsigned divider = 1, elapsed{};
    int sum{};
    bool write_sync{};
    void set_clock(uint32_t hz) { divider = hz > 1000000 ? 2 : 1; }
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_MSM5205, 0, VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.msm5205",
                                                       "MAME MSM5205",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static constexpr unsigned half_period[]{48, 24, 32, 0};
    static bool flags(uint64_t v) { return v < 8; }
    unsigned initial{}, mode{}, remaining{}, capture{}, data{};
    bool four_bits{}, vck{}, reset_pin{}, supplied{};
    OkiAdpcm decoder;
    bool configure(uint32_t, uint64_t value) {
        initial = unsigned(value);
        return true;
    }
    void reset() {
        elapsed = 0;
        sum = 0;
        mode = initial & 3;
        remaining = half_period[mode];
        four_bits = (initial & 4) != 0;
        capture = data = 0;
        vck = reset_pin = supplied = false;
        decoder = {};
    }
    void set_vck(bool high) {
        if (vck && !high)
            capture = 6;
        vck = high;
    }
    bool write(const vgm_write_v1& w) {
        switch (w.address) {
        case 0:
            reset_pin = (w.value & 1) != 0;
            if (write_sync && reset_pin)
                decoder = {};
            break;
        case 1:
            data = four_bits ? w.value & 15 : (w.value & 7) << 1;
            supplied = true;
            if (write_sync && !reset_pin)
                decoder.decode(data, 2048);
            break;
        case 2:
            if (mode != 3)
                return false;
            set_vck((w.value & 1) != 0);
            break;
        case 4:
            if (mode != (w.value & 3)) {
                mode = w.value & 3;
                remaining = half_period[mode];
            }
            break;
        case 5:
            four_bits = w.value != 0;
            break;
        default:
            return false;
        }
        return true;
    }
    void integrate(unsigned until) {
        for (; elapsed < until; ++elapsed) {
            // Accumulate the held DAC value before processing the closing edge.
            sum += decoder.signal & ~3;
            if (write_sync)
                continue;
            if (capture && !--capture) {
                if (reset_pin)
                    decoder = {};
                else if (supplied)
                    decoder.decode(data, 2048);
            }
            if (remaining && !--remaining) {
                set_vck(!vck);
                remaining = half_period[mode];
            }
        }
    }
    static constexpr unsigned peak_voices = 1;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        integrate(divider);
        out[0] = float(sum) / float(4096 * divider);
        if (peaks)
            peaks[0][0] = std::max(peaks[0][0], std::abs(out[0]));
        elapsed = 0;
        sum = 0;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn msm5205_entry = Native<Msm5205>::entry;
bool enable_msm5205_write_sync(Core& core) {
    constexpr vgm_host_api_v1 host{sizeof(host), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0};
    if (core.factory.module || core.factory.api != msm5205_entry(host.abi_major, host.abi_minor, &host))
        return false;
    Native<Msm5205>::get(core.instance.get())->chip.write_sync = true;
    return true;
}
} // namespace vgm
