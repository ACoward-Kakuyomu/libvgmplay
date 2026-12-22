// SPDX-License-Identifier: BSD-3-Clause
// MAME 0.289 c140.cpp / c140.h; compressed C140 only from 0.219.
// Copyright R. Belmont. See THIRD_PARTY_NOTICES.md.
#include "namco_mulaw.hpp"
#include "native.hpp"
#include <vector>
namespace vgm {
namespace {
struct C140 {
    static constexpr unsigned channels = 2;
    static constexpr auto caps =
        VGM_CAP_REG8 | VGM_CAP_BANK | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_C140, 0, caps};
    static constexpr vgm_chip_support_v1 variants[]{
        support, {VGM_CHIP_C140, 1, caps}, {VGM_CHIP_C140, 2, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       3,
                                                       "mame.c140",
                                                       "MAME C140 / ASIC219",
                                                       "1.0.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       variants};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        unsigned position{}, end{}, loop{}, bank{}, phase{}, mode{};
        int previous{}, value{};
        bool active{};
    };
    std::array<Voice, 24> voices{};
    std::array<uint8_t, 512> regs{};
    std::vector<uint8_t> rom;
    unsigned board{}, divider{}, noise{};
    bool asic{};
    bool configure(uint32_t variant, uint64_t) {
        board = variant;
        asic = variant == VGM_VARIANT_ASIC219;
        return true;
    }
    void set_clock(uint32_t hz) {
        if (hz == 8000000)
            divider = asic ? 187u : 374u;
        else if ((!asic && hz == 12288000) || (asic && hz == 25401600))
            divider = 576;
        else
            divider = 1;
    }
    void reset() {
        voices = {};
        regs = {};
        rom.clear();
        noise = 0x1234;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x2000000)
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address >= 512)
            return false;
        unsigned a = w.address;
        if (asic && a >= 0x1f8 && (a & 1))
            a -= 8;
        regs[a] = uint8_t(w.value);
        if ((a & 15) != 5 || a >= (asic ? 256u : 384u))
            return true;
        auto& v = voices[a / 16];
        bool key = (w.value & 128) || (!asic && (w.value & 64) && v.active);
        v = {};
        if (key) {
            auto addr = [&](unsigned n) { return (regs[n] * 256u + regs[n + 1]) * (asic ? 2u : 1u); };
            v.active = true;
            v.mode = w.value;
            v.bank = regs[a - 1] * 65536u;
            v.position = addr(a + 1);
            v.end = addr(a + 3);
            v.loop = addr(a + 5);
        }
        return true;
    }
    int fetch(const Voice& v, unsigned index) {
        unsigned addr = v.bank + v.position;
        if (asic) {
            if (v.mode & 4) {
                noise = (noise >> 1) ^ ((noise & 1) ? 0xfff6u : 0u);
                return int16_t(noise);
            }
            constexpr unsigned groups[]{0x1f7, 0x1f1, 0x1f3, 0x1f5};
            addr += (regs[groups[index / 4]] & 3u) * 0x20000;
            // The big-endian device sees little-endian VGM word pairs.
            auto code = rom.at(addr ^ 1u);
            return (v.mode & 1) ? namco_mulaw[code] >> 5 : int8_t(code) * 8;
        }
        unsigned high = board == VGM_VARIANT_C140_SYSTEM21 ? (addr & 0x300000) >> 1 : (addr & 0x200000) >> 2;
        auto code = rom.at(high | (addr & 0x7ffff));
        if (!(v.mode & 8))
            return int8_t(code) * 16;
        // MAME 0.219 segment base = sum of preceding segment widths. Scale 13 to 12 bits.
        int scale = 1 << (code & 7), base = 16 * (scale - 1), mantissa = int8_t(code) >> 3;
        return (mantissa * scale + (mantissa < 0 ? -base : base)) >> 1;
    }
    void sample(float* out) {
        int left = 0, right = 0;
        for (unsigned i = 0; i < (asic ? 16u : 24u); ++i) {
            auto& v = voices[i];
            unsigned a = i * 16;
            unsigned freq = regs[a + 2] * 256u + regs[a + 3];
            if (!v.active || !freq)
                continue;
            bool random = asic && (v.mode & 4);
            v.phase += freq * 2;
            unsigned count = v.phase >> 16;
            v.phase &= 65535;
            v.position += count;
            if (v.position >= v.end) {
                if ((v.mode & 16) || random)
                    v.position = v.loop;
                else {
                    v.active = false;
                    continue;
                }
            }
            if (count) {
                v.previous = v.value;
                v.value = fetch(v, i);
                if (asic && (v.mode & 64))
                    v.value = -v.value;
            }
            int dt = v.previous + int((int64_t(v.value - v.previous) * v.phase) >> 16);
            unsigned shift = random ? 13u : asic ? 8u : 9u;
            left += ((asic && (v.mode & 8) ? -dt : dt) * (regs[a + 1] * 32 / 24)) >> shift;
            right += (dt * (regs[a] * 32 / 24)) >> shift;
        }
        out[0] = float(std::clamp(left, -4096, 4095)) / 4096;
        out[1] = float(std::clamp(right, -4096, 4095)) / 4096;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn c140_entry = Native<C140>::entry;
} // namespace vgm
