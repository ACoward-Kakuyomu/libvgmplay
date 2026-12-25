// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 c352.cpp / c352.h.
// Copyright R. Belmont, superctr. See THIRD_PARTY_NOTICES.md.
#include "namco_mulaw.hpp"
#include "native.hpp"
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Namco {
    static constexpr unsigned channels = 4;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_C352, 0,
                                                 VGM_CAP_REG16 | VGM_CAP_ROM | VGM_CAP_MULTI_OUTPUT |
                                                     VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.c352",
                                                       "MAME C352",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return v && v <= 1020 && !(v & 3); }
    static constexpr unsigned width_bits = 16;
    unsigned divider{};
    static void roles(uint32_t* r) {
        r[0] = r[2] = VGM_OUTPUT_LEFT;
        r[1] = r[3] = VGM_OUTPUT_RIGHT;
    }
    enum Flag : unsigned {
        rev = 1,
        loop = 2,
        unfiltered = 4,
        mulaw = 8,
        noise = 16,
        link = 32,
        backward = 64,
        phaseRight = 128,
        phaseFront = 256,
        phaseRear = 512,
        history = 2048,
        keyOff = 8192,
        keyOn = 16384,
        busy = 32768
    };
    struct Voice {
        std::array<unsigned, 8> reg{};
        unsigned pos{}, counter{};
        std::array<int, 4> level{};
        int value{}, previous{};
    };
    std::array<Voice, 32> voices{};
    std::vector<uint8_t> rom;
    unsigned random{};
    bool configure(uint32_t, uint64_t div) {
        divider = unsigned(div);
        return divider != 0;
    }
    void reset() {
        voices = {};
        rom.clear();
        random = 0x1234;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x1000000)
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        if (w.address < 256) {
            voices[w.address / 8].reg[w.address & 7] = w.value;
            return true;
        }
        if (w.address == 0x200)
            return true; // Global control has no audio effect in this revision.
        if (w.address != 0x202)
            return false;
        for (auto& v : voices) {
            auto& f = v.reg[3];
            if (f & keyOn) {
                v.pos = (v.reg[4] << 16) | v.reg[5];
                v.counter = 65535;
                v.value = v.previous = 0;
                v.level = {};
                f = (f | busy) & ~unsigned(keyOn | history);
            }
            if (f & keyOff) {
                f &= ~unsigned(busy | keyOff);
                v.counter = 65535;
            }
        }
        return true;
    }
    void fetch(Voice& v) {
        v.previous = v.value;
        auto& f = v.reg[3];
        if (f & noise) {
            random = (random >> 1) ^ ((random & 1) ? 0xfff6u : 0u);
            v.value = int16_t(random);
            return;
        }
        auto data = rom.at(v.pos & 0xffffff);
        v.value = (f & mulaw) ? namco_mulaw[data] : int8_t(data) * 256;
        unsigned offset = v.pos & 65535;
        if ((f & (loop | rev)) == (loop | rev)) {
            if ((f & backward) && offset == v.reg[7])
                f &= ~unsigned(backward);
            else if (!(f & backward) && offset == v.reg[6])
                f |= backward;
            v.pos = (f & backward) ? v.pos - 1 : v.pos + 1;
        } else if (offset == v.reg[6]) {
            if (f & loop) {
                v.pos = ((f & link) ? v.reg[5] << 16 : v.pos & 0xff0000) | v.reg[7];
                f |= history;
            } else {
                f = (f | keyOff) & ~unsigned(busy);
                v.value = 0;
            }
        } else
            v.pos = (f & rev) ? v.pos - 1 : v.pos + 1;
    }
    static constexpr unsigned peak_voices = 32;
    void sample(float* out, float (*peaks)[4] = nullptr) {
        int total[4]{};
        for (unsigned id = 0; id < peak_voices; ++id) {
            auto& v = voices[id];
            if (!(v.reg[3] & busy))
                continue;
            auto next = v.counter + v.reg[2];
            if (next & 65536)
                fetch(v);
            bool ramp = ((next ^ v.counter) & 0x18000) != 0;
            v.counter = next & 65535;
            int s = v.value;
            if (!(v.reg[3] & unfiltered))
                s = v.previous + int((int64_t(v.counter) * (s - v.previous)) >> 16);
            constexpr unsigned phase[]{phaseFront, phaseRight, phaseRear, phaseRight};
            for (unsigned i = 0; i < 4; ++i) {
                int target = int((v.reg[i / 2] >> (i % 2 ? 0 : 8)) & 255);
                if (ramp)
                    v.level[i] += (target > v.level[i]) - (target < v.level[i]);
                int value = ((v.reg[3] & phase[i] ? -s : s) * v.level[i]) >> 8;
                total[i] += value;
                if (peaks)
                    peaks[id][i] = std::max(peaks[id][i], std::abs(float(value)) / (8 * 32768));
            }
        }
        for (unsigned i = 0; i < 4; ++i)
            out[i] = float(int16_t(total[i] >> 3)) / 32768;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn c352_entry = Native<Namco>::entry;
} // namespace vgm
