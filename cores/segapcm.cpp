// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 src/devices/sound/segapcm.cpp and segapcm.h.
// Copyright Hiromitsu Shioya, Olivier Galibert. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <vector>

namespace vgm {
namespace {
struct SegaPcm {
    static constexpr uint32_t channels = 2, divider = 128;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_SEGA_PCM, 0, VGM_CAP_MMIO | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.segapcm",
                                                       "MAME Sega 315-5218",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return v <= UINT32_MAX; }
    struct Voice {
        uint32_t addr = 0xffff00, loop = 0xffff, end = 255, step = 255, left = 127, right = 127,
                 control = 255;
    };
    std::array<Voice, 16> voices;
    std::vector<uint8_t> rom;
    uint32_t shift = 12, mask = 0x70;
    bool configure(uint32_t, uint64_t flags) {
        if (flags) {
            shift = uint32_t(flags) & 15;
            mask = 0x70 | ((uint32_t(flags) >> 16) & 0xfc);
        }
        return true;
    }
    void reset() {
        voices.fill({});
        rom.clear();
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x200000)
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_MMIO || w.port || w.address > 0x7fff)
            return false;
        auto& v = voices[(w.address >> 3) & 15];
        auto data = w.value;
        switch (w.address & 0x87) {
        case 2:
            v.left = data & 127;
            break;
        case 3:
            v.right = data & 127;
            break;
        case 4:
            v.loop = (v.loop & 0xff00) | data;
            break;
        case 5:
            v.loop = (v.loop & 255) | (data << 8);
            break;
        case 6:
            v.end = data;
            break;
        case 7:
            v.step = data;
            break;
        case 0x84:
            v.addr = (v.addr & 0xff00ff) | (data << 8);
            break;
        case 0x85:
            v.addr = (v.addr & 0xffff) | (data << 16);
            break;
        case 0x86:
            v.control = data;
            break;
        default:
            break; // scratch RAM has no audio read path
        }
        return true;
    }
    static constexpr unsigned peak_voices = 16;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int left = 0, right = 0;
        for (unsigned id = 0; id < peak_voices; ++id) {
            auto& v = voices[id];
            if (v.control & 1) {
                v.addr &= 0xffff00;
                continue;
            }
            if ((v.addr >> 16) == v.end) {
                if (v.control & 2) {
                    v.control |= 1;
                    continue;
                }
                v.addr = v.loop << 8;
            }
            auto bank = (v.control & mask) << shift;
            int value = int(rom.at((bank + (v.addr >> 8)) & 0x1fffff)) - 128;
            const int dl = value * int(v.left);
            const int dr = value * int(v.right);
            left += dl;
            right += dr;
            if (peaks) {
                peaks[id][0] = std::max(peaks[id][0], std::abs(float(dl)) / 32768);
                peaks[id][1] = std::max(peaks[id][1], std::abs(float(dr)) / 32768);
            }
            v.addr = (v.addr + v.step) & 0xffffff;
        }
        out[0] = float(left) / 32768.f;
        out[1] = float(right) / 32768.f;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn segapcm_entry = Native<SegaPcm>::entry;
} // namespace vgm
