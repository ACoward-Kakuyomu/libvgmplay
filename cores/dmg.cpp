// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 src/devices/sound/gb.cpp and gb.h.
// Copyright Wilbert Pol, Anthony Kruize. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
namespace vgm {
namespace {
struct Dmg {
    static constexpr uint32_t channels = 2, divider = 32;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_GAME_BOY, 0, VGM_CAP_REG8 | VGM_CAP_WAVETABLE | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.dmg",
                                                       "MAME Game Boy DMG",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    static uint8_t bit(uint32_t value, unsigned pos) { return (value >> pos) & 1; }
    enum {
        NR10 = 0x00,
        NR11 = 0x01,
        NR12 = 0x02,
        NR13 = 0x03,
        NR14 = 0x04,
        // 0x05
        NR21 = 0x06,
        NR22 = 0x07,
        NR23 = 0x08,
        NR24 = 0x09,
        NR30 = 0x0A,
        NR31 = 0x0B,
        NR32 = 0x0C,
        NR33 = 0x0D,
        NR34 = 0x0E,
        // 0x0F
        NR41 = 0x10,
        NR42 = 0x11,
        NR43 = 0x12,
        NR44 = 0x13,
        NR50 = 0x14,
        NR51 = 0x15,
        NR52 = 0x16,
        // 0x17 - 0x1F
        AUD3W0 = 0x20,
        AUD3WF = 0x2f
    };
    static constexpr unsigned FRAME_CYCLES = 8192;
    static constexpr int wave_duty_table[4] = {128, 129, 225, 126};
    struct SOUND {
        /* Common */
        uint8_t reg[5];
        bool on;
        uint8_t channel;
        uint8_t length;
        uint8_t length_mask;
        bool length_counting;
        bool length_enabled;
        uint16_t frequency;
        uint16_t frequency_counter;
        /* Channel 1, 2, 3 */
        int64_t cycles_left;
        int8_t duty;
        /* Channel 1, 2, 4 */
        bool envelope_enabled;
        int8_t envelope_value;
        int8_t envelope_direction;
        uint8_t envelope_time;
        uint8_t envelope_count;
        int8_t signal;
        /* Channel 1 */
        uint16_t frequency_shadow;
        bool sweep_enabled;
        bool sweep_neg_mode_used;
        uint8_t sweep_shift;
        int32_t sweep_direction;
        uint8_t sweep_time;
        uint8_t sweep_count;
        /* Channel 3 */

        uint8_t level;
        uint8_t offset;
        uint32_t duty_count;
        uint8_t current_sample;
        bool sample_reading;
        /* Channel 4 */
        bool noise_short;
        uint16_t noise_lfsr;
    };

    SOUND m_snd[4];

    struct {
        bool on;
        uint8_t vol_left;
        uint8_t vol_right;
        bool chan_left[4];
        bool chan_right[4];
        uint64_t cycles;

    } m_snd_control;

    uint8_t m_snd_regs[0x30];
    uint8_t m_wave_ram[16];
    void reset() {
        *this = Dmg{};
        m_snd[0].channel = 1;
        m_snd[0].length_mask = 0x3f;
        m_snd[1].channel = 2;
        m_snd[1].length_mask = 0x3f;
        m_snd[2].channel = 3;
        m_snd[2].length_mask = 0xff;
        m_snd[3].channel = 4;
        m_snd[3].length_mask = 0x3f;

        sound_w_internal(NR52, 0x00);
        m_wave_ram[0x0] = 0xac;
        m_wave_ram[0x1] = 0xdd;
        m_wave_ram[0x2] = 0xda;
        m_wave_ram[0x3] = 0x48;
        m_wave_ram[0x4] = 0x36;
        m_wave_ram[0x5] = 0x02;
        m_wave_ram[0x6] = 0xcf;
        m_wave_ram[0x7] = 0x16;
        m_wave_ram[0x8] = 0x2c;
        m_wave_ram[0x9] = 0x04;
        m_wave_ram[0xa] = 0xe5;
        m_wave_ram[0xb] = 0x2c;
        m_wave_ram[0xc] = 0xac;
        m_wave_ram[0xd] = 0xdd;
        m_wave_ram[0xe] = 0xda;
        m_wave_ram[0xf] = 0x48;
    }
    void tick_length(SOUND& snd) {
        if (snd.length_enabled) {
            snd.length = (snd.length + 1) & snd.length_mask;
            if (snd.length == 0) {
                snd.on = false;
                snd.length_counting = false;
            }
        }
    }

