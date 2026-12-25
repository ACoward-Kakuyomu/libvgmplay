// SPDX-License-Identifier: MIT
// Adapted from Rustual Boy rustual-boy-core/src/vsu/{mod,mem_map}.rs.
// Copyright (c) 2016-2020 Jake Taylor. See THIRD_PARTY_NOTICES.md.
// Register and sweep behavior differs from the pinned source.
#include "native.hpp"
#include <array>
namespace vgm {
namespace {
struct Vsu {
    static constexpr unsigned channels = 2, divider = 120;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_VSU, 0,
                                                 VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE | VGM_CAP_STEREO};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "rustual.vsu",
                                                       "Rustual Boy VSU",
                                                       "1.2.0",
                                                       "447536260072cc8cdfeaac845267057be84df65d",
                                                       "MIT",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        unsigned control{}, pan{}, base{}, frequency{}, env{}, mode{}, wave{}, level{};
        unsigned duration{}, envelope{}, counter{}, phase{};
        bool active{};
        void advance(unsigned clocks) {
            unsigned period = 2048 - frequency;
            // A frequency write can shorten the period below the elapsed count.
            unsigned first = counter >= period ? 1 : period - counter;
            if (clocks < first) {
                counter += clocks;
                return;
            }
            unsigned rest = clocks - first;
            phase = (phase + 1 + rest / period) & 31;
            counter = rest % period;
        }
        void frame(bool lengthTick, bool envelopeTick) {
            if (lengthTick && active && (control & 32) && ++duration > (control & 31))
                active = false;
            if (envelopeTick && (mode & 1) && ++envelope > (env & 7)) {
                envelope = 0;
                if ((env & 8) && level < 15)
                    ++level;
                else if (!(env & 8) && level)
                    --level;
                else if (mode & 2)
                    level = env >> 4;
            }
        }
    };
    std::array<Voice, 6> voices{};
    std::array<uint8_t, 160> waves{};
    std::array<int8_t, 32> modulation{};
    unsigned sweep{}, modIndex{}, interval{}, sweepFrames{}, frameIndex{}, elapsed{}, shift{}, noise{};
    void reset() { *this = {}; }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        unsigned addr = w.address * 4, value = w.value;
        if (addr < 0x280) {
            if (std::ranges::none_of(voices, &Voice::active))
                waves[addr / 4] = uint8_t(value & 63);
            return true;
        }
        if (addr < 0x300) {
            if (!voices[4].active)
                modulation[(addr - 0x280) / 4] = int8_t(value);
            return true;
        }
        if (addr == 0x580) {
            if (value & 1)
                for (auto& v : voices)
                    v.active = false;
            return true;
        }
        if (addr < 0x400 || addr >= 0x580)
            return false;
        unsigned index = (addr - 0x400) / 64;
        auto& v = voices[index];
        switch (addr % 64) {
        case 0:
            v.control = value;
            v.active = (value & 128) && (index == 5 || v.wave < 5);
            v.counter = v.phase = v.duration = v.envelope = 0;
            if (index == 4) {
                interval = modIndex = 0;
                v.frequency = v.base;
            }
            if (index == 5)
                shift = 0x7fff;
            break;
        case 4:
            v.pan = value;
            break;
        case 8:
            v.base = (v.base & 0x700) | value;
            v.frequency = v.base;
            break;
        case 12:
            v.base = (v.base & 255) | ((value & 7) << 8);
            v.frequency = v.base;
            break;
        case 16:
            v.env = value;
            v.level = value >> 4;
            break;
        case 20:
            v.mode = value;
            if (index == 5)
                shift = 0x7fff;
            break;
        case 24:
            if (index == 5)
                return false;
            v.wave = value & 7;
            v.phase = v.counter = 0;
            break;
        case 28:
            if (index != 4)
                return false;
            sweep = value;
            break;
        default:
            return false;
        }
        return true;
    }
    bool overflow() const {
        const auto& v = voices[4];
        return !(v.mode & 16) && (sweep & 8) && v.frequency + (v.frequency >> (sweep & 7)) > 2047;
    }
    void sweep_tick() {
        auto& v = voices[4];
        unsigned period = (sweep >> 4) & 7;
        if (!v.active || !(v.mode & 64) || !period || ++interval < period)
            return;
        interval = 0;
        if (v.mode & 16) {
            v.frequency = unsigned(int(v.base) + modulation[modIndex]) & 2047;
            if (modIndex != 31 || (v.mode & 32))
                modIndex = (modIndex + 1) & 31;
        } else {
            unsigned delta = v.frequency >> (sweep & 7);
            v.frequency = (sweep & 8) ? v.frequency + delta : v.frequency - delta;
            if (overflow())
                v.active = false;
        }
    }
    void integrate(unsigned until) {
        if (until == elapsed)
            return;
        // Check the next frequency before playing the current interval, even when SWP is disabled.
        if (overflow())
            voices[4].active = false;
        for (unsigned i = 0; i < 5; ++i)
            if (voices[i].active)
                voices[i].advance(until - elapsed);
        auto& n = voices[5];
        if (n.active) {
            constexpr unsigned taps[]{14, 10, 13, 4, 8, 6, 9, 11};
            for (unsigned tick = elapsed / 10; tick < until / 10; ++tick) {
                if (++n.counter < 2048 - n.frequency)
                    continue;
                n.counter = 0;
                unsigned bit = ((shift >> 7) ^ (shift >> taps[(n.mode >> 4) & 7])) & 1;
                shift = ((shift << 1) | bit) & 0x7fff;
                noise = bit ? 0 : 63;
            }
        }
        elapsed = until;
    }
    static constexpr unsigned peak_voices = 6;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        integrate(divider);
        elapsed = 0;
        if (++frameIndex == 640)
            frameIndex = 0;
        for (auto& v : voices)
            v.frame(frameIndex % 160 == 0, frameIndex == 0);
        if (++sweepFrames >= ((sweep & 128) ? 320u : 40u)) {
            sweepFrames = 0;
            sweep_tick();
        }
        unsigned mix[2]{};
        for (unsigned i = 0; i < 6; ++i) {
            const auto& v = voices[i];
            if (!v.active || !v.level || v.wave >= 5)
                continue;
            unsigned data = i == 5 ? noise : waves[v.wave * 32 + v.phase];
            for (unsigned side = 0; side < 2; ++side) {
                unsigned gain = side ? v.pan & 15 : v.pan >> 4;
                if (gain) {
                    unsigned value = (data * ((gain * v.level >> 3) + 1)) >> 1;
                    mix[side] += value;
                    if (peaks)
                        peaks[i][side] = std::max(peaks[i][side], float(value) / 8192);
                }
            }
        }
        for (unsigned side = 0; side < 2; ++side)
            out[side] = float(mix[side] & 0xfff8) / 8192;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn vsu_entry = Native<Vsu>::entry;
} // namespace vgm
