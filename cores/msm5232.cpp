// SPDX-License-Identifier: MIT
// OKI MSM5232RS, pp. 12-24 (fig. 3, tables 1-4).
#include "native.hpp"
#include "ta7630.hpp"
#include "../src/backend/msm5232.hpp"
#include <vgm/registry.hpp>

namespace vgm {
namespace {
struct Msm5232 {
    static constexpr unsigned channels = 1, divider = 16;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_MSM5232, 0, VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "native.msm5232",
                                                       "MSM5232 with TA7630 gain",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "MIT AND BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    // Each entry is the fraction of the remaining voltage difference after 16 clocks.
    double attack[8]{}, decay[16]{};
    void set_clock(uint32_t hz) {
        // Tables 3 and 4 give nominal times for 0.39 uF. Use 1 uF on every CAP pin.
        auto factor = [hz](double ms) {
            return std::pow(0.1, 1000. * divider * 0.39 / (hz * ms));
        };
        for (unsigned i = 0; i < 8; ++i) {
            const unsigned speed = i < 4 ? i : i & 5;
            attack[i] = factor(2u << speed);
            decay[i] = factor(speed == 5 ? 1300 : 40u << speed);
            decay[8 + i] = factor(speed == 0 ? 330 : 250u << speed);
        }
    }
    struct Group {
        unsigned control{}, at{}, dt{}, volume{15};
        bool enabled() const { return control & 32; }
        bool sustain() const { return control & 16; }
    };
    struct Voice {
        bool gate{}, noise{}, charging{};
        double level{};
        unsigned period{506}, fraction{}, counter{}, shift{7};

        void tune(unsigned pd) {
            // Table 1: one low endpoint followed by seven twelve-note blocks.
            constexpr unsigned scale[]{478, 451, 426, 402, 379, 358, 338, 319, 301, 284, 268, 253};
            unsigned next = pd ? scale[(pd - 1) % 12] : 506;
            fraction = fraction * next / period;
            period = next;
            shift = pd ? 7 - (pd - 1) / 12 : 7;
        }
        // A counter edge occurs every period/2 input clocks. Integrate in half clocks
        // so odd divisors and writes inside a PCM interval retain their phase.
        int tone(unsigned clocks, unsigned mask) {
            int total = 0;
            unsigned left = clocks * 2;
            while (left) {
                unsigned span = std::min(left, period - fraction);
                for (unsigned i = 0; i < 4; ++i) {
                    if (mask & (1u << i)) {
                        unsigned tap = shift > i ? shift - i : 0;
                        total += (counter >> tap) & 1 ? int(span) : -int(span);
                    }
                }
                left -= span;
                fraction += span;
                if (fraction == period) {
                    fraction = 0;
                    ++counter;
                }
            }
            return total;
        }
    };
    std::array<Group, 2> groups{};
    std::array<Voice, 8> voices{};
    bool compatibility{};
    unsigned elapsed{}, noise_phase{}, noise_edges{};
    uint32_t lfsr{};
    double sum{};
    std::array<double, 8> partial{};
    void reset() {
        groups = {};
        voices = {};
        elapsed = noise_phase = noise_edges = 0;
        lfsr = 1;
        sum = 0;
        partial = {};
    }
    bool write(const vgm_write_v1& w) {
        if (w.port || w.kind != VGM_WRITE_REG)
            return false;
        const auto a = w.address, data = w.value;
        if (a < 8) {
            auto& v = voices[a];
            const auto& g = groups[a / 4];
            const bool gate = data & 128;
            if (gate) {
                unsigned pd = data & 127;
                v.noise = pd == 127 || (compatibility && pd == 0x5f);
                if (!v.noise) {
                    if (pd > 0x54)
                        return false;
                    v.tune(pd);
                }
                if (!v.gate || (compatibility && !g.sustain()))
                    v.charging = true;
            } else {
                v.charging = false;
            }
            v.gate = gate;
            return true;
        }
        auto& g = groups[a & 1];
        switch (a) {
        case 8: case 9: g.at = data & 7; break;
        case 10: case 11: g.dt = data & 15; break;
        case 12: case 13: {
            const bool was_enabled = g.enabled(), held = g.sustain();
            g.control = data;
            for (unsigned i = 4 * (a & 1); i < 4 * (a & 1) + 4; ++i) {
                auto& v = voices[i];
                if (!g.enabled())
                    v.level = 0;
                if (!was_enabled || held != g.sustain())
                    v.charging = v.gate && (g.sustain() || v.level < 0.9);
            }
            break;
        }
        case 0x1e: case 0x1f: g.volume = data & 15; break;
        default: return false;
        }
        return true;
    }
    void integrate(unsigned until) {
        if (elapsed >= until)
            return;
        const unsigned clocks = until - elapsed;
        // Approximate common noise source. Its shift interval divides the PCM grid.
        for (unsigned i = 0; i < voices.size(); ++i) {
            auto& v = voices[i];
            const auto& g = groups[i / 4];
            int area = 0;
            if (v.noise) {
                for (unsigned j = 0; j < 4; ++j)
                    if (g.control & (1u << j))
                        area += ((noise_edges >> (3 - j)) & 1 ? 2 : -2) * int(clocks);
            } else {
                area = v.tone(clocks, g.control);
            }
            if (!g.enabled() || (!v.gate && v.level == 0))
                continue;
            const double value = area * v.level * ta7630_gain[g.volume];
            sum += value;
            partial[i] += value;
            double f = v.charging ? attack[g.at] : decay[v.gate || g.sustain() ? g.dt : 0];
            if (clocks != divider)
                f = std::pow(f, double(clocks) / divider);
            if (v.charging) {
                v.level = 1 - (1 - v.level) * f;
                if (!g.sustain() && v.level >= 0.9)
                    v.charging = false;
            } else {
                v.level *= f;
                if (v.level < 1e-12)
                    v.level = 0;
            }
        }
        elapsed = until;
    }
    static constexpr unsigned peak_voices = 8;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        integrate(divider);
        out[0] = float(sum / (2 * divider * 32));
        if (peaks)
            for (unsigned i = 0; i < peak_voices; ++i)
                peaks[i][0] = std::max(peaks[i][0], std::abs(float(partial[i] / (2 * divider * 32))));
        sum = 0;
        partial = {};
        elapsed = 0;
        if (++noise_phase == 8) {
            noise_phase = 0;
            const auto next = (lfsr >> 1) | (((lfsr ^ (lfsr >> 3)) & 1) << 16);
            noise_edges += (lfsr ^ next) & 1;
            lfsr = next;
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn msm5232_entry = Native<Msm5232>::entry;
bool enable_msm5232_compatibility(Core& core) {
    constexpr vgm_host_api_v1 host{sizeof(host), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0};
    if (core.factory.module || core.factory.api != msm5232_entry(host.abi_major, host.abi_minor, &host))
        return false;
    Native<Msm5232>::get(core.instance.get())->chip.compatibility = true;
    return true;
}
} // namespace vgm
