// SPDX-License-Identifier: MIT
#include "native.hpp"
#include <pwm32x_core.h>

namespace vgm {
namespace {
struct Pwm {
    static constexpr uint32_t channels = 2, divider = 128, width_bits = 12;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_PWM, 0,
                                                 VGM_CAP_PACKED | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "tetorica.pwm",
                                                       "Tetorica 32X PWM",
                                                       "1.0.0",
                                                       "cd57151d84d443e9e507c9ac0c63e47c723baeeb",
                                                       "BSD-3-Clause",
                                                       &support};

    // Native schedules clock/128 frames per second. The integrator uses only the ratio.
    tetorica::pwm32x::Core core{divider, 1, 1.0, true};
    static bool flags(uint64_t v) { return v == 0; }
    void reset() { core.reset(); }
    bool memory(const vgm_memory_v1&) { return false; }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address > 4)
            return false;
        core.write(w.address, w.value);
        return true;
    }
    void sample(float* out) { core.sample(out[0], out[1]); }
};
} // namespace
extern const vgm_get_plugin_api_fn pwm_entry = Native<Pwm>::entry;
} // namespace vgm
