// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 pokey-no-quote.cpp / pokey.h.
// Copyright Brad Oliver, Eric Smith, Juergen Buchmueller. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <cmath>
#include <vector>
namespace vgm {
namespace {
struct Pokey {
    static constexpr unsigned channels = 1, divider = 2;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_POKEY, 0, VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.pokey",
                                                       "MAME POKEY",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Channel {
        uint8_t freq{}, control{0xb0}, counter{};
        unsigned borrow{};
        bool bit{}, filter{};
        void reload() {
            counter = freq ^ 255;
            borrow = 0;
        }
        void increment(unsigned delay) {
            if (!++counter && !borrow)
                borrow = delay;
        }
    };
    std::array<Channel, 4> channelsData{};
    unsigned aud{}, sk{}, div28{}, div114{}, elapsed{}, sum{};
    static constexpr unsigned peak_voices = 4;
    std::array<unsigned, peak_voices> partial{};
    unsigned p4{}, p5{}, p9{}, p17{};
    unsigned voice_count() const { return 4; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Channel 1", "Channel 2", "Channel 3", "Channel 4"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_TONE, 0, VGM_VOICE_INFO_STATE, names[i]};
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) const {
        const auto& c = channelsData[i];
        const bool running = (sk & 3) != 0;
        const bool volume_only = (c.control & 0x10) != 0;
        s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_LEVEL;
        s.level = c.control & 15;
        s.active = s.level && (running || volume_only);
        if (volume_only)
            return;
        if ((c.control & 0xa0) != 0xa0) { // Polynomial waveform or POLY5 clock gate.
            s.kind = VGM_VOICE_NOISE;
            return;
        }
        if (!running || (i < 2 && ((sk & 8) || (aud & (4u >> i)))))
            return;
        const unsigned pair = i / 2;
        const bool joined = (aud & (16u >> pair)) != 0;
        if (joined && !(i & 1))
            return;
        const bool fast = (aud & (64u >> pair)) && (joined || !(i & 1));
        const unsigned value = joined ? (unsigned(c.freq) << 8) | channelsData[i - 1].freq : c.freq;
        // Borrow is checked on the increment tick itself. Only fast clocks
        // count the remaining three (six when joined) ticks before reload.
        const unsigned half = fast ? value + (joined ? 7 : 4) : (value + 1) * ((aud & 1) ? 114 : 28);
        s.valid_fields |= VGM_VOICE_FREQUENCY;
        s.frequency_hz = clock / (2.0 * half);
    }
    void shift() {
        p4 = ((p4 << 1) | (~((p4 >> 2) ^ (p4 >> 3)) & 1)) & 15;
        p5 = ((p5 << 1) | (~((p5 >> 2) ^ (p5 >> 4)) & 1)) & 31;
        p9 = (p9 >> 1) | (((p9 ^ (p9 >> 5)) & 1) << 8);
        p17 = ((p17 >> 1) & 0xff7f) | ((p17 & 1) << 16) | ((((p17 >> 8) ^ (p17 >> 13)) & 1) << 7);
    }
    void restart() {
        div28 = div114 = p4 = p5 = 0;
        p9 = 511;
        p17 = 131071;
        shift(); // Element zero of the upstream polynomial sequences.
    }
    void reset() {
        channelsData = {};
        partial = {};
        aud = sk = elapsed = sum = 0;
        restart();
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address > 15)
            return false;
        auto a = w.address;
        auto v = uint8_t(w.value);
        if (a < 8) {
            auto& c = channelsData[a / 2];
            if (a & 1)
                c.control = v;
            else
                c.freq = v;
        } else if (a == 8)
            aud = v;
        else if (a == 9) {
            for (unsigned i = 0; i < 4; ++i) {
                auto& c = channelsData[i];
                c.reload();
                c.bit = false;
                c.filter = i < 2;
            }
        } else if (a == 15) {
            if (v & 0xf0)
                return false;
            sk = v;
            if (!(sk & 3))
                restart();
        } else if (a == 13)
            return false;
        return true;
    }
    void tick() {
        auto& ch = channelsData;
        if (sk & 3) {
            shift();
            div28 = (div28 + 1) % 28;
            div114 = (div114 + 1) % 114;
            bool base = (aud & 1) ? !div114 : !div28;
            for (unsigned pair = 0; pair < 2; ++pair) {
                bool fast = aud & (64u >> pair), join = aud & (16u >> pair);
                if (fast || base)
                    ch[pair * 2].increment(fast ? (join ? 7 : 4) : 1);
                if (base && !join)
                    ch[pair * 2 + 1].increment(1);
            }
        }
        // Filter clocks precede the two lower channels.
        for (unsigned i : {2u, 3u, 0u, 1u}) {
            if (!i && (sk & 8) && ch[1].borrow == 1)
                ch[0].reload();
            auto& c = ch[i];
            if (!c.borrow || --c.borrow)
                continue;
            bool join = aud & (16u >> (i / 2));
            if (join && !(i & 1))
                ch[i + 1].increment(1);
            else {
                if (join)
                    ch[i - 1].reload();
                c.reload();
                if (!i && (sk & 8))
                    ch[1].reload();
            }
            if ((c.control & 128) || (p5 & 1)) {
                if (c.control & 32)
                    c.bit = !c.bit;
                else
                    c.bit = ((c.control & 64 ? p4 : aud & 128 ? p9 : p17) & 1) != 0;
            }
            if (i >= 2)
                ch[i - 2].filter = (aud & (4u >> (i - 2))) ? ch[i - 2].bit : true;
        }
        unsigned level = 0;
        for (unsigned i = 0; i < peak_voices; ++i) {
            auto& c = ch[i];
            if ((c.control & 16) || c.bit != c.filter) {
                level += c.control & 15;
                partial[i] += c.control & 15;
            }
        }
        sum += std::min(32767u, level * (32767 / 11 / 4));
    }
    void integrate(unsigned until) {
        for (; elapsed < until; ++elapsed)
            tick();
    }
    void sample(float* out, float (*peaks)[1] = nullptr) {
        integrate(divider);
        if (peaks)
            for (unsigned i = 0; i < peak_voices; ++i)
                peaks[i][0] = std::max(peaks[i][0], float(partial[i] * (32767 / 11 / 4)) / 65536);
        partial = {};
        *out = float(sum) / 65536;
        sum = elapsed = 0;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn pokey_entry = Native<Pokey>::entry;
} // namespace vgm
