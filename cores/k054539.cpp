// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 k054539.cpp / k054539.h.
// Copyright Olivier Galibert. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Konami {
    static constexpr unsigned channels = 2, divider = 384;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_K054539, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.k054539",
                                                       "MAME K054539",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    struct Voice {
        unsigned position{};
        int fraction{}, value{};
        std::array<uint8_t, 3> latch{};
    };
    std::array<Voice, 8> voices{};
    std::array<uint8_t, 0x230> regs{};
    std::array<uint8_t, 0x8000> ram{};
    std::vector<uint8_t> rom;
    std::array<double, 256> volume{};
    std::array<double, 15> pan{};
    unsigned options{}, head{}, pointer{};
    static bool flags(uint64_t value) { return value <= 7; }
    bool configure(uint32_t, uint64_t value) {
        options = unsigned(value);
        for (unsigned i = 0; i < volume.size(); ++i)
            volume[i] = std::pow(10., -36. * i / 64 / 20) / 4;
        for (unsigned i = 0; i < pan.size(); ++i)
            pan[i] = std::sqrt(double(i)) / std::sqrt(14.);
        return true;
    }
    void reset() {
        voices = {};
        regs = {};
        ram = {};
        rom.clear();
        head = pointer = 0;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x1000000)
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool updates() const { return !(regs[0x22f] & 128); }
    bool write(const vgm_write_v1& w) {
        auto a = w.address;
        auto v = uint8_t(w.value);
        if (w.kind != VGM_WRITE_REG || w.port || a >= regs.size())
            return false;
        bool latch = (options & 4) && (regs[0x22f] & 1);
        if (latch && a < 256 && (a & 31) >= 12 && (a & 31) <= 14) {
            voices[a / 32].latch[(a & 31) - 12] = v;
            return true;
        }
        if (a >= 0x200 && a < 0x210 && !(a & 1) && (v & 12) == 12)
            return false;
        switch (a) {
        case 0x214:
            if (latch)
                for (unsigned i = 0; i < 8; ++i)
                    if (v & (1u << i))
                        std::copy_n(voices[i].latch.begin(), 3, regs.begin() + 32 * i + 12);
            if (updates())
                regs[0x22c] |= v;
            break;
        case 0x215:
            if (updates())
                regs[0x22c] &= uint8_t(~v);
            break;
        case 0x22d:
            if (regs[0x22e] == 0x80)
                ram[(pointer & 0x3fff) | ((pointer & 0x10000) >> 2)] = v;
            pointer = (pointer + 1) & 0x1ffff;
            break;
        case 0x22e:
            pointer = 0;
            break;
        }
        regs[a] = v;
        return true;
    }
    unsigned field(unsigned a) const { return regs[a] | (regs[a + 1] << 8) | (regs[a + 2] << 16); }
    int wet(unsigned pos) const { return int16_t(ram[2 * pos] | (ram[2 * pos + 1] << 8)); }
    void advance(unsigned ch) {
        auto& s = voices[ch];
        unsigned base = 32 * ch;
        auto mode = regs[0x200 + ch * 2];
        bool reverse = mode & 32, dpcm = (mode & 12) == 8, wide = (mode & 12) == 4;
        unsigned pos = field(base + 12);
        if (pos != s.position)
            s.fraction = s.value = 0;
        if (dpcm) {
            pos = 2 * pos + unsigned(s.fraction >> 15);
            s.fraction = (s.fraction * 2) & 65535;
        }
        int pitch = int(field(base));
        s.fraction += reverse ? -pitch : pitch;
        auto read = [&]() -> int {
            if (dpcm)
                return rom.at(pos >> 1);
            if (wide)
                return int16_t(rom.at(pos) | (rom.at((pos + 1) & 0xffffff) << 8));
            return int8_t(rom.at(pos)) * 256;
        };
        while (s.fraction < 0 || s.fraction >= 65536) {
            s.fraction += reverse ? 65536 : -65536;
            unsigned step = wide ? 2 : 1;
            pos = (reverse ? pos - step : pos + step) & (dpcm ? 0x1ffffff : 0xffffff);
            int end = dpcm ? 0x88 : -32768;
            int data = read();
            if (data == end && (regs[0x201 + 2 * ch] & 1)) {
                pos = field(base + 8) * (dpcm ? 2u : 1u);
                data = read();
            }
            if (data == end) {
                if (updates())
                    regs[0x22c] &= uint8_t(~(1u << ch));
                s.value = 0;
                s.fraction &= 65535;
                break;
            }
            if (dpcm) {
                static constexpr int diff[]{0, 1, 2, 4, 8, 16, 32, 64, 0, -64, -32, -16, -8, -4, -2, -1};
                s.value = std::clamp(s.value + 256 * diff[(pos & 1) ? data >> 4 : data & 15], -32768, 32767);
            } else
                s.value = data;
        }
        if (dpcm) {
            s.fraction = (s.fraction >> 1) | int((pos & 1) << 15);
            pos >>= 1;
        }
        s.position = pos;
        if (updates())
            for (unsigned i = 0; i < 3; ++i)
                regs[base + 12 + i] = uint8_t(pos >> (8 * i));
    }
    static constexpr unsigned peak_voices = 8, peak_path = VGM_PEAK_DRY_ONLY;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        out[0] = out[1] = 0;
        if (!(regs[0x22f] & 1))
            return;
        double left = (options & 2) ? 0 : wet(head), right = left;
        ram[2 * head] = ram[2 * head + 1] = 0;
        for (unsigned ch = 0; ch < 8; ++ch) {
            if (!(regs[0x22c] & (1u << ch)))
                continue;
            advance(ch);
            unsigned b = ch * 32;
            int v = regs[b + 3], p = regs[b + 5];
            p = p >= 0x81 && p <= 0x8f ? p - 0x81 : p >= 0x11 && p <= 0x1f ? p - 0x11 : 7;
            int pcm = voices[ch].value;
            const double l = pcm * volume[v] * pan[p], r = pcm * volume[v] * pan[14 - p];
            left += l;
            right += r;
            if (peaks) {
                auto& a = peaks[ch][options & 1];
                auto& b_peak = peaks[ch][1 - (options & 1)];
                a = std::max(a, float(std::abs(l) / 32768));
                b_peak = std::max(b_peak, float(std::abs(r) / 32768));
            }
            // Preserve the two additions of the reverb cursor in MAME 0.289.
            unsigned delay = (regs[b + 6] | (regs[b + 7] << 8)) >> 3;
            unsigned dest = (2 * head + delay) & 8191;
            auto sum = uint16_t(wet(dest) + int(pcm * volume[std::min(255, v + regs[b + 4])] / 2));
            ram[2 * dest] = uint8_t(sum);
            ram[2 * dest + 1] = uint8_t(sum >> 8);
        }
        head = (head + 1) & 8191;
        out[options & 1] = float(int(left)) / 32768;
        out[1 - (options & 1)] = float(int(right)) / 32768;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn k054539_entry = Native<Konami>::entry;
} // namespace vgm
