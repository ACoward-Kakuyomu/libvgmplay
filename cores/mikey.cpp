// SPDX-License-Identifier: MIT
// Copyright (c) laoo. Based on the C port by Valley Bell in libvgm.
// Audio-only C++ adaptation. See third_party/libvgm/LICENSE.mikey.
#include "native.hpp"
#include <bit>

namespace vgm {
namespace {
struct Mikey {
    static constexpr uint32_t channels = 2, divider = 16;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_MIKEY, 0, VGM_CAP_REG8 | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{
        sizeof(vgm_core_descriptor_v1), 1, "laoo.mikey", "Atari Lynx Mikey", "1.2.0",
        "d21ebe41f7ee5f085b312d036556ff0b735ac9f1", "MIT", &support};
    static bool flags(uint64_t v) { return !v; }
    static bool accepts_clock(uint32_t hz) { return hz <= 16000000; }

    struct Timer {
        unsigned backup{}, count{}, control{}, pending{};
        bool done{}, borrow_in{};
        bool linked() const { return (control & 7) == 7; }
        bool reload() const { return (control & 16) != 0; }
        bool enabled() const { return (control & 8) != 0; }
    };
    struct Voice {
        int volume{}, output{};
        unsigned shift{}, taps{}, attenuation{};
        void trigger(bool integrate) {
            const auto bit = 1u ^ (unsigned(std::popcount(shift & taps)) & 1);
            shift = ((shift << 1) & 0xfff) | bit;
            output = std::clamp((integrate ? output : 0) + (bit ? volume : -volume), -128, 127);
        }
    };
    Timer timers[8]{}; // timers 1,3,5,7 followed by audio channels 0..3
    Voice voices[4]{};
    unsigned pan{}, stereo{}, phase{};
    void reset() { *this = {}; }

    bool borrow(unsigned stage) {
        auto& t = timers[stage];
        if (t.count) {
            --t.count;
            return false;
        }
        t.done = true;
        if (t.reload())
            t.count = t.backup;
        if (stage >= 4)
            voices[stage - 4].trigger((t.control & 32) != 0);
        auto& next = timers[(stage + 1) & 7];
        if (next.linked()) {
            next.borrow_in = true;
            if (next.enabled())
                ++next.pending;
        }
        return true;
    }

    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        const auto a = w.address, d = w.value;
        if (a >= 0x40) {
            if (a <= 0x43)
                voices[a - 0x40].attenuation = d;
            else if (a == 0x44)
                pan = d;
            else if (a == 0x50)
                stereo = d;
            else
                return false;
            return true;
        }
        if (a < 0x20 && !(a & 4))
            return true; // Even timers have no connection to audio.
        const unsigned stage = a / 8;
        auto& t = timers[stage];
        if (stage >= 4) {
            auto& v = voices[stage - 4];
            switch (a & 7) {
            case 0:
                v.volume = int8_t(d);
                return true;
            case 1:
                v.taps = (v.taps & 0x80) | (d & 63) | ((d & 0xc0) << 4);
                return true;
            case 2:
                v.output = int8_t(d);
                return true;
            case 3:
                v.shift = (v.shift & 0xf00) | d;
                return true;
            case 5:
                v.taps = (v.taps & ~0x80u) | (d & 0x80);
                break;
            }
        }
        switch (a & 3) {
        case 0:
            t.backup = d;
            break;
        case 1:
            if (((d ^ t.control) & 7) || (!t.enabled() && (d & 8)))
                t.pending = 0;
            t.control = d;
            if (d & 64)
                t.done = false;
            break;
        case 2:
            t.count = d;
            break;
        case 3:
            if (!t.borrow_in && (d & 2))
                borrow(stage);
            t.borrow_in = false;
            t.done = (d & 8) != 0;
            if (stage >= 4) {
                auto& shift = voices[stage - 4].shift;
                shift = (shift & 255) | ((d & 0xf0) << 4);
            }
            break;
        }
        return true;
    }

    void clock(unsigned stage, unsigned pulses) {
        auto& t = timers[stage];
        if (t.control & 64)
            t.done = false;
        if (!t.enabled() || (!t.reload() && t.done))
            return;
        t.borrow_in = true;
        t.pending = 0;
        for (unsigned i = 0; i < pulses; ++i)
            if (borrow(stage) && !t.reload())
                break;
    }

    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int left = 0, right = 0;
        for (unsigned i = 0; i < 4; ++i) {
            const auto& v = voices[i];
            int l = left, r = right;
            if (!(stereo & (16u << i)))
                left += v.output * ((pan & (16u << i)) ? int(v.attenuation >> 4) : 15);
            if (!(stereo & (1u << i)))
                right += v.output * ((pan & (1u << i)) ? int(v.attenuation & 15) : 15);
            if (peaks) {
                peaks[i][0] = std::max(peaks[i][0], std::abs(float(left - l)) / 8192);
                peaks[i][1] = std::max(peaks[i][1], std::abs(float(right - r)) / 8192);
            }
        }
        out[0] = float(left) / 8192;
        out[1] = float(right) / 8192;

        // Within 16 clocks the linked slots run in order 1,3,5,7,8,9,10,11.
        // A borrow from the last slot reaches the first only on the next pass.
        for (unsigned i = 0; i < 8; ++i) {
            auto& t = timers[i];
            t.borrow_in = false;
            if (t.linked() && t.pending)
                clock(i, t.pending);
        }
        // Independent clocks fire at the next sample boundary, before host writes.
        ++phase;
        for (unsigned i = 0; i < 8; ++i) {
            auto& t = timers[i];
            if (t.enabled() && !t.linked() && !(phase & ((1u << (t.control & 7)) - 1)))
                clock(i, 1);
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn mikey_entry = Native<Mikey>::entry;
} // namespace vgm
