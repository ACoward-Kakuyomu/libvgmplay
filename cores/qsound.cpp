// SPDX-License-Identifier: BSD-3-Clause
// Adapted from QSound HLE by Ian Karlsson and ValleyBell (2018).
// PCM only. Independent pan gains and sparse FIRs.
#include "native.hpp"
#include "../third_party/qsound-hle/qsound.h"
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>
namespace vgm {
namespace {
struct QSound {
    static constexpr unsigned channels = 2, divider = 2496, width_bits = 16;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_QSOUND, 0, VGM_CAP_REG16 | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "qsound.hle",
                                                       "QSound HLE (approximate spatial PCM)",
                                                       "1.2.0",
                                                       "68e63be325ddce6288adc3f571a4647f634046fb",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t f) { return f == 0; }
    enum : unsigned {
        init1 = 0x288,
        init2 = 0x61a,
        refresh1 = 0x39,
        refresh2 = 0x4f,
        normal1 = 0x314,
        normal2 = 0x6b2
    };
    std::vector<uint8_t> rom;
    qsound_voice voices[16]{};
    uint16_t pan[16]{};
    qsound_echo echo{};
    qsound_delay wet[2]{}, dry[2]{};
    qsound_fir filter[2]{}, alt[2]{};
    unsigned state{}, next{}, counter{};
    bool update_delay{};
    int gain[2][2][81]{};
    // Address selects a response, never an index into a ROM.
    static void refresh(qsound_fir& f, int length) {
        f.tap_count = length;
        f.delay_pos = 0;
        std::fill_n(f.taps, 95, int16_t{});
        unsigned address = uint16_t(f.table_pos);
        if (address == 0xf2e)
            return;
        if (address == 0xfa0 || address == 0xfa4) {
            f.taps[0] = 16384;
            return;
        }
        int lag = 0;
        switch (address) {
        case 0xd53:
            lag = 47;
            break;
        case 0xdb2:
            lag = 41;
            break;
        case 0xe11:
            lag = 53;
            break;
        case 0xe70:
            lag = 35;
            break;
        case 0xecf:
            lag = 59;
            break;
        case 0xf73:
            lag = 5;
            break;
        default:
            throw std::runtime_error("unsupported QSound FIR selection");
        }
        if (lag + 1 >= length)
            throw std::runtime_error("invalid QSound filter mode");
        f.taps[lag] = f.taps[lag + 1] = 8192;
    }
    void filters(bool quad) {
        for (int i = 0; i < 2; ++i) {
            refresh(filter[i], quad ? 45 : 95);
            if (quad)
                refresh(alt[i], 44);
        }
        state = next = quad ? normal2 : normal1;
    }
    void init(bool quad) {
        echo = {};
        echo.end_pos = uint16_t((quad ? 0x53c : 0x554) + 6);
        for (unsigned v = 0; v < 16; ++v) {
            voices[v] = {};
            voices[v].bank = 0x8000;
            pan[v] = 0x120;
        }
        for (int i = 0; i < 2; ++i) {
            wet[i] = dry[i] = {};
            wet[i].volume = dry[i].volume = 0x3fff;
            wet[i].delay = int16_t(quad && !i);
            dry[i].delay = int16_t(quad ? 0 : 46 + i * 2);
            filter[i] = alt[i] = {};
            filter[i].table_pos = int16_t(quad ? (i ? 0xfa4 : 0xf73) : (i ? 0xe11 : 0xdb2));
            alt[i].table_pos = int16_t(i ? 0xfa4 : 0xf73);
        }
        update_delay = true;
        next = quad ? refresh2 : refresh1;
    }
    void reset() {
        rom.clear();
        for (int i = 0; i <= 32; ++i) {
            for (int ch = 0; ch < 2; ++ch) {
                int pos = ch ? 32 - i : i;
                double angle = pos * std::numbers::pi / 64;
                gain[ch][0][i] = int(std::lround(12288 * std::cos(angle)));
                gain[ch][1][i] = int(std::lround(4096 * std::sin(angle)));
                gain[ch][0][48 + i] = (32 - pos) * 512;
            }
        }
        init(false);
        filters(false);
        counter = 0;
        // Finish startup before tick zero, including the initial delay update.
        for (auto& d : dry)
            d.read_pos = int16_t(51 - d.delay);
        update_delay = false;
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
        auto a = w.address;
        uint16_t u = uint16_t(w.value);
        int16_t s = int16_t(u);
        if (a < 0x80) {
            auto& v = voices[a / 8];
            switch (a & 7) {
            case 0:
                voices[(a / 8 + 1) % 16].bank = u;
                break;
            case 1:
                v.addr = s;
                break;
            case 2:
                v.rate = u;
                break;
            case 3:
                v.phase = u;
                break;
            case 4:
                v.loop_len = s;
                break;
            case 5:
                v.end_addr = s;
                break;
            case 6:
                v.volume = s;
                break;
            }
        } else if (a < 0x90)
            pan[a - 0x80] = u;
        else if (a == 0x93)
            echo.feedback = s;
        else if (a >= 0xba && a < 0xca)
            voices[a - 0xba].echo = s;
        else if (a >= 0xd6 && a <= 0xd8 && u)
            return false;
        else if (a == 0xd9)
            echo.end_pos = u;
        else if (a >= 0xda && a <= 0xdd)
            ((a & 1) ? alt : filter)[(a - 0xda) / 2].table_pos = s;
        else if (a >= 0xde && a <= 0xe1)
            ((a & 1) ? dry : wet)[(a - 0xde) / 2].delay = s;
        else if (a == 0xe2)
            update_delay = u != 0;
        else if (a == 0xe3) {
            if (u != init1 && u != init2 && u != refresh1 && u != refresh2 && u != normal1 && u != normal2)
                return false;
            next = u;
        } else if (a >= 0xe4 && a <= 0xe7)
            ((a & 1) ? dry : wet)[(a - 0xe4) / 2].volume = s;
        return true;
    }
    int pcm(qsound_voice& v) {
        int sample = 0;
        if (v.volume) {
            if (!(v.bank & 0x8000))
                throw std::runtime_error("QSound DSP ROM unavailable");
            auto addr = (unsigned(v.bank & 0x7fff) << 16) | uint16_t(v.addr);
            sample = int16_t(rom.at(addr) * 257);
        }
        int phase = int(v.addr) * 4096 + (v.phase >> 4) + v.rate;
        if ((phase >> 12) >= v.end_addr)
            phase -= int(v.loop_len) * 4096;
        phase = std::clamp(phase, -0x8000000, 0x7ffffff);
        v.addr = int16_t(phase >> 12);
        v.phase = uint16_t(unsigned(phase) << 4);
        return int16_t((sample * v.volume) >> 14);
    }
    int echo_sample(int64_t input) {
        int old = echo.delay_line[echo.delay_pos];
        int mixed = (old + echo.last_sample) >> 1;
        echo.last_sample = int16_t(old);
        echo.delay_line[echo.delay_pos++] = int16_t((input + int64_t(mixed) * echo.feedback) >> 14);
        if (echo.delay_pos >= std::clamp(int(echo.end_pos) - (state == normal2 ? 0x53c : 0x554), 0, 1024))
            echo.delay_pos = 0;
        return mixed;
    }
    static int fir(qsound_fir& f, int x) {
        if (!f.tap_count)
            return 0;
        f.delay_line[f.delay_pos] = int16_t(x);
        int sum = 0;
        int pos = f.delay_pos;
        for (int t = 0; t < f.tap_count; ++t) {
            sum += f.taps[t] * f.delay_line[pos];
            if (--pos < 0)
                pos = f.tap_count - 1;
        }
        if (++f.delay_pos == f.tap_count)
            f.delay_pos = 0;
        return sum >> 14;
    }
    int64_t delay(qsound_delay& d, int x) const {
        d.delay_line[d.write_pos] = int16_t(x);
        int y = d.delay_line[d.read_pos] * d.volume;
        d.write_pos = int16_t((d.write_pos + 1) % 51);
        d.read_pos = int16_t(update_delay ? ((d.write_pos - d.delay) % 51 + 51) % 51 : (d.read_pos + 1) % 51);
        return y;
    }
    static constexpr unsigned peak_voices = 16, peak_path = VGM_PEAK_DRY_ONLY;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        if (state == init1 || state == init2) {
            if (counter == 0)
                init(state == init2);
            if (++counter == 3) {
                counter = 0;
                state = next;
            }
            out[0] = out[1] = 0;
            return;
        }
        if (state == refresh1 || state == refresh2) {
            filters(state == refresh2);
            out[0] = out[1] = 0;
            return;
        }
        int64_t send = 0, direct[2]{}, cross[2]{};
        for (int v = 0; v < 16; ++v) {
            int y = pcm(voices[v]);
            send += int64_t(y) * voices[v].echo;
            unsigned p = unsigned(pan[v]) - 0x110;
            if (p > 80)
                continue;
            for (int ch = 0; ch < 2; ++ch) {
                const auto dry_input = int64_t(y) * gain[ch][0][p];
                direct[ch] += dry_input;
                if (peaks)
                    peaks[v][ch] = std::max(peaks[v][ch], std::abs(float(dry_input)) / (16384 * 32768));
                cross[ch] += int64_t(y) * gain[ch][1][p];
            }
        }
        int feedback = echo_sample(send);
        for (int ch = 0; ch < 2; ++ch) {
            int d = int16_t((direct[ch] >> 14) + (ch ? 0 : feedback));
            int w = fir(filter[ch], int16_t((cross[ch] >> 14) + (ch ? feedback : 0)));
            if (state == normal2)
                d = fir(alt[ch], d);
            auto mixed = delay(wet[ch], w) + delay(dry[ch], d);
            out[ch] = float(int16_t((mixed + 8192) >> 14)) / 32768;
        }
        update_delay = false;
        if (++counter == 6) {
            counter = 0;
            state = next;
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn qsound_entry = Native<QSound>::entry;
} // namespace vgm
