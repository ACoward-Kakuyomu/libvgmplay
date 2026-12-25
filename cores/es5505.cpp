// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 es5506.cpp/.h, Copyright Aaron Giles.
// VGM byte addressing, banking and PCM timing.
#include "native.hpp"
#include <array>
#include <vector>
#include <stdexcept>
namespace vgm {
namespace {
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;
static constexpr u32 FINE_FILTER_BIT = 16;
static constexpr u32 FILTER_BIT = 12;
static constexpr u32 FILTER_SHIFT = FINE_FILTER_BIT - FILTER_BIT;

static constexpr u32 ULAW_MAXBITS = 8;
enum : u16 {
    CONTROL_BS1 = 0x8000,
    CONTROL_BS0 = 0x4000,
    CONTROL_CMPD = 0x2000,
    CONTROL_CA2 = 0x1000,
    CONTROL_CA1 = 0x0800,
    CONTROL_CA0 = 0x0400,
    CONTROL_LP4 = 0x0200,
    CONTROL_LP3 = 0x0100,
    CONTROL_IRQ = 0x0080,
    CONTROL_DIR = 0x0040,
    CONTROL_IRQE = 0x0020,
    CONTROL_BLE = 0x0010,
    CONTROL_LPE = 0x0008,
    CONTROL_LEI = 0x0004,
    CONTROL_STOP1 = 0x0002,
    CONTROL_STOP0 = 0x0001,

    CONTROL_BSMASK = (CONTROL_BS1 | CONTROL_BS0),
    CONTROL_CAMASK = (CONTROL_CA2 | CONTROL_CA1 | CONTROL_CA0),
    CONTROL_LPMASK = (CONTROL_LP4 | CONTROL_LP3),
    CONTROL_LOOPMASK = (CONTROL_BLE | CONTROL_LPE),
    CONTROL_STOPMASK = (CONTROL_STOP1 | CONTROL_STOP0),

    // ES5505 has sightly different control bit
    CONTROL_5505_LP4 = 0x0800,
    CONTROL_5505_LP3 = 0x0400,
    CONTROL_5505_CA1 = 0x0200,
    CONTROL_5505_CA0 = 0x0100,

