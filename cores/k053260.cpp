// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 k053260.cpp / k053260.h.
// Copyright Ernesto Corvi, Alex W. Jackson. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Kdsc {
    static constexpr unsigned channels = 2, divider = 64;
    static constexpr uint64_t rom_size = 1u << 21;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_K053260, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_TIMING_SAMPLE | VGM_CAP_STEREO};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.k053260",
                                                       "MAME K053260",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        unsigned pos{}, counter{};
        int8_t output{};
    };
    std::array<Voice, 4> voices{};
    std::array<uint8_t, 48> reg{};
    std::vector<uint8_t> rom;
    void reset() {
        voices = {};
        reg = {};
        rom.clear();
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id)
            return false;
        // Sparse images can declare more than the 21-bit bus can address.
        // Only playback reads wrap. Never truncate or wrap a ROM transfer.
        if (m.byte_count && (m.address >= rom_size || m.byte_count > rom_size - m.address))
            return false;
        rom.resize(size_t(std::min(m.image_size, rom_size)));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        auto a = w.address & 63;
        if (a >= reg.size())
            return false;
        if (a == 0x28) {
            for (unsigned i = 0; i < 4; ++i) {
                unsigned bit = 1u << i;
                if (!(w.value & bit)) {
                    reg[0x29] &= uint8_t(~bit);
                    voices[i] = {};
                } else if (!(reg[a] & bit)) {
                    voices[i] = {unsigned((reg[0x2a] >> (4 + i)) & 1), 4096 - divider, 0};
                    reg[0x29] |= uint8_t(bit);
                }
            }
        }
        // Some logs clear the entire register file, including the read-only status.
        if (a != 0x29)
            reg[a] = uint8_t(w.value);
        return true;
    }
    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        static constexpr int pan[8][2] = {{0, 0},         {65536, 0},     {59870, 26656}, {53684, 37950},
                                          {46341, 46341}, {37950, 53684}, {26656, 59870}, {0, 65536}};
        int mix[2]{};
        for (unsigned i = 0; i < 4 && (reg[0x2f] & 2); ++i) {
            unsigned bit = 1u << i;
            if (!(reg[0x29] & bit))
                continue;
            auto& s = voices[i];
            auto b = 8 + 8 * i;
            bool adpcm = reg[0x2a] & (16u << i);
            unsigned length = reg[b + 2] + 256u * reg[b + 3];
            unsigned pitch = reg[b] + 256u * (reg[b + 1] & 15);
            unsigned start = reg[b + 4] + 256u * reg[b + 5] + 65536u * (reg[b + 6] & 31);
            s.counter += divider;
            while (s.counter >= 4096) {
                s.counter = s.counter - 4096 + pitch;
                // First fetch is one byte beyond start. Loops include the base byte.
                unsigned offset = ++s.pos >> unsigned(adpcm);
                if (offset > length) {
                    if (!(reg[0x2a] & bit)) {
                        reg[0x29] &= uint8_t(~bit);
                        break;
                    }
                    s.pos = offset = 0;
                    s.output = 0;
                }
                auto data = rom.at(((reg[0x28] & (16u << i)) ? start - offset : start + offset) & (rom_size - 1));
                if (adpcm) {
                    static constexpr int delta[]{0,    1,   2,   4,   8,  16, 32, 64,
                                                 -128, -64, -32, -16, -8, -4, -2, -1};
                    s.output = int8_t(s.output + delta[(s.pos & 1) ? data >> 4 : data & 15]);
                } else
                    s.output = int8_t(data);
            }
            if (!(reg[0x29] & bit))
                continue;
            unsigned p = (reg[0x2c + i / 2] >> (3 * (i & 1))) & 7;
            for (unsigned side = 0; side < 2; ++side) {
                int value = (s.output * (reg[b + 7] & 127) * pan[p][side]) >> 15;
                mix[side] += value;
                if (peaks)
                    peaks[i][side] = std::max(peaks[i][side], std::abs(float(value)) / 32768);
            }
        }
        for (unsigned side = 0; side < 2; ++side)
            out[side] = float(std::clamp(mix[side], -32768, 32767)) / 32768;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn k053260_entry = Native<Kdsc>::entry;
} // namespace vgm
