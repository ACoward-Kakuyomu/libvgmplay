// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 x1_010.cpp / x1_010.h.
// Copyright Luca Elia. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Seta {
    static constexpr unsigned channels = 2, divider = 512;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_X1_010, 0, VGM_CAP_MMIO | VGM_CAP_ROM | VGM_CAP_TIMING_SAMPLE | VGM_CAP_STEREO};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.x1_010",
                                                       "MAME X1-010",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    std::array<uint8_t, 8192> ram{};
    std::array<uint32_t, 16> pos{}, envelope{};
    std::vector<uint8_t> rom;
    void reset() {
        ram = {};
        pos = {};
        envelope = {};
        rom.clear();
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x100000)
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        auto a = w.address;
        if (w.kind != VGM_WRITE_MMIO || w.port || a >= ram.size())
            return false;
        if (a < 128 && !(a & 7) && !(ram[a] & 1) && (w.value & 1))
            pos[a / 8] = envelope[a / 8] = 0;
        ram[a] = uint8_t(w.value);
        return true;
    }
    static constexpr unsigned peak_voices = 16;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int mix[2]{};
        for (unsigned i = 0; i < 16; ++i) {
            unsigned b = i * 8;
            auto& control = ram[b];
            if (!(control & 1))
                continue;
            unsigned half = control >> 7, volume = ram[b + 1], freq = ram[b + 2], start = ram[b + 4],
                     end = ram[b + 5];
            int value;
            if (control & 2) {
                auto index = envelope[i] >> 10;
                // Envelope slot zero is register space. Never alias either RAM region.
                if (volume >= 32 || !end || end >= 32 || ((control & 4) && index >= 128)) {
                    control &= 254;
                    continue;
                }
                value = int8_t(ram.at(4096 + 128 * volume + ((pos[i] >> 10) & 127)));
                volume = ram.at(128 * end + (index & 127));
                pos[i] += (freq + 256u * ram[b + 3]) >> half;
                envelope[i] += start;
            } else {
                auto address = (start << 12) + (pos[i] >> 4);
                if (address >= ((256 - end) << 12)) {
                    control &= 254;
                    continue;
                }
                value = int8_t(rom.at(address));
                unsigned step = freq >> half;
                pos[i] += step ? step : 4;
            }
            constexpr int gain = 2 * 32 * 256 / 30;
            const int dl = value * int(volume >> 4) * gain;
            const int dr = value * int(volume & 15) * gain;
            mix[0] += dl;
            mix[1] += dr;
            if (peaks) {
                peaks[i][0] = std::max(peaks[i][0], std::abs(float(dl)) / 8388608);
                peaks[i][1] = std::max(peaks[i][1], std::abs(float(dr)) / 8388608);
            }
        }
        for (unsigned i = 0; i < 2; ++i)
            out[i] = float(mix[i]) / (32768 * 256);
    }
};
} // namespace
extern const vgm_get_plugin_api_fn x1_010_entry = Native<Seta>::entry;
} // namespace vgm