    CONTROL_5505_LPMASK = (CONTROL_5505_LP4 | CONTROL_5505_LP3),
    CONTROL_5505_CAMASK = (CONTROL_5505_CA1 | CONTROL_5505_CA0)
};

struct Ensoniq {
    static constexpr unsigned channels = 12, LP3 = 1, LP4 = 2, VOLUME_ACC_BIT = 20, ADDRESS_FRAC_BIT = 11,
                              VOLUME_BIT_ES5506 = 16;
    static constexpr auto caps = VGM_CAP_REG8 | VGM_CAP_REG16 | VGM_CAP_ROM | VGM_CAP_BANK |
                                 VGM_CAP_MULTI_OUTPUT | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_ES5505, 0, caps};
    static constexpr vgm_chip_support_v1 variants[]{support, {VGM_CHIP_ES5505, VGM_VARIANT_ES5506, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       2,
                                                       "mame.es5505",
                                                       "MAME ES5505 / ES5506",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       variants};
    struct es550x_voice {

        // external state
        u32 control = 0;   // control register
        u64 freqcount = 0; // frequency count register
        u64 start = 0;     // start register
        u32 lvol = 0;      // left volume register
        u64 end = 0;       // end register
        u32 lvramp = 0;    // left volume ramp register
        u64 accum = 0;     // accumulator register
        u32 rvol = 0;      // right volume register
        u32 rvramp = 0;    // right volume ramp register
        u32 ecount = 0;    // envelope count register
        u32 k2 = 0;        // k2 register
        u32 k2ramp = 0;    // k2 ramp register
        u32 k1 = 0;        // k1 register
        u32 k1ramp = 0;    // k1 ramp register
        s32 o4n1 = 0;      // filter storage O4(n-1)
        s32 o3n1 = 0;      // filter storage O3(n-1)
        s32 o3n2 = 0;      // filter storage O3(n-2)
        s32 o2n1 = 0;      // filter storage O2(n-1)
        s32 o2n2 = 0;      // filter storage O2(n-2)
        s32 o1n1 = 0;      // filter storage O1(n-1)
        u64 exbank = 0;    // external address bank

        // internal state
        u8 filtcount = 0; // filter count
    };
    std::array<es550x_voice, 32> m_voice{};
    std::array<std::vector<u8>, 4> rom;
    std::array<s64, channels> mix{}, sum{};
    struct Contribution {
        unsigned voice, bus;
        s64 left, right;
    };
    std::array<Contribution, 32> held{};
    unsigned held_count{};
    std::array<std::array<s64, channels>, 32> partial{};
    std::vector<s16> m_ulaw_lookup;
    std::vector<u32> m_volume_lookup;
    u32 m_volume_shift{}, m_volume_acc_shift{}, m_current_page{}, latch{};
    u64 m_address_acc_mask{};
    unsigned outputs{}, divider{}, active{}, requested{}, cycles{}, elapsed{};
    bool six{};
    static bool flags(u64 n) { return n >= 1 && n <= 6; }
    bool configure(u32 variant, u64 n) {
        six = variant == VGM_VARIANT_ES5506;
        if (!n || (!six && n > 4))
            return false;
        outputs = 2 * unsigned(n);
        m_address_acc_mask = six ? 0xffffffffu : 0x7fffffffu;
        return true;
    }
    void set_clock(u32 clock) { divider = 16 * ((clock - 1) / 16000000 + 1); }
    void roles(u32* out) const {
        for (unsigned i = 0; i < outputs; ++i)
            out[i] = i % 2 ? VGM_OUTPUT_RIGHT : VGM_OUTPUT_LEFT;
    }
    void reset() {
        for (auto& bank : rom)
            bank.clear();
        mix = {};
        held_count = 0;
        sum = {};
        partial = {};
        m_voice = {};
        m_current_page = latch = cycles = elapsed = 0;
        active = requested = 32;
        compute_tables(six ? 16 : 8, 4, six ? 8 : 4);
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id >= (six ? 4u : 2u) || m.image_size > UINT32_MAX)
            return false;
        auto& bytes = rom[m.region_id];
        bytes.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), bytes.data() + m.address);
        return true;
    }
    u64 get_address_acc_shifted_val(u64 v, unsigned bias = 0) const { return v << ((six ? 0 : 2) - bias); }
    unsigned get_lp(u32 v) const { return (v >> (six ? 8 : 10)) & 3; }
    void set_active(u32 v) {
        requested = (v & 31) + 1;
        if (!cycles)
            active = requested;
    }
    void compute_tables(u32 total_volume_bit, u32 exponent_bit, u32 mantissa_bit) {
        // allocate ulaw lookup table
        m_ulaw_lookup.resize(1 << ULAW_MAXBITS);

        // generate ulaw lookup table
        for (int i = 0; i < (1 << ULAW_MAXBITS); i++) {
            const u16 rawval = (i << (16 - ULAW_MAXBITS)) | (1 << (15 - ULAW_MAXBITS));
            const u8 exponent = rawval >> 13;
            u32 mantissa = (rawval << 3) & 0xffff;

            if (exponent == 0)
                m_ulaw_lookup[i] = s16(mantissa) >> 7;
            else {
                mantissa = (mantissa >> 1) | (~mantissa & 0x8000);
                m_ulaw_lookup[i] = s16(mantissa) >> (7 - exponent);
            }
        }

        const u32 volume_bit = (exponent_bit + mantissa_bit);
        m_volume_shift = total_volume_bit - volume_bit;
        const u32 volume_len = 1 << volume_bit;
        // allocate volume lookup table
        m_volume_lookup.resize(volume_len);

        // generate volume lookup table
        const u32 exponent_shift = 1 << exponent_bit;
        const u32 exponent_mask = exponent_shift - 1;

        const u32 mantissa_len = (1 << mantissa_bit);
        const u32 mantissa_mask = (mantissa_len - 1);
        const u32 mantissa_shift = exponent_shift - mantissa_bit - 1;

        for (u32 i = 0; i < volume_len; i++) {
            const u32 exponent = (i >> mantissa_bit) & exponent_mask;
            const u32 mantissa = (i & mantissa_mask) | mantissa_len;

            m_volume_lookup[i] = (mantissa << mantissa_shift) >> (exponent_shift - exponent);
        }
        m_volume_acc_shift = (16 + exponent_mask) - VOLUME_ACC_BIT;

        // init the voices
        for (int j = 0; j < 32; j++) {
            m_voice[j].control = CONTROL_STOPMASK;
            m_voice[j].lvol = (1 << (total_volume_bit - 1));
            m_voice[j].rvol = (1 << (total_volume_bit - 1));
        }
    }
    inline s32 interpolate(s32 sample1, s32 sample2, u64 accum) {
        const u32 shifted = 1 << ADDRESS_FRAC_BIT;
        const u32 mask = shifted - 1;
        accum &= mask & m_address_acc_mask;
        return (sample1 * (s32)(shifted - accum) + sample2 * (s32)(accum)) >> ADDRESS_FRAC_BIT;
    }

    // apply lowpass/highpass result
    static inline s32 apply_lowpass(s32 out, s32 cutoff, s32 in) {
        return s32((s64(cutoff >> FILTER_SHIFT) * (s64(out) - in) / (1 << FILTER_BIT)) + in);
    }

    static inline s32 apply_highpass(s32 out, s32 cutoff, s32 in, s32 prev) {
        return s32(s64(out) - prev + (s64(cutoff >> FILTER_SHIFT) * in) / (1 << (FILTER_BIT + 1)) + in / 2);
    }

    // update poles from outputs
    static inline void update_pole(s32& pole, s32 sample) { pole = sample; }

    static inline void update_2_pole(s32& prev, s32& pole, s32 sample) {
        prev = pole;
        pole = sample;
    }

    inline void apply_filters(es550x_voice* voice, s32& sample) {
        // pole 1 is always low-pass using K1
        sample = apply_lowpass(sample, voice->k1, voice->o1n1);
        update_pole(voice->o1n1, sample);

        // pole 2 is always low-pass using K1
        sample = apply_lowpass(sample, voice->k1, voice->o2n1);
        update_2_pole(voice->o2n2, voice->o2n1, sample);

        // remaining poles depend on the current filter setting
        switch (get_lp(voice->control)) {
        case 0:
            // pole 3 is high-pass using K2
            sample = apply_highpass(sample, voice->k2, voice->o3n1, voice->o2n2);
            update_2_pole(voice->o3n2, voice->o3n1, sample);

            // pole 4 is high-pass using K2
            sample = apply_highpass(sample, voice->k2, voice->o4n1, voice->o3n2);
            update_pole(voice->o4n1, sample);
            break;

        case LP3:
            // pole 3 is low-pass using K1
            sample = apply_lowpass(sample, voice->k1, voice->o3n1);
            update_2_pole(voice->o3n2, voice->o3n1, sample);

            // pole 4 is high-pass using K2
            sample = apply_highpass(sample, voice->k2, voice->o4n1, voice->o3n2);
            update_pole(voice->o4n1, sample);
            break;

        case LP4:
            // pole 3 is low-pass using K2
            sample = apply_lowpass(sample, voice->k2, voice->o3n1);
            update_2_pole(voice->o3n2, voice->o3n1, sample);

            // pole 4 is low-pass using K2
            sample = apply_lowpass(sample, voice->k2, voice->o4n1);
            update_pole(voice->o4n1, sample);
            break;

        case LP3 | LP4:
            // pole 3 is low-pass using K1
            sample = apply_lowpass(sample, voice->k1, voice->o3n1);
            update_2_pole(voice->o3n2, voice->o3n1, sample);

            // pole 4 is low-pass using K2
            sample = apply_lowpass(sample, voice->k2, voice->o4n1);
            update_pole(voice->o4n1, sample);
            break;
        }
    }
    inline void six_update_envelopes(es550x_voice* voice) {
        const u32 volume_max = (1 << VOLUME_BIT_ES5506) - 1;
        // decrement the envelope counter
        voice->ecount--;

        // ramp left volume
        if (voice->lvramp) {
            voice->lvol += (int8_t)voice->lvramp;
            if ((s32)voice->lvol < 0)
                voice->lvol = 0;
            else if (voice->lvol > volume_max)
                voice->lvol = volume_max;
        }

        // ramp right volume
        if (voice->rvramp) {
            voice->rvol += (int8_t)voice->rvramp;
            if ((s32)voice->rvol < 0)
                voice->rvol = 0;
            else if (voice->rvol > volume_max)
                voice->rvol = volume_max;
        }

        // ramp k1 filter constant
        if (voice->k1ramp && ((s32)voice->k1ramp >= 0 || !(voice->filtcount & 7))) {
            voice->k1 += (int8_t)voice->k1ramp;
            if ((s32)voice->k1 < 0)
                voice->k1 = 0;
            else if (voice->k1 > 0xffff)
                voice->k1 = 0xffff;
        }

        // ramp k2 filter constant
        if (voice->k2ramp && ((s32)voice->k2ramp >= 0 || !(voice->filtcount & 7))) {
            voice->k2 += (int8_t)voice->k2ramp;
            if ((s32)voice->k2 < 0)
                voice->k2 = 0;
            else if (voice->k2 > 0xffff)
                voice->k2 = 0xffff;
        }

        // update the filter constant counter
        voice->filtcount++;
    }

    inline void six_check_for_end_forward(es550x_voice* voice, u64& accum) {
        // are we past the end?
        if (accum > voice->end && !(voice->control & CONTROL_LEI)) {
            // generate interrupt if required
            if (voice->control & CONTROL_IRQE)
                voice->control |= CONTROL_IRQ;

            // handle the different types of looping
            switch (voice->control & CONTROL_LOOPMASK) {
            // non-looping
            case 0:
                voice->control |= CONTROL_STOP0;
                break;

            // uni-directional looping
            case CONTROL_LPE:
                accum = (voice->start + (accum - voice->end)) & m_address_acc_mask;
                break;

            // trans-wave looping
            case CONTROL_BLE:
                accum = (voice->start + (accum - voice->end)) & m_address_acc_mask;
                voice->control = (voice->control & ~CONTROL_LOOPMASK) | CONTROL_LEI;
                break;

            // bi-directional looping
            case CONTROL_LPE | CONTROL_BLE:
                accum = (voice->end - (accum - voice->end)) & m_address_acc_mask;
                voice->control ^= CONTROL_DIR;
                break;
            }
        }
    }

    inline void six_check_for_end_reverse(es550x_voice* voice, u64& accum) {
        // are we past the end?
        if (accum < voice->start && !(voice->control & CONTROL_LEI)) {
            // generate interrupt if required
            if (voice->control & CONTROL_IRQE)
                voice->control |= CONTROL_IRQ;

            // handle the different types of looping
            switch (voice->control & CONTROL_LOOPMASK) {
            // non-looping
            case 0:
                voice->control |= CONTROL_STOP0;
                break;

            // uni-directional looping
            case CONTROL_LPE:
                accum = (voice->end - (voice->start - accum)) & m_address_acc_mask;
                break;

            // trans-wave looping
            case CONTROL_BLE:
                accum = (voice->end - (voice->start - accum)) & m_address_acc_mask;
                voice->control = (voice->control & ~CONTROL_LOOPMASK) | CONTROL_LEI;
                break;

            // bi-directional looping
            case CONTROL_LPE | CONTROL_BLE:
                accum = (voice->start + (voice->start - accum)) & m_address_acc_mask;
                voice->control ^= CONTROL_DIR;
                break;
            }
        }
    }

    // ES5505 : BLE is ignored when LPE = 0
    inline void five_check_for_end_forward(es550x_voice* voice, u64& accum) {
        // are we past the end?
        if (accum > voice->end) {
            // generate interrupt if required
            if (voice->control & CONTROL_IRQE)
                voice->control |= CONTROL_IRQ;

            // handle the different types of looping
            switch (voice->control & CONTROL_LOOPMASK) {
            // non-looping
            case 0:
            case CONTROL_BLE:
                voice->control |= CONTROL_STOP0;
                break;

            // uni-directional looping
            case CONTROL_LPE:
                accum = (voice->start + (accum - voice->end)) & m_address_acc_mask;
                break;

            // bi-directional looping
            case CONTROL_LPE | CONTROL_BLE:
                accum = (voice->end - (accum - voice->end)) & m_address_acc_mask;
                voice->control ^= CONTROL_DIR;
                break;
            }
        }
    }

    inline void five_check_for_end_reverse(es550x_voice* voice, u64& accum) {
        // are we past the end?
        if (accum < voice->start) {
            // generate interrupt if required
            if (voice->control & CONTROL_IRQE)
                voice->control |= CONTROL_IRQ;

            // handle the different types of looping
            switch (voice->control & CONTROL_LOOPMASK) {
            // non-looping
            case 0:
            case CONTROL_BLE:
                voice->control |= CONTROL_STOP0;
                break;

            // uni-directional looping
            case CONTROL_LPE:
                accum = (voice->end - (voice->start - accum)) & m_address_acc_mask;
                break;

            // bi-directional looping
            case CONTROL_LPE | CONTROL_BLE:
                accum = (voice->start + (voice->start - accum)) & m_address_acc_mask;
                voice->control ^= CONTROL_DIR;
                break;
            }
        }
    }
    inline void six_reg_write_low(es550x_voice* voice, unsigned offset, u32 data) {
        switch (offset) {
        case 0x00 / 8: // CR
            voice->control = data & 0xffff;

            break;

        case 0x08 / 8: // FC
            voice->freqcount = get_address_acc_shifted_val(data & 0x1ffff);

            break;

        case 0x10 / 8:                   // LVOL
            voice->lvol = data & 0xffff; // low 4 bit is used for finer envelope control

            break;

        case 0x18 / 8: // LVRAMP
            voice->lvramp = (data & 0xff00) >> 8;

            break;

        case 0x20 / 8:                   // RVOL
            voice->rvol = data & 0xffff; // low 4 bit is used for finer envelope control

            break;

        case 0x28 / 8: // RVRAMP
            voice->rvramp = (data & 0xff00) >> 8;

            break;

        case 0x30 / 8: // ECOUNT
            voice->ecount = data & 0x1ff;
            voice->filtcount = 0;

            break;

        case 0x38 / 8:                 // K2
            voice->k2 = data & 0xffff; // low 4 bit is used for finer envelope control

            break;

        case 0x40 / 8: // K2RAMP
            voice->k2ramp = ((data & 0xff00) >> 8) | ((data & 0x0001) << 31);

            break;

        case 0x48 / 8:                 // K1
            voice->k1 = data & 0xffff; // low 4 bit is used for finer envelope control

            break;

        case 0x50 / 8: // K1RAMP
            voice->k1ramp = ((data & 0xff00) >> 8) | ((data & 0x0001) << 31);

            break;

        case 0x58 / 8: // ACTV
        {
            set_active(data);

            break;
        }

        case 0x60 / 8: // MODE
            // [4:3] = 00 : Single, Master, Early address mode
            // [4:3] = 01 : Single, Master, Normal address mode
            // [4:3] = 10 : Dual, Slave, Normal address mode
            // [4:3] = 11 : Dual, Master, Normal address mode

            break;

        case 0x68 / 8: // PAR - read only
        case 0x70 / 8: // IRQV - read only
            break;

        case 0x78 / 8: // PAGE
            m_current_page = data & 0x7f;
            break;
        }
    }

    inline void six_reg_write_high(es550x_voice* voice, unsigned offset, u32 data) {
        switch (offset) {
        case 0x00 / 8: // CR
            voice->control = data & 0xffff;

            break;

        case 0x08 / 8: // START
            voice->start = get_address_acc_shifted_val(data & 0xfffff800);

            break;

        case 0x10 / 8: // END
            voice->end = get_address_acc_shifted_val(data & 0xffffff80);

            break;

        case 0x18 / 8: // ACCUM
            voice->accum = get_address_acc_shifted_val(data);

            break;

        case 0x20 / 8: // O4(n-1); TODO: 16.1 signed fixed point according to datasheet
            voice->o4n1 = s32(data << 14) >> 14;

            break;

        case 0x28 / 8: // O3(n-1)
            voice->o3n1 = s32(data << 14) >> 14;

            break;

        case 0x30 / 8: // O3(n-2)
            voice->o3n2 = s32(data << 14) >> 14;

            break;

        case 0x38 / 8: // O2(n-1)
            voice->o2n1 = s32(data << 14) >> 14;

            break;

        case 0x40 / 8: // O2(n-2)
            voice->o2n2 = s32(data << 14) >> 14;

            break;

        case 0x48 / 8: // O1(n-1)
            voice->o1n1 = s32(data << 14) >> 14;

            break;

        case 0x50 / 8: // W_ST

            break;

        case 0x58 / 8: // W_END

            break;

        case 0x60 / 8: // LR_END

            break;

        case 0x68 / 8: // PAR - read only
        case 0x70 / 8: // IRQV - read only
            break;

        case 0x78 / 8: // PAGE
            m_current_page = data & 0x7f;
            break;
        }
    }

    inline void five_reg_write_low(es550x_voice* voice, unsigned offset, u16 data, u16 mem_mask) {
        switch (offset) {
        case 0x00:                    // CR
            voice->control |= 0xf000; // bit 15-12 always 1
            if ((mem_mask & 0xff)) {

                voice->control &= ~0x00ff;

                voice->control |= (data & 0x00ff);
            }
            if ((mem_mask & 0xff00))
                voice->control = (voice->control & ~0x0f00) | (data & 0x0f00);

            break;

        case 0x01: // FC
            if ((mem_mask & 0xff))
                voice->freqcount = (voice->freqcount & ~get_address_acc_shifted_val(0x00fe, 1)) |
                                   (get_address_acc_shifted_val((data & 0x00fe), 1));
            if ((mem_mask & 0xff00))
                voice->freqcount = (voice->freqcount & ~get_address_acc_shifted_val(0xff00, 1)) |
                                   (get_address_acc_shifted_val((data & 0xff00), 1));

            break;

        case 0x02: // STRT (hi)
            if ((mem_mask & 0xff))
                voice->start = (voice->start & ~get_address_acc_shifted_val(0x00ff0000)) |
                               (get_address_acc_shifted_val((data & 0x00ff) << 16));
            if ((mem_mask & 0xff00))
                voice->start = (voice->start & ~get_address_acc_shifted_val(0x1f000000)) |
                               (get_address_acc_shifted_val((data & 0x1f00) << 16));

            break;

        case 0x03: // STRT (lo)
            if ((mem_mask & 0xff))
                voice->start = (voice->start & ~get_address_acc_shifted_val(0x000000e0)) |
                               (get_address_acc_shifted_val(data & 0x00e0));
            if ((mem_mask & 0xff00))
                voice->start = (voice->start & ~get_address_acc_shifted_val(0x0000ff00)) |
                               (get_address_acc_shifted_val(data & 0xff00));

            break;

        case 0x04: // END (hi)
            if ((mem_mask & 0xff))
                voice->end = (voice->end & ~get_address_acc_shifted_val(0x00ff0000)) |
                             (get_address_acc_shifted_val((data & 0x00ff) << 16));
            if ((mem_mask & 0xff00))
                voice->end = (voice->end & ~get_address_acc_shifted_val(0x1f000000)) |
                             (get_address_acc_shifted_val((data & 0x1f00) << 16));

            break;

        case 0x05: // END (lo)
            if ((mem_mask & 0xff))
                voice->end = (voice->end & ~get_address_acc_shifted_val(0x000000e0)) |
                             (get_address_acc_shifted_val(data & 0x00e0));
            if ((mem_mask & 0xff00))
                voice->end = (voice->end & ~get_address_acc_shifted_val(0x0000ff00)) |
                             (get_address_acc_shifted_val(data & 0xff00));

            break;

        case 0x06: // K2
            if ((mem_mask & 0xff))
                voice->k2 = (voice->k2 & ~0x00f0) | (data & 0x00f0);
            if ((mem_mask & 0xff00))
                voice->k2 = (voice->k2 & ~0xff00) | (data & 0xff00);

            break;

        case 0x07: // K1
            if ((mem_mask & 0xff))
                voice->k1 = (voice->k1 & ~0x00f0) | (data & 0x00f0);
            if ((mem_mask & 0xff00))
                voice->k1 = (voice->k1 & ~0xff00) | (data & 0xff00);

            break;

        case 0x08: // LVOL
            if ((mem_mask & 0xff00))
                voice->lvol = (voice->lvol & ~0xff) | ((data & 0xff00) >> 8);

            break;

        case 0x09: // RVOL
            if ((mem_mask & 0xff00))
                voice->rvol = (voice->rvol & ~0xff) | ((data & 0xff00) >> 8);

            break;

        case 0x0a: // ACC (hi)
            if ((mem_mask & 0xff))
                voice->accum = (voice->accum & ~get_address_acc_shifted_val(0x00ff0000)) |
                               (get_address_acc_shifted_val((data & 0x00ff) << 16));
            if ((mem_mask & 0xff00))
                voice->accum = (voice->accum & ~get_address_acc_shifted_val(0x1f000000)) |
                               (get_address_acc_shifted_val((data & 0x1f00) << 16));

            break;

        case 0x0b: // ACC (lo)
            if ((mem_mask & 0xff))
                voice->accum = (voice->accum & ~get_address_acc_shifted_val(0x000000ff)) |
                               (get_address_acc_shifted_val(data & 0x00ff));
            if ((mem_mask & 0xff00))
                voice->accum = (voice->accum & ~get_address_acc_shifted_val(0x0000ff00)) |
                               (get_address_acc_shifted_val(data & 0xff00));

            break;

        case 0x0c: // unused
            break;

        case 0x0d: // ACT
            if ((mem_mask & 0xff)) {
                set_active(data);
            }
            break;

        case 0x0e: // IRQV - read only
            break;

        case 0x0f: // PAGE
            if ((mem_mask & 0xff))
                m_current_page = data & 0x7f;
            break;
        }
    }

    inline void five_reg_write_high(es550x_voice* voice, unsigned offset, u16 data, u16 mem_mask) {
        switch (offset) {
        case 0x00:                    // CR
            voice->control |= 0xf000; // bit 15-12 always 1
            if ((mem_mask & 0xff))
                voice->control = (voice->control & ~0x00ff) | (data & 0x00ff);
            if ((mem_mask & 0xff00))
                voice->control = (voice->control & ~0x0f00) | (data & 0x0f00);

            break;

        case 0x01: // O4(n-1)
            if ((mem_mask & 0xff))
                voice->o4n1 = (voice->o4n1 & ~0x00ff) | (data & 0x00ff);
            if ((mem_mask & 0xff00))
                voice->o4n1 = (s16)((voice->o4n1 & ~0xff00) | (data & 0xff00));

            break;

        case 0x02: // O3(n-1)
            if ((mem_mask & 0xff))
                voice->o3n1 = (voice->o3n1 & ~0x00ff) | (data & 0x00ff);
            if ((mem_mask & 0xff00))
                voice->o3n1 = (s16)((voice->o3n1 & ~0xff00) | (data & 0xff00));

            break;

        case 0x03: // O3(n-2)
            if ((mem_mask & 0xff))
                voice->o3n2 = (voice->o3n2 & ~0x00ff) | (data & 0x00ff);
            if ((mem_mask & 0xff00))
                voice->o3n2 = (s16)((voice->o3n2 & ~0xff00) | (data & 0xff00));

            break;

        case 0x04: // O2(n-1)
            if ((mem_mask & 0xff))
                voice->o2n1 = (voice->o2n1 & ~0x00ff) | (data & 0x00ff);
            if ((mem_mask & 0xff00))
                voice->o2n1 = (s16)((voice->o2n1 & ~0xff00) | (data & 0xff00));

            break;

        case 0x05: // O2(n-2)
            if ((mem_mask & 0xff))
                voice->o2n2 = (voice->o2n2 & ~0x00ff) | (data & 0x00ff);
            if ((mem_mask & 0xff00))
                voice->o2n2 = (s16)((voice->o2n2 & ~0xff00) | (data & 0xff00));

            break;

        case 0x06: // O1(n-1)
            if ((mem_mask & 0xff))
                voice->o1n1 = (voice->o1n1 & ~0x00ff) | (data & 0x00ff);
            if ((mem_mask & 0xff00))
                voice->o1n1 = (s16)((voice->o1n1 & ~0xff00) | (data & 0xff00));

            break;

        case 0x07:
        case 0x08:
        case 0x09:
        case 0x0a:
        case 0x0b:
        case 0x0c: // unused
            break;

        case 0x0d: // ACT
            if ((mem_mask & 0xff)) {
                set_active(data);
            }
            break;

        case 0x0e: // IRQV - read only
            break;

        case 0x0f: // PAGE
            if ((mem_mask & 0xff))
                m_current_page = data & 0x7f;
            break;
        }
    }

    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG)
            return false;
        unsigned a = w.address;
        if (a >= 0x40) {
            m_voice[a & 31].exbank = u64(w.value) << 20;
            return true;
        }
        bool wide = w.width_bits == 16;
        if (wide && (a & 1))
            return false;
        auto* voice = &m_voice[m_current_page & 31];
        if (six) {
            unsigned shift = (wide ? 16 : 24) - (a & 3) * 8;
            u32 mask = wide ? 65535 : 255;
            latch = (latch & ~(mask << shift)) | (w.value << shift);
            if (shift)
                return true;
            if (m_current_page < 32)
                six_reg_write_low(voice, a / 4, latch);
            else if (m_current_page < 64)
                six_reg_write_high(voice, a / 4, latch);
            else if (a / 4 == 15)
                m_current_page = latch & 127;
            latch = 0;
        } else {
            if (a >= 32)
                return false;
            unsigned shift = wide || a % 2 ? 0 : 8;
            u16 mask = wide ? 65535 : u16(255 << shift);
            u16 data = u16(w.value << shift);
            if (m_current_page < 32)
                five_reg_write_low(voice, a / 2, data, mask);
            else if (m_current_page < 64)
                five_reg_write_high(voice, a / 2, data, mask);
            else if (mask & 255) {
                if (a / 2 == 13)
                    set_active(data);
                if (a / 2 == 15)
                    m_current_page = data & 127;
            }
        }
        return true;
    }
    s32 read(const es550x_voice& v, u64 acc) const {
        auto& image = rom[six ? (v.control >> 14) & 3 : (v.control >> 2) & 1];
        u64 at = 2 * (v.exbank + ((acc & m_address_acc_mask) >> ADDRESS_FRAC_BIT));
        if (at + 1 >= image.size())
            throw std::out_of_range("ES550x sample outside ROM");
        auto p = image.data() + size_t(at);
        if (six && (v.control & CONTROL_CMPD))
            return m_ulaw_lookup[p[1]];
        return s16(p[0] | (p[1] << 8));
    }
    void update() {
        mix = {};
        held_count = 0;
        for (unsigned i = 0; i < active; ++i) {
            auto& v = m_voice[i];
            if (six && v.start == v.end)
                v.control |= CONTROL_STOP0;
            if (v.control & CONTROL_STOPMASK) {
                if (v.ecount)
                    six_update_envelopes(&v);
                continue;
            }
            auto acc = v.accum & m_address_acc_mask;
            auto value = read(v, acc);
            if (acc & 2047)
                value = interpolate(value, read(v, acc + 2048), acc);
            bool reverse = (v.control & CONTROL_DIR) != 0;
            acc = (reverse ? acc - v.freqcount : acc + v.freqcount) & m_address_acc_mask;
            apply_filters(&v, value);
            if (v.ecount)
                six_update_envelopes(&v);
            unsigned bus = (six ? (v.control >> 10) & 7 : (v.control >> 8) & 3) % (outputs / 2);
            auto scale = [&](u32 volume) {
                return (s64(value) * m_volume_lookup[volume >> m_volume_shift]) >> m_volume_acc_shift;
            };
            auto& h = held[held_count++];
            h = {i, 2 * bus, scale(v.lvol), scale(v.rvol)};
            mix[h.bus] += h.left;
            mix[h.bus + 1] += h.right;
            if (six) {
                if (reverse)
                    six_check_for_end_reverse(&v, acc);
                else
                    six_check_for_end_forward(&v, acc);
            } else {
                if (reverse)
                    five_check_for_end_reverse(&v, acc);
                else
                    five_check_for_end_forward(&v, acc);
            }
            v.accum = acc;
        }
    }
    void advance_cycles(unsigned step) {
        cycles += step;
        if (cycles == 16 * active) {
            update();
            cycles = 0;
            active = requested;
        }
    }
    // Preserve partial samples across writes, even when observation starts mid-frame.
    void integrate(unsigned until, bool collect = true) {
        while (elapsed < until) {
            unsigned step = std::min(until - elapsed, 16 - elapsed % 16);
            elapsed += step;
            advance_cycles(step);
            if (elapsed % 16)
                continue;
            if (collect)
                for (const auto& h : std::span(held).first(held_count)) {
                    partial[h.voice][h.bus] += h.left;
                    partial[h.voice][h.bus + 1] += h.right;
                }
            for (unsigned i = 0; i < outputs; ++i)
                sum[i] += std::clamp<s64>(mix[i], -524288, 524287);
        }
    }
    static constexpr unsigned peak_voices = 32;
    void sample(float* out, float (*peaks)[channels] = nullptr) {
        // A single 16-clock period cannot straddle two output routes.
        if (divider == 16) {
            advance_cycles(16 - elapsed);
            elapsed = 0;
            for (unsigned i = 0; i < outputs; ++i)
                out[i] = float(std::clamp<s64>(mix[i], -524288, 524287)) / 524288.f;
            if (peaks)
                for (const auto& h : std::span(held).first(held_count)) {
                    auto* pair = peaks[h.voice] + h.bus;
                    pair[0] = std::max(pair[0], std::abs(float(h.left)) / 524288.f);
                    pair[1] = std::max(pair[1], std::abs(float(h.right)) / 524288.f);
                }
            return;
        }
        const bool collect = peaks || elapsed >= 16;
        integrate(divider, collect);
        if (collect)
            for (unsigned i = 0; i < peak_voices; ++i)
                for (unsigned b = 0; b < outputs; ++b) {
                    if (peaks) {
                        const float value = float(partial[i][b]) / (524288.f * float(divider / 16));
                        peaks[i][b] = std::max(peaks[i][b], std::abs(value));
                    }
                    partial[i][b] = 0;
                }
        for (unsigned i = 0; i < outputs; ++i) {
            out[i] = float(sum[i]) / (524288.f * float(divider / 16));
            sum[i] = 0;
        }
        elapsed = 0;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn es5505_entry = Native<Ensoniq>::entry;
} // namespace vgm
