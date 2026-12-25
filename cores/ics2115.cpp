// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 ics2115.cpp and ics2115.h.
// Copyright Alex Marshall, nimitz, austere. Original driver by O. Galibert and ElSemi.
// Sparse ROM, fixed output rate and unified envelope boundaries.
#include "native.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace vgm {
namespace {
struct Ics2115 {
    static constexpr unsigned channels = 2, divider = 64;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_ICS2115, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.ics2115",
                                                       "MAME ICS2115",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    static constexpr unsigned stop = 2, loop = 8, bidirectional = 16, reverse = 64;
    struct Voice {
        unsigned config = stop, env = 1, pan = 127, mode{}, increment{}, bank{};
        uint32_t pos{}, start{}, end{}, fc{}, level{}, latch{}, low{}, high{};
        int32_t left{};
        bool on{};

        void advance() {
            const auto step = fc << 2;
            const bool backwards = config & reverse;
            pos = backwards ? pos - step : pos + step;
            left = int32_t(backwards ? pos - start : end - pos);
            if (left > 0)
                return;
            if (!(config & loop)) {
                on = false;
                config |= stop;
                pos = backwards ? start : end;
                return;
            }
            if (config & bidirectional)
                config ^= reverse;
            if (config & reverse) {
                pos = end + uint32_t(left);
                left = int32_t(pos - start);
            } else {
                pos = start - uint32_t(left);
                left = int32_t(end - pos);
            }
        }
        void envelope() {
            if (env & (1 | stop))
                return;
            static const auto fraction = [] {
                std::array<uint32_t, 32> table{};
                for (unsigned i = 0; i < table.size(); ++i)
                    table[i] = uint32_t(std::round(1024 * std::exp2(double(i) / 32)));
                return table;
            }();
            const unsigned e = increment + ((mode & 1) << 8);
            const auto add = mode == 2 ? increment << 10 : (fraction[e & 31] << (e >> 5)) >> 10;
            const bool down = env & reverse;
            level = down ? level - add : level + add;
            if (int32_t(down ? level - low : high - level) > 0)
                return;
            // Apply the same boundary logic to all sample formats, including 8-bit PCM.
            if (!(env & loop)) {
                env |= 1;
                return;
            }
            const auto excess = down ? low - level + increment : level - high + increment;
            if (down != bool(env & bidirectional))
                level = high - excess;
            else
                level = low + excess;
        }
    };
    std::array<Voice, 32> voices{};
    unsigned count{}, selected{}, reg{}, remaining{};
    std::vector<int16_t> rom;
    std::array<int, 2> held{}, first{};
    std::array<std::array<int, 2>, 32> direct{}, half_direct{};
    bool half{};

