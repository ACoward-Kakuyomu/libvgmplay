// SPDX-License-Identifier: BSD-3-Clause
// PinMAME BSMT2000 PCM by Aaron Giles, Steve Ellenoff, Martin Adrian and Carsten Waechter.
// Copyright (C) 1999-2026 PinMAME development team and contributors.
// Adapted for VGM sparse ROMs and fixed-rate stereo. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <stdexcept>
#include <vector>

namespace vgm {
namespace {
struct Bsmt2000 {
    static constexpr unsigned channels = 2, divider = 128, width_bits = 16;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_BSMT2000, 0, VGM_CAP_REG16 | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "pinmame.bsmt2000",
                                                       "PinMAME BSMT2000 PCM",
                                                       "1.2.0",
                                                       "17c0a07b4031d645e5454423595dcbdfb5ee7da1",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    enum Register { position, rate, end, start, bank, right, left };
    struct Layout {
        unsigned period, count;
        std::array<unsigned, 7> base;
    };
    static constexpr Layout layouts[]{
        {998, 12, {0, 0x18, 0x24, 0x30, 0x3c, 0x48, 0xff}},
        {1002, 11, {0, 0x16, 0x21, 0x2c, 0x37, 0x42, 0x4d}},
        {}, {}, {},
        {1016, 12, {0, 0x18, 0x24, 0x30, 0x3c, 0x54, 0x60}},
        {772, 8, {0, 0x10, 0x18, 0x20, 0x28, 0x38, 0x40}},
        {832, 9, {0, 0x12, 0x1b, 0x24, 0x2d, 0x3f, 0x48}},
    };
    struct Voice {
        std::array<uint16_t, 7> reg{};
        unsigned fraction{};
    };
    std::array<Voice, 12> voices{};
    unsigned mode{}, remaining{}, elapsed{};
    int depth{};
    bool right_written{};
    float l{}, r{};
    std::array<std::array<float, 2>, 12> held{};
    // Allocate only pages reached by a transfer. -1 distinguishes holes from valid silence.
    static constexpr unsigned page = 4096;
    std::vector<std::vector<int16_t>> rom;

    void select(unsigned value) {
        mode = value;
        voices = {};
        depth = 0;
        remaining = layouts[mode].period;
        l = r = 0;
        held = {};
    }
    void reset() {
        rom.clear();
        right_written = false;
        elapsed = 0;
        select(1);
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > (1ull << 32))
            return false;
        rom.resize(size_t((m.image_size + page - 1) / page));
        const auto tail = size_t(m.image_size % page);
        if (tail && rom.back().size() > tail)
            rom.back().resize(tail);
        for (size_t done = 0; done < m.byte_count;) {
            const auto address = size_t(m.address) + done;
            auto& bytes = rom[address / page];
            const auto offset = address % page;
            const auto count = std::min(size_t(m.byte_count) - done, page - offset);
            if (bytes.size() < offset + count)
                bytes.resize(offset + count, -1);
            std::copy_n(m.bytes + done, count, bytes.data() + offset);
            done += count;
        }
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address >= 128)
            return false;
        if (w.address == 0x7f) {
            if (w.value >= std::size(layouts) || !layouts[w.value].count)
                return false;
            select(w.value);
            return true;
        }
        if (w.address == 0x77 && mode <= 1) {
            depth = int16_t(w.value);
            return true;
        }
        if (w.address >= 0x6d)
            return false; // Compressed voice excluded.
        const auto& map = layouts[mode];
        unsigned field = left;
        while (w.address < map.base[field])
            --field;
        unsigned index = w.address - map.base[field];
        if (index >= map.count)
            return true; // Unconnected slots between register groups.
        voices[index].reg[field] = uint16_t(w.value);
        if (field == right)
            right_written = true;
        return true;
    }
    int read(uint16_t number, uint16_t pos) const {
        const unsigned address = (unsigned(number) << 16) | pos;
        const auto& bytes = rom.at(address / page);
        int value = bytes.at(address % page);
        if (value < 0)
            throw std::out_of_range("missing BSMT2000 ROM byte");
        return int8_t(value) * 256;
    }
    void update() {
        int64_t mix_l = 0, mix_r = 0;
        int modulator = 0;
        held = {};
        for (unsigned i = 0; i < layouts[mode].count; ++i) {
            // The modulator is read before voice 0, even if it is inaudible.
            const unsigned n = depth && i < 2 ? 1 - i : i;
            auto& v = voices[n];
            auto& reg = v.reg;
            const int lv = mode ? reg[left] : reg[right];
            const int rv = right_written ? reg[right] : lv;
            auto& pos = reg[position];
            if (lv || rv || (n == 1 && depth && voices[0].reg[rate])) {
                const int pcm = read(reg[bank], pos);
                mix_l += int64_t(pcm) * lv;
                mix_r += int64_t(pcm) * rv;
                held[n] = {float(pcm * lv) / 2147483648.f, float(pcm * rv) / 2147483648.f};
                if (n == 1)
                    modulator = pcm;
            }
            // Signed 16-bit distance; the first overrun sample is played before wrapping.
            const int distance = int16_t(pos - reg[end]);
            if (distance > 0 || (distance == 0 && v.fraction))
                pos = uint16_t(pos + reg[start] - reg[end]);
            const int bend = n == 0 ? (((modulator * depth) >> 16) * int16_t(reg[rate])) >> 16 : 0;
            const int step = int(v.fraction) + reg[rate] + bend * 32;
            pos = uint16_t(pos + (step >> 11));
            v.fraction = unsigned(step) & 0x7ff;
        }
        l = float(std::clamp<int64_t>(mix_l >> 16, -32768, 32767)) / 32768;
        r = float(std::clamp<int64_t>(mix_r >> 16, -32768, 32767)) / 32768;
    }
    void integrate(unsigned until) {
        const unsigned clocks = until - elapsed;
        elapsed = until;
        // The shortest mode period (772 clocks) exceeds one output interval (128).
        if (clocks >= remaining) {
            update();
            remaining += layouts[mode].period;
        }
        remaining -= clocks;
    }
    static constexpr unsigned peak_voices = 12;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        integrate(divider);
        elapsed = 0;
        out[0] = l;
        out[1] = r;
        if (peaks)
            for (unsigned i = 0; i < layouts[mode].count; ++i)
                for (unsigned b = 0; b < channels; ++b)
                    peaks[i][b] = std::max(peaks[i][b], std::abs(held[i][b]));
    }
};
} // namespace
extern const vgm_get_plugin_api_fn bsmt2000_entry = Native<Bsmt2000>::entry;
} // namespace vgm
