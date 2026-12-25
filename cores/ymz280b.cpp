// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 src/devices/sound/ymz280b.cpp and ymz280b.h.
// Copyright Aaron Giles. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <vector>
#include <cmath>
namespace vgm {
namespace {
struct Ymz {
    static constexpr uint32_t channels = 2, divider = 192;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_YMZ280B, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.ymz280b",
                                                       "MAME YMZ280B",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t f) { return !f; }
    struct Voice {
        std::array<unsigned, 4> address{}; // nibble offsets: start, loop start, loop end, stop
        unsigned position{}, pitch{}, mode{}, phase = 512;
        bool key{}, playing{}, loop{}, saved{}, pending{};
        int level{}, pan{}, prev{}, curr{}, signal{}, step = 127, loop_signal{}, loop_step = 127;
    };
    std::array<Voice, 8> voices;
    bool enabled{};
    std::vector<uint8_t> rom;
    void reset() {
        voices = {};
        enabled = false;
        rom.clear();
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x1000000)
            return false;
        if (m.image_size > rom.size())
            rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool enable(Voice& v) {
        const auto& [start, begin, end, stop] = v.address;
        if (start >= stop || stop > 2 * rom.size() || (v.loop && (begin >= end || end > stop)))
            return false;
        if (v.pending) {
            v.position = start;
            v.signal = v.loop_signal = 0;
            v.step = v.loop_step = 127;
            v.saved = v.pending = false;
        }
        v.playing = true;
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        auto a = w.address, d = w.value;
        // Active-low DSP controls. Only disabled paths need no DSP state.
        if (a == 0x80)
            return (d & 0x88) == 0x88;
        if (a == 0x81)
            return (d & 1) != 0;
        if (a == 255) {
            bool on = (d & 128) != 0;
            if (enabled != on)
                for (auto& v : voices) {
                    if (!on || !v.key || !v.loop)
                        v.playing = false;
                    else if (!enable(v))
                        return false;
                }
            enabled = on;
            return true;
        }
        if (a >= 128)
            return a == 254 || (a >= 132 && a <= 134);
        auto& v = voices[(a >> 2) & 7];
        if (a >= 32) {
            unsigned shift = (3 - a / 32) * 8 + 1;
            auto& address = v.address[a & 3];
            address = (address & ~(255u << shift)) | (d << shift);
        } else
            switch (a & 3) {
            case 0:
                v.pitch = (v.pitch & 256) | d;
                break;
            case 1: {
                v.pitch = (v.pitch & 255) | ((d & 1) << 8);
                v.loop = (d & 16) != 0;
                if (d & 96)
                    v.mode = (d >> 5) & 3;
                bool key = (d & 128) && (d & 96);
                if (key && !v.key) {
                    v.pending = true;
                    if (enabled && !enable(v))
                        return false;
                } else if (!key)
                    v.playing = false;
                v.key = key;
                break;
            }
            case 2:
                v.level = int(d);
                break;
            case 3:
                v.pan = int(d & 15);
                break;
            }
        return true;
    }
    int next(Voice& v) {
        const unsigned width = v.mode == 3 ? 4 : v.mode == 2 ? 2 : 1;
        const auto limit = std::min<size_t>(v.address[3], 2 * rom.size());
        if (!v.playing || v.position >= limit || width > limit - v.position) {
            v.playing = false;
            return v.curr * 15 / 16;
        }
        auto pos = v.position / 2;
        int value = rom.at(pos);
        if (v.mode == 1) {
            static constexpr int scale[]{230, 230, 230, 230, 307, 409, 512, 614};
            int n = v.position & 1 ? value & 15 : value >> 4;
            int delta = v.step * (2 * (n & 7) + 1) / 8;
            v.signal = std::clamp(v.signal + (n & 8 ? -delta : delta), -32768, 32767);
            v.step = std::clamp(v.step * scale[n & 7] / 256, 127, 0x6000);
            value = v.signal;
        } else if (v.mode == 2)
            value = int8_t(value) * 256;
        else
            value = int16_t(value + 256 * rom.at(pos + 1));
        v.position += width;
        if (v.loop) {
            if (!v.saved && v.position == v.address[1]) {
                v.loop_signal = v.signal;
                v.loop_step = v.step;
                v.saved = true;
            }
            if (v.position >= v.address[2]) {
                v.position = v.address[1];
                v.signal = v.loop_signal;
                v.step = v.loop_step;
            }
        }
        if (v.position >= v.address[3])
            v.playing = false;
        return value;
    }
    static constexpr unsigned peak_voices = 8;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int left = 0, right = 0;
        for (unsigned id = 0; id < peak_voices; ++id) {
            auto& v = voices[id];
            if (!v.playing && !v.curr && !v.prev) {
                v.phase = 512;
                continue;
            }
            if (v.phase >= 512) {
                v.phase -= 512;
                v.prev = v.curr;
                v.curr = next(v);
            }
            int value = (v.prev * (512 - int(v.phase)) + v.curr * int(v.phase)) >> 9;
            int l = v.pan <= 8 ? v.level : v.level * (15 - v.pan) / 7;
            int r = v.pan >= 8 ? v.level : v.level * std::max(v.pan - 1, 0) / 7;
            const int dl = value * l / 2;
            const int dr = value * r / 2;
            left += dl;
            right += dr;
            if (peaks) {
                peaks[id][0] = std::max(peaks[id][0], std::abs(float(dl)) / 8388608);
                peaks[id][1] = std::max(peaks[id][1], std::abs(float(dr)) / 8388608);
            }
            v.phase += (v.pitch & (v.mode == 1 ? 255u : 511u)) + 1;
        }
        out[0] = float(left) / 8388608;
        out[1] = float(right) / 8388608;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn ymz280b_entry = Native<Ymz>::entry;
} // namespace vgm