    int32_t calculate_next_sweep(SOUND& snd) {
        snd.sweep_neg_mode_used = (snd.sweep_direction < 0);
        const int32_t new_frequency =
            snd.frequency_shadow + snd.sweep_direction * (snd.frequency_shadow >> snd.sweep_shift);

        if (new_frequency > 0x7ff) {
            snd.on = false;
        }

        return new_frequency;
    }

    void apply_next_sweep(SOUND& snd) {
        const int32_t new_frequency = calculate_next_sweep(snd);

        if (snd.on && snd.sweep_shift > 0) {
            snd.frequency = uint16_t(new_frequency);
            snd.frequency_shadow = snd.frequency;
            snd.reg[3] = snd.frequency & 0xff;
            snd.reg[4] = (snd.reg[4] & ~0x7) | ((snd.frequency >> 8) & 0x7);
        }
    }

    void tick_sweep(SOUND& snd) {
        snd.sweep_count = (snd.sweep_count - 1) & 0x07;
        if (snd.sweep_count == 0) {
            snd.sweep_count = snd.sweep_time;

            if (snd.sweep_enabled && snd.sweep_time > 0) {
                apply_next_sweep(snd);
                calculate_next_sweep(snd);
            }
        }
    }

    void tick_envelope(SOUND& snd) {
        if (snd.envelope_enabled) {
            snd.envelope_count = (snd.envelope_count - 1) & 0x07;

            if (snd.envelope_count == 0) {
                snd.envelope_count = snd.envelope_time;

                if (snd.envelope_count) {
                    const int8_t new_envelope_value = snd.envelope_value + snd.envelope_direction;

                    if (new_envelope_value >= 0 && new_envelope_value <= 15) {
                        snd.envelope_value = new_envelope_value;
                    } else {
                        snd.envelope_enabled = false;
                    }
                }
            }
        }
    }

    bool dac_enabled(SOUND& snd) { return (snd.channel != 3) ? (snd.reg[2] & 0xf8) : (snd.reg[0] & 0x80); }

    void update_square_channel(SOUND& snd, int64_t cycles) {
        if (snd.on) {
            // compensate for leftover cycles
            snd.cycles_left += cycles;
            if (snd.cycles_left <= 0)
                return;

            cycles = snd.cycles_left >> 2;
            snd.cycles_left &= 3;
            uint16_t distance = 0x800 - snd.frequency_counter;
            if (cycles >= distance) {
                cycles -= distance;
                distance = 0x800 - snd.frequency;
                const uint32_t counter = uint32_t(1 + cycles / distance);

                snd.duty_count = (snd.duty_count + counter) & 0x07;
                snd.signal = bit(wave_duty_table[snd.duty], snd.duty_count);

                snd.frequency_counter = uint16_t(snd.frequency + cycles % distance);
            } else {
                snd.frequency_counter += uint16_t(cycles);
            }
        }
    }

    void update_wave_channel(SOUND& snd, int64_t cycles) {
        if (snd.on) {
            // compensate for leftover cycles
            snd.cycles_left += cycles;

            const uint8_t level = snd.level & 3;
            while (snd.cycles_left >= 2) {
                snd.cycles_left -= 2;

                // Calculate next state
                snd.frequency_counter = (snd.frequency_counter + 1) & 0x7ff;
                snd.sample_reading = false;
                if (snd.frequency_counter == 0x7ff) {
                    snd.offset = (snd.offset + 1) & 0x1f;
                }
                if (snd.frequency_counter == 0) {
                    // Read next sample
                    snd.sample_reading = true;
                    snd.current_sample = m_wave_ram[(snd.offset / 2)];
                    if (!(snd.offset & 0x01)) {
                        snd.current_sample >>= 4;
                    }
                    snd.current_sample &= 0x0f;

                    // Reload frequency counter
                    snd.frequency_counter = snd.frequency;
                }
            }
            snd.signal = level ? (snd.current_sample >> (level - 1)) : 0;
        }
    }

    void update_noise_channel(SOUND& snd, int64_t cycles) {
        snd.cycles_left += cycles;
        const int64_t period = noise_period_cycles();
        while (snd.cycles_left >= period) {
            snd.cycles_left -= period;

            // Using a Polynomial Counter (aka Linear Feedback Shift Register)
            // Channel 4 has a 15 bit counter so we need to shift the bits around accordingly.
            const uint16_t feedback = ((snd.noise_lfsr >> 1) ^ snd.noise_lfsr) & 1;
            snd.noise_lfsr = (snd.noise_lfsr >> 1) | (feedback << 14);
            if (snd.noise_short) {
                snd.noise_lfsr = (snd.noise_lfsr & ~(1 << 6)) | (feedback << 6);
            }
            snd.signal = bit(~snd.noise_lfsr, 0);
        }
    }

