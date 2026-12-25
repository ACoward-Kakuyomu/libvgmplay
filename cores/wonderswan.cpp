// SPDX-License-Identifier: MIT
#include "native.hpp"
#include "wonderswan.h"
namespace vgm {
namespace {
struct Swan {
    static constexpr unsigned channels = 2, divider = 128;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_WONDERSWAN, 0, VGM_CAP_REG8 | VGM_CAP_MMIO | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "tetorica.wonderswan",
                                                       "Tetorica WonderSwan",
                                                       "1.2.0",
                                                       "cd57151d84d443e9e507c9ac0c63e47c723baeeb",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    // One tick per call. Native supplies the actual rate as clock / 128.
    WonderSwan device{3072000, 24000};
    unsigned output_control{};
    void reset() {
        output_control = 0;
        device.reset();
    }
    bool write(const vgm_write_v1& w) {
        if (w.port)
            return false;
        if (w.kind == VGM_WRITE_MMIO && w.address < 0x4000)
            device.writeMemory(w.address, uint8_t(w.value));
        else if (w.kind == VGM_WRITE_REG && w.address < 32) {
            auto value = uint8_t(w.value);
            if (w.address == 0x11) {
                output_control = value;
                // Tetorica needs the headphone gate to clock and mix the four voices.
                if (value & 1)
                    value |= 8;
            }
            device.writeRegister(0x80 + w.address, value);
        } else
            return false;
        return true;
    }
    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[channels] = nullptr) {
        device.generate(out, out + 1, 1);
        const bool speaker = (output_control & 9) == 1;
        const unsigned shift = (output_control >> 1) & 3;
        if (peaks)
            for (unsigned i = 0; i < peak_voices; ++i) {
                const unsigned l = device.voiceLeft(i), r = device.voiceRight(i);
                const float mono = float(l + r) / (256u << shift);
                peaks[i][0] = std::max(peaks[i][0], speaker ? mono : float(l) / 1024);
                peaks[i][1] = std::max(peaks[i][1], speaker ? mono : float(r) / 1024);
            }
        if (speaker) {
            // The stereo path returns exact multiples of 1/1024. Recover both
            // DAC sums, then apply the speaker shift and 8-bit wrap.
            const unsigned sum = unsigned(out[0] * 1024) + unsigned(out[1] * 1024);
            out[0] = out[1] = ((sum >> shift) & 255) / 256.f;
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn wonderswan_entry = Native<Swan>::entry;
} // namespace vgm
