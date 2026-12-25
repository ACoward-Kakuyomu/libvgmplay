// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 k007232.cpp / k007232.h.
// Copyright Nicola Salmoria, Hiromitsu Shioya. See THIRD_PARTY_NOTICES.md.
// VGM port mapping, independent stops and bank boundaries.
#include "native.hpp"
#include <array>
#include <stdexcept>
#include <vector>
namespace vgm {
namespace {
struct K007232 {
    static constexpr unsigned channels = 2, divider = 128;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_K007232, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_BANK | VGM_CAP_TIMING_SAMPLE | VGM_CAP_STEREO};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.k007232",
                                                       "MAME K007232",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        unsigned position{}, start{}, pitch{}, bank{};
        int counter{};
        bool active{}, bank_changed{};
    };
    std::array<Voice, 2> voices{};
    std::array<int, 4> volume{255, 0, 0, 255};
    unsigned loop{};
    std::vector<int16_t> rom;
    void reset() { *this = K007232{}; }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > (1u << 25))
            return false;
        rom.resize(size_t(m.image_size), -1);
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        auto a = w.address;
        if (a == 0x1f) {
            if (w.value != 5 && w.value != 11)
                return true;
            a = w.value;
        }
        if (a < 12) {
            auto& v = voices[a / 6];
            switch (a % 6) {
            case 0: v.pitch = (v.pitch & 0xf00) | w.value; break;
            case 1:
                if (w.value & 0x30)
                    return false;
                v.pitch = (v.pitch & 255) | ((w.value & 15) << 8);
                break;
            case 2: v.start = (v.start & 0x1ff00) | w.value; break;
            case 3: v.start = (v.start & 0x100ff) | (w.value << 8); break;
            case 4: v.start = (v.start & 0xffff) | ((w.value & 1) << 16); break;
            case 5:
                v.position = v.start;
                v.counter = 4096;
                v.active = true;
                v.bank_changed = false;
                break;
            }
        } else if (a == 13)
            loop = w.value;
        else if (a >= 0x10 && a <= 0x13)
            volume[a - 0x10] = int(w.value);
        else if (a == 0x14 || a == 0x15) {
            auto& v = voices[a - 0x14];
            const auto bank = w.value << 17;
            if (v.active && bank != v.bank)
                v.bank_changed = true;
            v.bank = bank;
        } else
            return a == 12; // External port. The log supplies explicit volume writes.
        return true;
    }
    int read(const Voice& v) const {
        int data = rom.at(v.bank + v.position);
        if (data < 0)
            throw std::out_of_range("missing K007232 ROM byte");
        return data;
    }
    static constexpr unsigned peak_voices = 2;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int left = 0, right = 0;
        for (unsigned i = 0; i < 2; ++i) {
            auto& v = voices[i];
            if (!v.active)
                continue;
            // Only the old voice's first fetch in a new bank may hit a sparse hole.
            if (v.bank_changed) {
                v.bank_changed = false;
                if (rom.at(v.bank + v.position) < 0) {
                    v.active = false;
                    continue;
                }
            }
            const int pitch = int(v.pitch);
            while (v.counter <= pitch) {
                if ((read(v) & 128) || v.position == 0x1ffff) {
                    if (!(loop & (1u << i))) {
                        v.active = false;
                        break;
                    }
                    v.position = v.start;
                } else
                    ++v.position;
                v.counter += 4096 - pitch;
            }
            if (!v.active)
                continue;
            v.counter -= 32;
            int value = (read(v) & 127) - 64;
            const int dl = value * volume[2 * i];
            const int dr = value * volume[2 * i + 1];
            left += dl;
            right += dr;
            if (peaks) {
                peaks[i][0] = std::max(peaks[i][0], std::abs(float(dl)) / 16384);
                peaks[i][1] = std::max(peaks[i][1], std::abs(float(dr)) / 16384);
            }
        }
        out[0] = float(left) / 16384;
        out[1] = float(right) / 16384;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn k007232_entry = Native<K007232>::entry;
} // namespace vgm