    int64_t noise_period_cycles() {
        static const int divisor[8] = {8, 16, 32, 48, 64, 80, 96, 112};
        return divisor[m_snd[3].reg[3] & 7] << (m_snd[3].reg[3] >> 4);
    }

    void wave_w(unsigned offset, uint8_t data) {
        if (m_snd[2].on) {
            if (m_snd[2].sample_reading) {
                m_wave_ram[(m_snd[2].offset / 2)] = data;
            }
        } else {
            m_wave_ram[offset] = data;
        }
    }

    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_WAVETABLE || m.region_id || m.image_size > 16)
            return false;
        for (unsigned i = 0; i < m.byte_count; ++i)
            wave_w(unsigned(m.address) + i, m.bytes[i]);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address > AUD3WF)
            return false;
        auto a = w.address;
        if (a >= AUD3W0)
            wave_w(a - AUD3W0, uint8_t(w.value));
        else if (m_snd_control.on || a == NR52 || a == NR11 || a == NR21 || a == NR31 || a == NR41)
            sound_w_internal(int(a), uint8_t(w.value));
        return true;
    }
    void corrupt_wave_ram() {
        if (m_snd[2].offset < 4) {
            m_wave_ram[0x0] = m_wave_ram[(m_snd[2].offset / 2)];
        } else {
            for (int i = 0; i < 4; i++) {
                m_wave_ram[i] = m_wave_ram[((m_snd[2].offset / 2) & ~0x03) + i];
            }
        }
    }

    void sound_w_internal(int offset, uint8_t data) {
        /* Store the value */
        const uint8_t old_data = m_snd_regs[offset];

        if (m_snd_control.on) {
            m_snd_regs[offset] = data;
        }

        switch (offset) {
        /*MODE 1 */
        case NR10: /* Sweep (R/W) */
            m_snd[0].reg[0] = data;
            m_snd[0].sweep_shift = data & 0x7;
            m_snd[0].sweep_direction = bit(data, 3) ? -1 : 1;
            m_snd[0].sweep_time = (data & 0x70) >> 4;
            if (bit(old_data, 3) && bit(~data, 3) && m_snd[0].sweep_neg_mode_used) {
                m_snd[0].on = false;
            }
            break;
        case NR11: /* Sound length/Wave pattern duty (R/W) */
            m_snd[0].reg[1] = data;
            if (m_snd_control.on) {
                m_snd[0].duty = (data & 0xc0) >> 6;
            }
            m_snd[0].length = data & 0x3f;
            m_snd[0].length_counting = true;
            break;
        case NR12: /* Envelope (R/W) */
            m_snd[0].reg[2] = data;
            m_snd[0].envelope_value = data >> 4;
            m_snd[0].envelope_direction = bit(data, 3) ? 1 : -1;
            m_snd[0].envelope_time = data & 0x07;
            if (!dac_enabled(m_snd[0])) {
                m_snd[0].on = false;
            }
            break;
        case NR13: /* Frequency lo (R/W) */
            m_snd[0].reg[3] = data;
            // Only enabling the frequency line breaks blarggs's sound test #5
            // This condition may not be correct
            if (!m_snd[0].sweep_enabled) {
                m_snd[0].frequency = ((m_snd[0].reg[4] & 0x7) << 8) | m_snd[0].reg[3];
            }
            break;
        case NR14: /* Frequency hi / Initialize (R/W) */
            m_snd[0].reg[4] = data;
            {
                const bool length_was_enabled = m_snd[0].length_enabled;

                m_snd[0].length_enabled = bit(data, 6);
                m_snd[0].frequency = ((m_snd_regs[NR14] & 0x7) << 8) | m_snd[0].reg[3];

                if (!length_was_enabled && !(m_snd_control.cycles & FRAME_CYCLES) &&
                    m_snd[0].length_counting) {
                    if (m_snd[0].length_enabled) {
                        tick_length(m_snd[0]);
                    }
                }

                if (bit(data, 7)) {
                    m_snd[0].on = true;
                    m_snd[0].envelope_enabled = true;
                    m_snd[0].envelope_value = m_snd[0].reg[2] >> 4;
                    m_snd[0].envelope_count = m_snd[0].envelope_time;
                    m_snd[0].sweep_count = m_snd[0].sweep_time;
                    m_snd[0].sweep_neg_mode_used = false;
                    m_snd[0].signal = 0;
                    m_snd[0].length_counting = true;
                    m_snd[0].frequency = ((m_snd[0].reg[4] & 0x7) << 8) | m_snd[0].reg[3];
                    m_snd[0].frequency_counter = m_snd[0].frequency;
                    m_snd[0].frequency_shadow = m_snd[0].frequency;
                    m_snd[0].cycles_left = 0;
                    m_snd[0].duty_count = 0;
                    m_snd[0].sweep_enabled = (m_snd[0].sweep_shift != 0) || (m_snd[0].sweep_time != 0);
                    if (!dac_enabled(m_snd[0])) {
                        m_snd[0].on = false;
                    }
                    if (m_snd[0].sweep_shift > 0) {
                        calculate_next_sweep(m_snd[0]);
                    }

                    if (m_snd[0].length == 0 && m_snd[0].length_enabled &&
                        !(m_snd_control.cycles & FRAME_CYCLES)) {
                        tick_length(m_snd[0]);
                    }
                } else {
                    // This condition may not be correct
                    if (!m_snd[0].sweep_enabled) {
                        m_snd[0].frequency = ((m_snd[0].reg[4] & 0x7) << 8) | m_snd[0].reg[3];
                    }
                }
            }
            break;

        /*MODE 2 */
        case NR21: /* Sound length/Wave pattern duty (R/W) */
            m_snd[1].reg[1] = data;
            if (m_snd_control.on) {
                m_snd[1].duty = (data & 0xc0) >> 6;
            }
            m_snd[1].length = data & 0x3f;
            m_snd[1].length_counting = true;
            break;
        case NR22: /* Envelope (R/W) */
            m_snd[1].reg[2] = data;
            m_snd[1].envelope_value = data >> 4;
            m_snd[1].envelope_direction = bit(data, 3) ? 1 : -1;
            m_snd[1].envelope_time = data & 0x07;
            if (!dac_enabled(m_snd[1])) {
                m_snd[1].on = false;
            }
            break;
        case NR23: /* Frequency lo (R/W) */
            m_snd[1].reg[3] = data;
            m_snd[1].frequency = ((m_snd[1].reg[4] & 0x7) << 8) | m_snd[1].reg[3];
            break;
        case NR24: /* Frequency hi / Initialize (R/W) */
            m_snd[1].reg[4] = data;
            {
                const bool length_was_enabled = m_snd[1].length_enabled;

                m_snd[1].length_enabled = bit(data, 6);

                if (!length_was_enabled && !(m_snd_control.cycles & FRAME_CYCLES) &&
                    m_snd[1].length_counting) {
                    if (m_snd[1].length_enabled) {
                        tick_length(m_snd[1]);
                    }
                }

                if (bit(data, 7)) {
                    m_snd[1].on = true;
                    m_snd[1].envelope_enabled = true;
                    m_snd[1].envelope_value = m_snd[1].reg[2] >> 4;
                    m_snd[1].envelope_count = m_snd[1].envelope_time;
                    m_snd[1].frequency = ((m_snd[1].reg[4] & 0x7) << 8) | m_snd[1].reg[3];
                    m_snd[1].frequency_counter = m_snd[1].frequency;
                    m_snd[1].cycles_left = 0;
                    m_snd[1].duty_count = 0;
                    m_snd[1].signal = 0;
                    m_snd[1].length_counting = true;

                    if (!dac_enabled(m_snd[1])) {
                        m_snd[1].on = false;
                    }

                    if (m_snd[1].length == 0 && m_snd[1].length_enabled &&
                        !(m_snd_control.cycles & FRAME_CYCLES)) {
                        tick_length(m_snd[1]);
                    }
                } else {
                    m_snd[1].frequency = ((m_snd[1].reg[4] & 0x7) << 8) | m_snd[1].reg[3];
                }
            }
            break;

        /*MODE 3 */
        case NR30: /* Sound On/Off (R/W) */
            m_snd[2].reg[0] = data;

            if (!dac_enabled(m_snd[2])) {
                m_snd[2].on = false;
            }
            break;
        case NR31: /* Sound Length (R/W) */
            m_snd[2].reg[1] = data;
            m_snd[2].length = data;
            m_snd[2].length_counting = true;
            break;
        case NR32: /* Select Output Level */
            m_snd[2].reg[2] = data;
            m_snd[2].level = (data & 0xe0) >> 5;
            break;
        case NR33: /* Frequency lo (W) */
            m_snd[2].reg[3] = data;
            m_snd[2].frequency = ((m_snd[2].reg[4] & 0x7) << 8) | m_snd[2].reg[3];
            break;
        case NR34: /* Frequency hi / Initialize (W) */
            m_snd[2].reg[4] = data;
            {
                const bool length_was_enabled = m_snd[2].length_enabled;

                m_snd[2].length_enabled = bit(data, 6);

                if (!length_was_enabled && !(m_snd_control.cycles & FRAME_CYCLES) &&
                    m_snd[2].length_counting) {
                    if (m_snd[2].length_enabled) {
                        tick_length(m_snd[2]);
                    }
                }

                if (bit(data, 7)) {
                    if (m_snd[2].on && m_snd[2].frequency_counter == 0x7ff) {
                        corrupt_wave_ram();
                    }
                    m_snd[2].on = true;
                    m_snd[2].offset = 0;
                    m_snd[2].duty = 1;
                    m_snd[2].duty_count = 0;
                    m_snd[2].length_counting = true;
                    m_snd[2].frequency = ((m_snd[2].reg[4] & 0x7) << 8) | m_snd[2].reg[3];
                    m_snd[2].frequency_counter = m_snd[2].frequency;
                    // There is a tiny bit of delay in starting up the wave channel
                    m_snd[2].cycles_left = -6;
                    m_snd[2].current_sample = 0;
                    m_snd[2].sample_reading = false;

                    if (!dac_enabled(m_snd[2])) {
                        m_snd[2].on = false;
                    }

                    if (m_snd[2].length == 0 && m_snd[2].length_enabled &&
                        !(m_snd_control.cycles & FRAME_CYCLES)) {
                        tick_length(m_snd[2]);
                    }
                } else {
                    m_snd[2].frequency = ((m_snd[2].reg[4] & 0x7) << 8) | m_snd[2].reg[3];
                }
            }
            break;

        /*MODE 4 */
        case NR41: /* Sound Length (R/W) */
            m_snd[3].reg[1] = data;
            m_snd[3].length = data & 0x3f;
            m_snd[3].length_counting = true;
            break;
        case NR42: /* Envelope (R/W) */
            m_snd[3].reg[2] = data;
            m_snd[3].envelope_value = data >> 4;
            m_snd[3].envelope_direction = bit(data, 3) ? 1 : -1;
            m_snd[3].envelope_time = data & 0x07;
            if (!dac_enabled(m_snd[3])) {
                m_snd[3].on = false;
            }
            break;
        case NR43: /* Polynomial Counter/Frequency */
            m_snd[3].reg[3] = data;
            m_snd[3].noise_short = bit(data, 3);
            break;
        case NR44: /* Counter/Consecutive / Initialize (R/W)  */
            m_snd[3].reg[4] = data;
            {
                const bool length_was_enabled = m_snd[3].length_enabled;

                m_snd[3].length_enabled = bit(data, 6);

                if (!length_was_enabled && !(m_snd_control.cycles & FRAME_CYCLES) &&
                    m_snd[3].length_counting) {
                    if (m_snd[3].length_enabled) {
                        tick_length(m_snd[3]);
                    }
                }

                if (bit(data, 7)) {
                    m_snd[3].on = true;
                    m_snd[3].envelope_enabled = true;
                    m_snd[3].envelope_value = m_snd[3].reg[2] >> 4;
                    m_snd[3].envelope_count = m_snd[3].envelope_time;
                    m_snd[3].frequency_counter = 0;
                    m_snd[3].cycles_left = noise_period_cycles();
                    m_snd[3].signal = 0;
                    m_snd[3].noise_lfsr = 0x7fff;
                    m_snd[3].length_counting = true;

                    if (!dac_enabled(m_snd[3])) {
                        m_snd[3].on = false;
                    }

                    if (m_snd[3].length == 0 && m_snd[3].length_enabled &&
                        !(m_snd_control.cycles & FRAME_CYCLES)) {
                        tick_length(m_snd[3]);
                    }
                }
            }
            break;

        /* CONTROL */
        case NR50: /* Channel Control / On/Off / Volume (R/W)  */
            m_snd_control.vol_left = data & 0x7;
            m_snd_control.vol_right = (data & 0x70) >> 4;
            break;
        case NR51: /* Selection of Sound Output Terminal */
            m_snd_control.chan_right[0] = bit(data, 0);
            m_snd_control.chan_left[0] = bit(data, 4);
            m_snd_control.chan_right[1] = bit(data, 1);
            m_snd_control.chan_left[1] = bit(data, 5);
            m_snd_control.chan_right[2] = bit(data, 2);
            m_snd_control.chan_left[2] = bit(data, 6);
            m_snd_control.chan_right[3] = bit(data, 3);
            m_snd_control.chan_left[3] = bit(data, 7);
            break;
        case NR52: // Sound On/Off (R/W)
            // Only bit 7 is writable, writing to bits 0-3 does NOT enable or disable sound. They are
            // read-only.
            if (bit(~data, 7)) {
                // On DMG the length counters are not affected and not clocked
                // powering off should actually clear all registers
                apu_power_off();
            } else {
                if (!m_snd_control.on) {
                    // When switching on, the next step should be 0.
                    m_snd_control.cycles |= 7 * FRAME_CYCLES;
                }
            }
            m_snd_control.on = bit(data, 7);
            m_snd_regs[NR52] = data & 0x80;
            break;
        }
    }
    void apu_power_off() {
        sound_w_internal(NR10, 0x00);
        m_snd[0].duty = 0;
        m_snd_regs[NR11] = 0;
        sound_w_internal(NR12, 0x00);
        sound_w_internal(NR13, 0x00);
        sound_w_internal(NR14, 0x00);
        m_snd[0].frequency_shadow = 0;
        m_snd[0].length_counting = false;
        m_snd[0].sweep_neg_mode_used = false;

        m_snd_regs[NR21] = 0;
        sound_w_internal(NR22, 0x00);
        sound_w_internal(NR23, 0x00);
        sound_w_internal(NR24, 0x00);
        m_snd[1].length_counting = false;

        sound_w_internal(NR30, 0x00);
        sound_w_internal(NR32, 0x00);
        sound_w_internal(NR33, 0x00);
        sound_w_internal(NR34, 0x00);
        m_snd[2].length_counting = false;
        m_snd[2].current_sample = 0;

        m_snd_regs[NR41] = 0;
        sound_w_internal(NR42, 0x00);
        sound_w_internal(NR43, 0x00);
        sound_w_internal(NR44, 0x00);
        m_snd[3].length_counting = false;
        m_snd[3].cycles_left = noise_period_cycles();

        m_snd[0].on = false;
        m_snd[1].on = false;
        m_snd[2].on = false;
        m_snd[3].on = false;

        for (int i = NR44 + 1; i < NR52; i++) {
            sound_w_internal(i, 0x00);
        }
    }
    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        if (!m_snd_control.on) {
            out[0] = out[1] = 0;
            return;
        }
        int left = 0, right = 0;
        for (int i = 0; i < 4; i++) {
            const auto& s = m_snd[i];
            if (!s.on)
                continue;
            int value = 15 - 2 * s.signal * (i == 2 ? 1 : s.envelope_value);
            if (m_snd_control.chan_left[i])
                left += value;
            if (m_snd_control.chan_right[i])
                right += value;
            if (peaks) {
                if (m_snd_control.chan_left[i])
                    peaks[i][0] = std::max(peaks[i][0], std::abs(float(value * (1 + m_snd_control.vol_left))) / 480);
                if (m_snd_control.chan_right[i])
                    peaks[i][1] = std::max(peaks[i][1], std::abs(float(value * (1 + m_snd_control.vol_right))) / 480);
            }
        }
        out[0] = float(left * (1 + m_snd_control.vol_left)) / 480;
        out[1] = float(right * (1 + m_snd_control.vol_right)) / 480;
        update_square_channel(m_snd[0], divider);
        update_square_channel(m_snd[1], divider);
        update_wave_channel(m_snd[2], divider);
        update_noise_channel(m_snd[3], divider);
        m_snd_control.cycles += divider;
        if (m_snd_control.cycles % FRAME_CYCLES == 0) {
            auto step = (m_snd_control.cycles / FRAME_CYCLES) & 7;
            if (step == 2 || step == 6)
                tick_sweep(m_snd[0]);
            if (!(step & 1))
                for (auto& s : m_snd)
                    tick_length(s);
            if (step == 7)
                for (auto i : {0, 1, 3})
                    tick_envelope(m_snd[i]);
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn dmg_entry = Native<Dmg>::entry;
} // namespace vgm
