// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 upd7759.cpp / upd7759.h.
// Copyright Juergen Buchmueller, Mike Balfour, Howie Cohen, Olivier Galibert,
// Aaron Giles. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <deque>
#include <vector>
#include <stdexcept>

namespace vgm {
namespace {
static constexpr int upd775x_step[16][16] = {
    {0, 0, 1, 2, 3, 5, 7, 10, 0, 0, -1, -2, -3, -5, -7, -10},
    {0, 1, 2, 3, 4, 6, 8, 13, 0, -1, -2, -3, -4, -6, -8, -13},
    {0, 1, 2, 4, 5, 7, 10, 15, 0, -1, -2, -4, -5, -7, -10, -15},
    {0, 1, 3, 4, 6, 9, 13, 19, 0, -1, -3, -4, -6, -9, -13, -19},
    {0, 2, 3, 5, 8, 11, 15, 23, 0, -2, -3, -5, -8, -11, -15, -23},
    {0, 2, 4, 7, 10, 14, 19, 29, 0, -2, -4, -7, -10, -14, -19, -29},
    {0, 3, 5, 8, 12, 16, 22, 33, 0, -3, -5, -8, -12, -16, -22, -33},
    {1, 4, 7, 10, 15, 20, 29, 43, -1, -4, -7, -10, -15, -20, -29, -43},
    {1, 4, 8, 13, 18, 25, 35, 53, -1, -4, -8, -13, -18, -25, -35, -53},
    {1, 6, 10, 16, 22, 31, 43, 64, -1, -6, -10, -16, -22, -31, -43, -64},
    {2, 7, 12, 19, 27, 37, 51, 76, -2, -7, -12, -19, -27, -37, -51, -76},
    {2, 9, 16, 24, 34, 46, 64, 96, -2, -9, -16, -24, -34, -46, -64, -96},
    {3, 11, 19, 29, 41, 57, 79, 117, -3, -11, -19, -29, -41, -57, -79, -117},
    {4, 13, 24, 36, 50, 69, 96, 143, -4, -13, -24, -36, -50, -69, -96, -143},
    {4, 16, 29, 44, 62, 85, 118, 175, -4, -16, -29, -44, -62, -85, -118, -175},
    {6, 20, 36, 54, 76, 104, 144, 214, -6, -20, -36, -54, -76, -104, -144, -214},
};

static constexpr int upd775x_state_table[16] = {-1, -1, 0, 0, 1, 2, 2, 3, -1, -1, 0, 0, 1, 2, 2, 3};

struct Upd {
    static constexpr unsigned channels = 1, divider = 1;
    static constexpr auto caps = VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_UPD7759, 0, caps | VGM_CAP_ROM | VGM_CAP_BANK};
    static constexpr vgm_chip_support_v1 variants[]{support, {VGM_CHIP_UPD7759, VGM_VARIANT_UPD7759_SLAVE, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       2,
                                                       "mame.upd7759",
                                                       "MAME uPD7759",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       variants};
    enum State { idle, first, last, dummy1, msb, lsb, dummy2, header, count, high, low };
    struct Playback {
        State state{};
        unsigned delay{}, deadline{}, offset{}, repeat{}, origin{}, period{}, left{};
        uint8_t request{}, input{}, pair{};
        bool valid{};
        int index{};
        int16_t signal{};
    } p;
    std::vector<uint8_t> rom;
    std::deque<uint8_t> fifo;
    unsigned bank{};
    uint8_t selector{};
    bool slave{}, enabled{}, start{};
    static bool flags(uint64_t value) { return !value; }
    bool configure(uint32_t variant, uint64_t) {
        slave = variant == VGM_VARIANT_UPD7759_SLAVE;
        return true;
    }
    void reset() {
        rom.clear();
        fifo.clear();
        bank = selector = 0;
        enabled = true;
        start = !slave;
        p = {};
    }
    bool memory(const vgm_memory_v1& m) {
        if (slave || m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 256u * 131072)
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        bool level = w.value != 0;
        switch (w.address) {
        case 0:
            if (enabled && !level) {
                p = {};
                fifo.clear();
                selector = 0;
            }
            enabled = level;
            break;
        case 1:
            if (enabled && p.state == idle && level != start && level == slave) {
                p = {};
                p.request = slave ? 0x10 : selector;
                schedule(first, 70, false);
            }
            start = level;
            break;
        case 2:
            if (slave)
                fifo.push_back(uint8_t(w.value));
            else
                selector = uint8_t(w.value);
            break;
        case 3:
            if (slave)
                return false;
            bank = w.value << 17;
            break;
        default:
            return false;
        }
        return true;
    }
    void schedule(State next, unsigned clocks, bool request = true) {
        p.state = next;
        p.delay = clocks;
        if (slave && request)
            // The low nibble reuses the latched byte.
            p.deadline = std::min(21u, next == low ? 2 * clocks : clocks);
    }
    uint8_t read(unsigned address) const { return slave ? p.input : rom.at(bank | (address & 0x1ffff)); }
    void decode(unsigned code) {
        p.signal = int16_t(p.signal + upd775x_step[p.index][code]);
        p.index = std::clamp(p.index + upd775x_state_table[code], 0, 15);
    }
    void transition() {
        switch (p.state) {
        case idle:
            break;
        case first:
            schedule(last, 44);
            break;
        case last:
            if (p.request > read(0))
                p = {};
            else
                schedule(dummy1, 28);
            break;
        case dummy1:
            schedule(msb, 32);
            break;
        case msb:
            p.offset = unsigned(read(5 + 2 * p.request)) << 9;
            schedule(lsb, 44);
            break;
        case lsb:
            p.offset |= unsigned(read(6 + 2 * p.request)) << 1;
            schedule(dummy2, 36);
            break;
        case dummy2:
            ++p.offset;
            schedule(header, 36);
            break;
        case header: {
            if (p.repeat) {
                --p.repeat;
                p.offset = p.origin;
            }
            auto h = read(p.offset++);
            if (!h && p.valid) {
                p = {};
                break;
            }
            p.valid = h != 0;
            p.period = 4 * ((h & 63) + 1);
            switch (h >> 6) {
            case 0:
                p.signal = 0;
                p.index = 0;
                schedule(header, 1024 * (h + 1));
                break;
            case 1:
                p.left = 256;
                schedule(high, 36);
                break;
            case 2:
                schedule(count, 36);
                break;
            case 3:
                p.repeat = (h & 7) + 1;
                p.origin = p.offset;
                schedule(header, 36);
                break;
            }
            break;
        }
        case count:
            p.left = read(p.offset++) + 1;
            schedule(high, 36);
            break;
        case high:
            p.pair = read(p.offset++);
            decode(p.pair >> 4);
            schedule(--p.left ? low : header, p.period);
            break;
        case low:
            decode(p.pair & 15);
            schedule(--p.left ? high : header, p.period, false);
            break;
        }
    }
    static constexpr unsigned peak_voices = 1;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        // At the deadline, writes at this boundary have already been delivered.
        if (p.deadline && !--p.deadline) {
            if (fifo.empty())
                throw std::underflow_error("uPD7759 DRQ");
            p.input = fifo.front();
            fifo.pop_front();
        }
        if (p.state != idle && !p.delay)
            transition();
        if (p.delay)
            --p.delay;
        *out = float(p.signal) / 256;
        if (peaks)
            peaks[0][0] = std::max(peaks[0][0], std::abs(out[0]));
    }
};
} // namespace
extern const vgm_get_plugin_api_fn upd7759_entry = Native<Upd>::entry;
} // namespace vgm