    void reset() {
        voices = {};
        selected = reg = 0;
        count = remaining = 32;
        rom.clear();
        held = first = {};
        direct = half_direct = {};
        half = false;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x1000000)
            return false;
        rom.resize(size_t(m.image_size), -1);
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address < 1 || w.address > 3)
            return false;
        const auto x = w.value;
        if (w.address == 1) {
            reg = x;
            return true;
        }
        auto& v = voices[selected];
        const bool upper = w.address == 3;
        auto byte = [=](uint32_t& field, unsigned shift, unsigned mask = 255) {
            field = (field & ~(255u << shift)) | ((x & mask) << shift);
        };
        switch (reg) {
        case 0: if (upper) v.config = x & 127; break;
        case 1: byte(v.fc, upper ? 8 : 0, upper ? 255 : 254); break;
        case 2: byte(v.start, upper ? 24 : 16); break;
        case 3: if (upper) byte(v.start, 8); break;
        case 4: byte(v.end, upper ? 24 : 16); break;
        case 5: if (upper) byte(v.end, 8); break;
        case 6: if (upper) v.increment = x; break;
        case 7: if (!upper) v.low = x << 18; break;
        case 8: if (!upper) v.high = x << 18; break;
        case 9:
            byte(v.latch, upper ? 8 : 0);
            v.level = v.latch << 10;
            break;
        case 10: byte(v.pos, upper ? 24 : 16); break;
        case 11: byte(v.pos, upper ? 8 : 0, upper ? 255 : 248); break;
        case 12: if (upper) v.pan = x; break;
        case 13: if (upper) v.env = x & 127; break;
        case 14: if (upper) count = (x & 31) + 1; break;
        case 16:
            if (upper) {
                v.on = x == 0;
                if (x == 15) {
                    v.config |= stop;
                    v.env |= stop;
                }
            }
            break;
        case 17: if (upper) v.bank = (x & 15) << 20; break;
        case 18: if (upper) v.mode = x & 3; break;
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x4a:
            break; // Timer and IRQ writes have no audio side effects.
        case 0x4f: if (!upper) selected = x % count; break;
        default: return false;
        }
        return true;
    }
    int waveform(const Voice& v) const {
        auto read = [&](unsigned address) {
            const auto i = v.bank | (address & 0xfffff);
            if (i >= rom.size() || rom[i] < 0)
                throw std::out_of_range("ICS2115 ROM");
            return unsigned(rom[i]);
        };
        auto decode = [&](unsigned address) {
            const auto x = read(address);
            if (v.config & 1) {
                const unsigned e = (~x >> 4) & 7;
                const int value = int(((132 + ((~x & 15) << 3)) << e) - 132);
                return (x & 128) ? -value : value;
            }
            if (v.config & 4)
                return int(int8_t(x)) * 256;
            return int(int16_t(x | (read(address + 1) << 8)));
        };
        const auto address = v.pos >> 12;
        const int a = decode(address);
        const int fraction = int((v.pos >> 3) & 511);
        if (!fraction)
            return a;
        auto next = address + 1;
        if (!(v.config & 5)) {
            const bool wrap = (v.config & (loop | bidirectional)) == loop && v.left < int32_t(v.fc << 2);
            next = wrap ? v.start >> 12 : address + 2;
        }
        return a + (((decode(next) - a) * fraction) >> 9);
    }
    static int gain(unsigned index, unsigned pan) {
        const unsigned loss = pan ? 17u - unsigned(std::bit_width(pan)) : 4095u;
        if (index <= loss)
            return 0;
        index -= loss;
        const unsigned e = index >> 8, m = index & 255;
        return e ? int((((256 + m) << (e - 1)) + 255) >> 8) : int(m >> 7);
    }
    void slot() {
        if (--remaining)
            return;
        remaining = count;
        held = {};
        direct = {};
        for (unsigned i = 0; i < count; ++i) {
            auto& v = voices[i];
            if (!v.on || (v.config & stop))
                continue;
            const auto index = (v.level >> 14) & 4095;
            const int l = gain(index, 255 - v.pan), r = gain(index, v.pan);
            if (l || r) {
                const auto data = waveform(v);
                direct[i] = {(data * l) >> 15, (data * r) >> 15};
                held[0] += direct[i][0];
                held[1] += direct[i][1];
            }
            v.advance();
            v.envelope();
        }
    }
    void integrate(unsigned until) {
        if (!half && until >= 32) {
            slot();
            first = held;
            half = true;
        }
    }
    static constexpr unsigned peak_voices = 32;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        integrate(divider);
        // Only the second slot can overwrite the first half of this sample.
        const bool split = remaining == 1;
        if (peaks && split)
            half_direct = direct;
        slot();
        half = false;
        for (unsigned i = 0; i < channels; ++i)
            out[i] = float(first[i] + held[i]) / 65536;
        if (peaks) {
            const auto& prior = split ? half_direct : direct;
            for (unsigned i = 0; i < peak_voices; ++i)
                for (unsigned b = 0; b < channels; ++b) {
                    const float value = float(prior[i][b] + direct[i][b]) / 65536;
                    peaks[i][b] = std::max(peaks[i][b], std::abs(value));
                }
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn ics2115_entry = Native<Ics2115>::entry;
} // namespace vgm
