// SPDX-License-Identifier: BSD-3-Clause
// Audio port of MAME 0.289 es5503.cpp/.h, Copyright R. Belmont.
// Timing and bus selection adapted for VGM. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
namespace vgm {
namespace {
struct Doc {
    static constexpr unsigned channels = 8, divider = 24;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_ES5503, 0,
                                                 VGM_CAP_REG8 | VGM_CAP_RAM | VGM_CAP_MULTI_OUTPUT |
                                                     VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.es5503",
                                                       "MAME ES5503",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    unsigned outputs{};
    static bool flags(uint64_t n) { return n == 1 || n == 2 || n == 4 || n == 8; }
    bool configure(uint32_t, uint64_t n) {
        if (!n)
            return false;
        outputs = unsigned(n);
        return true;
    }
    void roles(uint32_t* r) const {
        for (unsigned i = 0; i < outputs; ++i)
            r[i] = outputs == 1 ? VGM_OUTPUT_MONO : (i % 2 ? VGM_OUTPUT_RIGHT : VGM_OUTPUT_LEFT);
    }
    struct Osc {
        unsigned freq{}, volume{}, control{}, pointer{}, size{}, resolution{};
        uint32_t phase{};
        unsigned mode() const { return (control >> 1) & 3; }
        bool active() const { return !(control & 1); }
    };
    std::array<Osc, 32> voices{};
    std::array<uint8_t, 131072> ram{};
    std::array<int, channels> mix{};
    struct Contribution {
        unsigned bus;
        int value;
    };
    std::array<Contribution, 32> held{};
    unsigned enabled{}, requested{}, cycles{}, elapsed{};
    void reset() {
        voices = {};
        ram.fill(0);
        mix = {};
        held = {};
        enabled = requested = 1;
        cycles = elapsed = 0;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_RAM || m.region_id || m.address > ram.size() ||
            m.byte_count > ram.size() - m.address)
            return false;
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), ram.data() + m.address);
        return true;
    }
    void halt(unsigned i, bool zero, unsigned shift) {
        auto& o = voices[i];
        auto& partner = voices[i ^ 1];
        if (o.mode() == 2 && i && !(i & 1) && voices[i - 1].active())
            voices[i - 1].phase = 0;
        const bool retrigger = partner.mode() == 3 && !(i & 1) && o.mode() != 3;
        if ((zero || (o.mode() & 1)) && !retrigger)
            o.control |= 1;
        else
            o.phase -= ((256u << o.size) - 1) << shift;
        if (o.mode() == 3) {
            partner.control &= ~1u;
            partner.phase = 0;
        }
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        unsigned i = w.address & 31, d = w.value;
        auto& o = voices[i];
        switch (w.address >> 5) {
        case 0:
            o.freq = (o.freq & 0xff00) | d;
            break;
        case 1:
            o.freq = (o.freq & 255) | (d << 8);
            break;
        case 2:
            o.volume = d;
            break;
        case 3:
            break; // read-only sample latch
        case 4:
            o.pointer = d << 8;
            break;
        case 5:
            if (!o.active() && !(d & 1))
                o.phase = 0;
            if (o.active() && (d & 3) == 3)
                halt(i, false, 9 + o.resolution);
            o.control = d;
            break;
        case 6:
            o.pointer = (o.pointer & 65535) | ((d & 64) << 10);
            o.size = (d >> 3) & 7;
            o.resolution = d & 7;
            break;
        default:
            if (w.address > 0xe2)
                return false;
            if (w.address == 0xe1) {
                requested = ((d >> 1) & 31) + 1;
                if (!cycles)
                    enabled = requested;
            }
        }
        return true;
    }
    void update() {
        mix.fill(0);
        held = {};
        // Preserve the upstream channel/oscillator order for swap, sync and AM.
        for (unsigned bus = 0; bus < outputs; ++bus) {
            for (unsigned i = 0; i < enabled; ++i) {
                auto& o = voices[i];
                if (!o.active() || ((o.control >> 4) & (outputs - 1)) != bus)
                    continue;
                unsigned shift = 9 + o.resolution - o.size;
                unsigned index = o.phase >> shift, mask = (256u << o.size) - 1;
                auto value = ram[(o.pointer & ~mask) + (index & mask)];
                o.phase += o.freq;
                if (!value) {
                    halt(i, true, shift);
                    continue;
                }
                if (o.mode() == 2 && (i & 1)) {
                    if (i < 31 && voices[i + 1].active())
                        voices[i + 1].volume = value;
                } else {
                    // The highest enabled oscillator contributes three times.
                    held[i] = {bus, (int(value) - 128) * int(o.volume) * (i + 1 == enabled ? 3 : 1)};
                    mix[bus] += held[i].value;
                }
                if (index >= mask)
                    halt(i, false, shift);
            }
        }
    }
    void integrate(unsigned until) {
        cycles += until - elapsed;
        elapsed = until;
        unsigned period = 8 * (enabled + 2);
        if (cycles >= period) {
            cycles -= period;
            update();
            enabled = requested;
        }
    }
    static constexpr unsigned peak_voices = 32;
    void sample(float* out, float (*peaks)[channels] = nullptr) {
        integrate(divider);
        elapsed = 0;
        for (unsigned i = 0; i < outputs; ++i)
            out[i] = float(mix[i]) / 262144;
        if (peaks)
            for (unsigned i = 0; i < peak_voices; ++i) {
                auto& peak = peaks[i][held[i].bus];
                peak = std::max(peak, float(std::abs(held[i].value)) / 262144);
            }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn es5503_entry = Native<Doc>::entry;
} // namespace vgm
