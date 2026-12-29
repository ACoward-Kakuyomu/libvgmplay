// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/plugin_api.h>
#include <ymfm_opn.h>
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vgm {
template <class Operator> bool envelope_active(const Operator* op) {
    return op->debug_eg_state() != ymfm::EG_RELEASE || op->debug_eg_attenuation() < 0x380;
}

template <class Channel> bool carrier_active(Channel* ch, unsigned algorithm) {
    // Carrier masks in operator order. Match ymfm's quiet release threshold.
    constexpr unsigned carriers[] = {8, 8, 8, 8, 10, 14, 14, 15};
    for (unsigned j = 0; j < 4; ++j) {
        auto* op = ch->debug_operator(j);
        if ((carriers[algorithm] & (1u << j)) && op && envelope_active(op))
            return true;
    }
    return false;
}

// Read the latched registers and envelopes without advancing the engine.
template <class Engine> struct ObservedOpn : Engine {
    using Engine::Engine;
    static constexpr bool small = std::is_same_v<Engine, ymfm::ym2203>;
    static constexpr bool four = std::is_same_v<Engine, ymfm::ym2610>;
    static constexpr bool dac = std::is_same_v<Engine, ymfm::ym3438>;
    static constexpr unsigned base = small ? 3 : 6;
    uint8_t keys[6]{};
    bool s98_retrigger{};

    void observe_peaks(const float* out, float (*peaks)[Engine::OUTPUTS]) const requires (!dac) {
        for (unsigned i = 0; i < base; ++i)
            for (unsigned j = 0; j < Engine::FM_OUTPUTS; ++j)
                peaks[i][j] = std::max(peaks[i][j], std::abs(float(this->held[i][j])) / 32768);
        for (unsigned i = 0; i < 3; ++i) {
            if constexpr (small)
                peaks[base + i][1 + i] = std::max(peaks[base + i][1 + i], std::abs(out[1 + i]));
            else {
                auto& s = this->m_ssg_resampler;
                float value = std::abs(float(s.sums[i])) * 2 / (3 * 32768.f * float(s.denominator));
                peaks[base + i][2] = std::max(peaks[base + i][2], value);
            }
        }
    }
    void observe_key(const vgm_write_v1& w) {
        unsigned ch = w.value & 3;
        if (w.port || w.address != 0x28 || ch == 3)
            return;
        if (!small && (w.value & 4))
            ch += 3;
        const auto next = uint8_t(w.value >> 4);
        if constexpr (std::is_same_v<Engine, ymfm::ym2608>) {
            if (s98_retrigger) {
                // Latch only falling edges before another write can overwrite them.
                // prepare() updates the key state without clocking FM, timers or PCM.
                const unsigned released = keys[ch] & ~unsigned(next);
                auto* channel = this->m_fm.debug_channel(ch);
                for (unsigned i = 0; i < 4; ++i)
                    if (released & (1u << i))
                        channel->debug_operator(i)->prepare();
            }
        }
        keys[ch] = next;
    }
    unsigned voice_count() const { return base + (dac ? 0 : 3) - (four ? 2 : 0); }
    vgm_voice_info_v1 voice_info(unsigned index) const {
        static constexpr const char* fm[] = {"FM 1", "FM 2", "FM 3", "FM 4", "FM 5", "FM 6"};
        static constexpr const char* ssg[] = {"SSG A", "SSG B", "SSG C"};
        unsigned id = four ? index + (index < 2 ? 1 : 2) : index;
        return {sizeof(vgm_voice_info_v1), id, uint32_t(id < base ? VGM_VOICE_FM : VGM_VOICE_TONE),
                id < base ? 0u : 1u, VGM_VOICE_INFO_STATE, id < base ? fm[id] : ssg[id - base]};
    }
    void voice_state(unsigned id, unsigned clock, vgm_voice_state_v1& s) {
        if constexpr (dac) {
            if (id == 5 && this->m_dac_enable)
                return;
        } else if (id >= base) {
            auto& r = this->m_ssg.regs();
            unsigned i = id - base;
            s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_LEVEL;
            s.level = r.ch_amplitude(i) | (r.ch_envelope_enable(i) << 4);
            s.active = s.level && (!r.ch_tone_enable_n(i) || !r.ch_noise_enable_n(i));
            if (auto period = r.ch_tone_period(i); period && !r.ch_tone_enable_n(i)) {
                s.valid_fields |= VGM_VOICE_FREQUENCY;
                s.frequency_hz = this->ssg_effective_clock(clock) / (16.0 * period);
            }
            return;
        }
        auto& fm = this->m_fm;
        auto& r = fm.regs();
        auto* ch = fm.debug_channel(id);
        auto off = ch->choffs();
        s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_KEY_ON;
        s.key_on = keys[id] != 0;
        s.active = carrier_active(ch, r.ch_algorithm(off));
        if constexpr (std::is_same_v<Engine, ymfm::ym2608>)
            if (id >= 3 && !(this->m_irq_enable & 0x80))
                s.active = 0;
        if constexpr (!small) {
            s.valid_fields |= VGM_VOICE_PAN;
            s.pan_mask = r.ch_output_0(off) | (r.ch_output_1(off) << 1);
        }
        auto bf = r.ch_block_freq(off);
        if ((bf & 2047) && !(id == 2 && r.multi_freq())) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = double(clock) * (bf & 2047) * (1u << (bf >> 11)) /
                             (2097152.0 * fm.clock_prescale() * Engine::fm_engine::OPERATORS);
        }
    }
};
} // namespace vgm
