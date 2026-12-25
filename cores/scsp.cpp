// SPDX-License-Identifier: BSD-3-Clause
// Audio-only port of MAME 0.289 scsp.cpp/.h and scspdsp.cpp/.h.
// Copyright ElSemi, R. Belmont. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <cmath>
#include <random>
#include <type_traits>
#include <stdexcept>
namespace vgm {
namespace {
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;
struct SoundRam {
    std::array<u8, 0x100000> bytes{};
    int8_t read_byte(u32 a) const { return int8_t(bytes[(a ^ 1) & 0xfffff]); }
    u16 read_word(u32 a) const {
        return u16((bytes[(a ^ 1) & 0xfffff] << 8) | bytes[((a + 1) ^ 1) & 0xfffff]);
    }
    void write_word(u32 a, u16 data) {
        bytes[a & 0xfffff] = u8(data);
        bytes[(a + 1) & 0xfffff] = u8(data >> 8);
    }
};
s32 sext(u32 v, unsigned bits) {
    return s32(v << (32 - bits)) >> (32 - bits);
}
u16 PACK(s32 val) {
    int const sign = (val >> 23) & 1;
    u32 temp = (val ^ (val << 1)) & 0xFFFFFF;
    int exponent = 0;
    for (int k = 0; k < 12; k++) {
        if (temp & 0x800000)
            break;
        temp <<= 1;
        exponent += 1;
    }
    if (exponent < 12)
        val = (val << exponent) & 0x3FFFFF;
    else
        val <<= 11;
    val >>= 11;
    val &= 0x7FF;
    val |= sign << 15;
    val |= exponent << 11;

    return u16(val);
}

static s32 UNPACK(u16 val) {
    int const sign = (val >> 15) & 1;
    int exponent = (val >> 11) & 0xF;
    int const mantissa = val & 0x7FF;
    s32 uval = mantissa << 11;
    if (exponent > 11) {
        exponent = 11;
        uval |= sign << 22;
    } else {
        uval |= (sign ^ 1) << 22;
    }
    uval |= sign << 23;
    uval <<= 8;
    uval >>= 8;
    uval >>= exponent;

    return uval;
}

struct SCSPDSP {
    // Config

    u32 RBP;        // Ring buf pointer
    u32 RBL = 8192; // Delay ram (Ring buffer) size in words

    // context

    s16 COEF[64];      // 16 bit signed
    u16 MADRS[32];     // offsets (in words), 16 bit
    u16 MPRO[128 * 4]; // 128 steps 64 bit
    s32 TEMP[128];     // TEMP regs,24 bit signed
    s32 MEMS[32];      // MEMS regs,24 bit signed
    u32 DEC;

    // input
    s32 MIXS[16]; // MIXS, 24 bit signed
    s16 EXTS[2];  // External inputs (CDDA)    16 bit signed

    // output
    s16 EFREG[16]; // EFREG, 16 bit signed

    bool Stopped = true;
    int LastStep;

    void Step(SoundRam& ram) {
        if (Stopped)
            return;

        std::fill(std::begin(EFREG), std::end(EFREG), 0);

        s32 ACC = 0; // 26 bit
        s32 MEMVAL = 0;
        s32 FRC_REG = 0;  // 13 bit
        s32 Y_REG = 0;    // 24 bit
        u32 ADRS_REG = 0; // 13 bit

        for (int step = 0; step < LastStep; ++step) {
            u16* const IPtr = MPRO + (step * 4);

            u32 const TRA = (IPtr[0] >> 8) & 0x7f;
            u32 const TWT = (IPtr[0] >> 7) & 0x01;
            u32 const TWA = (IPtr[0] >> 0) & 0x7f;

            u32 const XSEL = (IPtr[1] >> 15) & 0x01;
            u32 const YSEL = (IPtr[1] >> 13) & 0x03;
            u32 const IRA = (IPtr[1] >> 6) & 0x3f;
            u32 const IWT = (IPtr[1] >> 5) & 0x01;
            u32 const IWA = (IPtr[1] >> 0) & 0x1f;

            u32 const TABLE = (IPtr[2] >> 15) & 0x01;
            u32 const MWT = (IPtr[2] >> 14) & 0x01;
            u32 const MRD = (IPtr[2] >> 13) & 0x01;
            u32 const EWT = (IPtr[2] >> 12) & 0x01;
            u32 const EWA = (IPtr[2] >> 8) & 0x0f;
            u32 const ADRL = (IPtr[2] >> 7) & 0x01;
            u32 const FRCL = (IPtr[2] >> 6) & 0x01;
            u32 const SHIFT = (IPtr[2] >> 4) & 0x03;
            u32 const YRL = (IPtr[2] >> 3) & 0x01;
            u32 const NEGB = (IPtr[2] >> 2) & 0x01;
            u32 const ZERO = (IPtr[2] >> 1) & 0x01;
            u32 const BSEL = (IPtr[2] >> 0) & 0x01;

            u32 const NOFL = (IPtr[3] >> 15) & 0x01; //????
            u32 const coefIndex = (IPtr[3] >> 9) & 0x3f;

            u32 const MASA = (IPtr[3] >> 2) & 0x1f; //???
            u32 const ADREB = (IPtr[3] >> 1) & 0x01;
            u32 const NXADR = (IPtr[3] >> 0) & 0x01;

            // operations are done at 24 bit precision

            // INPUTS RW
            //  colmns97 hits this

            s32 INPUTS; // 24-bit
            if (IRA <= 0x1f)
                INPUTS = MEMS[IRA];
            else if (IRA <= 0x2F)
                INPUTS = MIXS[IRA - 0x20] << 4; // MIXS is 20 bit
            else if (IRA <= 0x31)
                INPUTS = EXTS[IRA - 0x30] << 8; // EXTS is 16 bit
            else
                return;

            INPUTS = sext(INPUTS, 24);

            if (IWT) {
                MEMS[IWA] = MEMVAL; // MEMVAL was selected in previous MRD
                if (IRA == IWA)
                    INPUTS = MEMVAL;
            }

            // Operand sel
            s32 B; // 26-bit
            if (!ZERO) {
                if (BSEL)
                    B = ACC;
                else
                    B = sext(TEMP[(TRA + DEC) & 0x7f], 24);
                if (NEGB)
                    B = s32(0u - u32(B));
            } else
                B = 0;

            s32 X; // 24-bit
            if (XSEL)
                X = INPUTS;
            else
                X = sext(TEMP[(TRA + DEC) & 0x7f], 24);

            s32 Y = 0; // 13 bit
            if (YSEL == 0)
                Y = FRC_REG;
            else if (YSEL == 1)
                Y = COEF[coefIndex] >> 3; // COEF is 16 bits
            else if (YSEL == 2)
                Y = (Y_REG >> 11) & 0x1fff;
            else if (YSEL == 3)
                Y = (Y_REG >> 4) & 0x0fff;

            if (YRL)
                Y_REG = INPUTS;

            // Shifter
            s32 SHIFTED = 0; // 24 bit
            if (SHIFT == 0)
                SHIFTED = std::clamp<s32>(ACC, -0x00800000, 0x007fffff);
            else if (SHIFT == 1)
                SHIFTED = s32(std::clamp<s64>(s64(ACC) * 2, -0x00800000, 0x007fffff));
            else if (SHIFT == 2)
                SHIFTED = sext(u32(ACC) * 2, 24);
            else if (SHIFT == 3)
                SHIFTED = sext(ACC, 24);

            // ACCUM
            Y = sext(Y, 13);

            s64 const v = (s64(X) * s64(Y)) >> 12;
            ACC = int(v + B);

            if (TWT)
                TEMP[(TWA + DEC) & 0x7f] = SHIFTED;

            if (FRCL) {
                if (SHIFT == 3)
                    FRC_REG = SHIFTED & 0x0fff;
                else
                    FRC_REG = (SHIFTED >> 11) & 0x1fff;
            }

            if (MRD || MWT) {
                u32 ADDR = MADRS[MASA];
                if (!TABLE)
                    ADDR += DEC;
                if (ADREB)
                    ADDR += ADRS_REG & 0x0FFF;
                if (NXADR)
                    ADDR++;
                if (!TABLE)
                    ADDR &= RBL - 1;
                else
                    ADDR &= 0xffff;
                ADDR += RBP << 12;
                ADDR <<= 1;
                if (MRD && (step & 1)) // memory only allowed on odd? DoA inserts NOPs on even
                {
                    if (NOFL)
                        MEMVAL = ram.read_word(ADDR) << 8;
                    else
                        MEMVAL = UNPACK(ram.read_word(ADDR));
                }
                if (MWT && (step & 1)) {
                    if (NOFL)
                        ram.write_word(ADDR, u16(SHIFTED >> 8));
                    else
                        ram.write_word(ADDR, PACK(SHIFTED));
                }
            }

            if (ADRL) {
                if (SHIFT == 3)
                    ADRS_REG = (SHIFTED >> 12) & 0xfff;
                else
                    ADRS_REG = INPUTS >> 16;
            }

            if (EWT)
                EFREG[EWA] = s16(EFREG[EWA] + (SHIFTED >> 8));
        }
        --DEC;
    }

    void Start() {
        Stopped = false;
        int i;
        for (i = 127; i >= 0; --i) {
            u16 const* const IPtr = MPRO + (i * 4);
            if (IPtr[0] || IPtr[1] || IPtr[2] || IPtr[3])
                break;
        }
        LastStep = i + 1;
    }
};
#define SHIFT 12
#define LFO_SHIFT 8
#define FIX(v) ((u32)((float)(1 << SHIFT) * (v)))

#define EG_SHIFT 16

/*
    SCSP features 32 programmable slots
    that can generate FM and PCM (from ROM/RAM) sound
*/

// SLOT PARAMETERS
#define KEYONEX(slot) ((slot->udata.data[0x0] >> 0x0) & 0x1000)
#define KEYONB(slot) ((slot->udata.data[0x0] >> 0x0) & 0x0800)
#define SBCTL(slot) ((slot->udata.data[0x0] >> 0x9) & 0x0003)
#define SSCTL(slot) ((slot->udata.data[0x0] >> 0x7) & 0x0003)
#define LPCTL(slot) ((slot->udata.data[0x0] >> 0x5) & 0x0003)
#define PCM8B(slot) ((slot->udata.data[0x0] >> 0x0) & 0x0010)

#define SA(slot) (((slot->udata.data[0x0] & 0xF) << 16) | (slot->udata.data[0x1]))

#define LSA(slot) (slot->udata.data[0x2])

#define LEA(slot) (slot->udata.data[0x3])

#define D2R(slot) ((slot->udata.data[0x4] >> 0xB) & 0x001F)
#define D1R(slot) ((slot->udata.data[0x4] >> 0x6) & 0x001F)
#define EGHOLD(slot) ((slot->udata.data[0x4] >> 0x0) & 0x0020)
#define AR(slot) ((slot->udata.data[0x4] >> 0x0) & 0x001F)

#define LPSLNK(slot) ((slot->udata.data[0x5] >> 0x0) & 0x4000)
#define KRS(slot) ((slot->udata.data[0x5] >> 0xA) & 0x000F)
#define DL(slot) ((slot->udata.data[0x5] >> 0x5) & 0x001F)
#define RR(slot) ((slot->udata.data[0x5] >> 0x0) & 0x001F)

#define STWINH(slot) ((slot->udata.data[0x6] >> 0x0) & 0x0200)
#define SDIR(slot) ((slot->udata.data[0x6] >> 0x0) & 0x0100)
#define TL(slot) ((slot->udata.data[0x6] >> 0x0) & 0x00FF)

#define MDL(slot) ((slot->udata.data[0x7] >> 0xC) & 0x000F)
#define MDXSL(slot) ((slot->udata.data[0x7] >> 0x6) & 0x003F)
#define MDYSL(slot) ((slot->udata.data[0x7] >> 0x0) & 0x003F)

#define OCT(slot) ((slot->udata.data[0x8] >> 0xB) & 0x000F)
#define FNS(slot) ((slot->udata.data[0x8] >> 0x0) & 0x03FF)

#define LFORE(slot) ((slot->udata.data[0x9] >> 0x0) & 0x8000)
#define LFOF(slot) ((slot->udata.data[0x9] >> 0xA) & 0x001F)
#define PLFOWS(slot) ((slot->udata.data[0x9] >> 0x8) & 0x0003)
#define PLFOS(slot) ((slot->udata.data[0x9] >> 0x5) & 0x0007)
#define ALFOWS(slot) ((slot->udata.data[0x9] >> 0x3) & 0x0003)
#define ALFOS(slot) ((slot->udata.data[0x9] >> 0x0) & 0x0007)

#define ISEL(slot) ((slot->udata.data[0xA] >> 0x3) & 0x000F)
#define IMXL(slot) ((slot->udata.data[0xA] >> 0x0) & 0x0007)

#define DISDL(slot) ((slot->udata.data[0xB] >> 0xD) & 0x0007)
#define DIPAN(slot) ((slot->udata.data[0xB] >> 0x8) & 0x001F)
#define EFSDL(slot) ((slot->udata.data[0xB] >> 0x5) & 0x0007)
#define EFPAN(slot) ((slot->udata.data[0xB] >> 0x0) & 0x001F)

// Envelope times in ms
static const double ARTimes[64] = {100000 /*infinity*/,
                                   100000 /*infinity*/,
                                   8100.0,
                                   6900.0,
                                   6000.0,
                                   4800.0,
                                   4000.0,
                                   3400.0,
                                   3000.0,
                                   2400.0,
                                   2000.0,
                                   1700.0,
                                   1500.0,
                                   1200.0,
                                   1000.0,
                                   860.0,
                                   760.0,
                                   600.0,
                                   500.0,
                                   430.0,
                                   380.0,
                                   300.0,
                                   250.0,
                                   220.0,
                                   190.0,
                                   150.0,
                                   130.0,
                                   110.0,
                                   95.0,
                                   76.0,
                                   63.0,
                                   55.0,
                                   47.0,
                                   38.0,
                                   31.0,
                                   27.0,
                                   24.0,
                                   19.0,
                                   15.0,
                                   13.0,
                                   12.0,
                                   9.4,
                                   7.9,
                                   6.8,
                                   6.0,
                                   4.7,
                                   3.8,
                                   3.4,
                                   3.0,
                                   2.4,
                                   2.0,
                                   1.8,
                                   1.6,
                                   1.3,
                                   1.1,
                                   0.93,
                                   0.85,
                                   0.65,
                                   0.53,
                                   0.44,
                                   0.40,
                                   0.35,
                                   0.0,
                                   0.0};
static const double DRTimes[64] = {100000 /*infinity*/,
                                   100000 /*infinity*/,
                                   118200.0,
                                   101300.0,
                                   88600.0,
                                   70900.0,
                                   59100.0,
                                   50700.0,
                                   44300.0,
                                   35500.0,
                                   29600.0,
                                   25300.0,
                                   22200.0,
                                   17700.0,
                                   14800.0,
                                   12700.0,
                                   11100.0,
                                   8900.0,
                                   7400.0,
                                   6300.0,
                                   5500.0,
                                   4400.0,
                                   3700.0,
                                   3200.0,
                                   2800.0,
                                   2200.0,
                                   1800.0,
                                   1600.0,
                                   1400.0,
                                   1100.0,
                                   920.0,
                                   790.0,
                                   690.0,
                                   550.0,
                                   460.0,
                                   390.0,
                                   340.0,
                                   270.0,
                                   230.0,
                                   200.0,
                                   170.0,
                                   140.0,
                                   110.0,
                                   98.0,
                                   85.0,
                                   68.0,
                                   57.0,
                                   49.0,
                                   43.0,
                                   34.0,
                                   28.0,
                                   25.0,
                                   22.0,
                                   18.0,
                                   14.0,
                                   12.0,
                                   11.0,
                                   8.5,
                                   7.1,
                                   6.1,
                                   5.4,
                                   4.3,
                                   3.6,
                                   3.1};
#define DAC18B() ((m_udata.data[0] >> 0x0) & 0x0100)
#define MVOL() ((m_udata.data[0] >> 0x0) & 0x000F)
#define RBL() ((m_udata.data[1] >> 0x7) & 0x0003)
#define RBP() ((m_udata.data[1] >> 0x0) & 0x003F)
static const float SDLT[8] = {-1000000.0f, -36.0f, -30.0f, -24.0f, -18.0f, -12.0f, -6.0f, 0.0f};
#define LFIX(v) ((u32)((float)(1 << LFO_SHIFT) * (v)))

// Convert DB to multiply amplitude
#define DB(v) LFIX(powf(10.0f, v / 20.0f))

// Convert cents to step increment
#define CENTS(v) LFIX(powf(2.0f, v / 1200.0f))

static const float LFOFreq[32] = {0.17f, 0.19f, 0.23f, 0.27f, 0.34f, 0.39f, 0.45f, 0.55f, 0.68f, 0.78f, 0.92f,
                                  1.10f, 1.39f, 1.60f, 1.87f, 2.27f, 2.87f, 3.31f, 3.92f, 4.79f, 6.15f, 7.18f,
                                  8.60f, 10.8f, 14.4f, 17.2f, 21.5f, 28.7f, 43.1f, 57.4f, 86.1f, 172.3f};
static const float ASCALE[8] = {0.0f, 0.4f, 0.8f, 1.5f, 3.0f, 6.0f, 12.0f, 24.0f};
static const float PSCALE[8] = {0.0f, 7.0f, 13.5f, 27.0f, 55.0f, 112.0f, 230.0f, 494.0f};

struct Scsp : SoundRam {
    static constexpr unsigned channels = 2, divider = 512;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_SCSP, 0, VGM_CAP_MMIO | VGM_CAP_RAM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.scsp",
                                                       "MAME SCSP",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    enum SCSP_STATE { SCSP_ATTACK, SCSP_DECAY1, SCSP_DECAY2, SCSP_RELEASE };

    struct SCSP_EG_t {
        int volume; //
        SCSP_STATE state;
        int step;
        // step vals
        int AR;  // Attack
        int D1R; // Decay1
        int D2R; // Decay2
        int RR;  // Release

        int DL; // Decay level
        u8 EGHOLD;
    };

    struct SCSP_LFO_t {
        u16 phase;
        u32 phase_step;
        int* table;
        int* scale;
    };

    struct SCSP_SLOT {
        struct {
            u16 data[0x10]; // only 0x1a bytes used

        } udata;

        u8 Backwards;    // the wave is playing backwards
        u8 active;       // this slot is currently playing
        u32 cur_addr;    // current play address (24.8)
        u32 nxt_addr;    // next play address
        u32 step;        // pitch step (24.8)
        SCSP_EG_t EG;    // Envelope
        SCSP_LFO_t PLFO; // Phase LFO
        SCSP_LFO_t ALFO; // Amplitude LFO
    };

    struct {
        u16 data[0x30 / 2];
    } m_udata;
    SCSP_SLOT m_Slots[32];
    s16 m_RINGBUF[128];
    u8 m_BUFPTR;
    s32 m_EG_TABLE[1024];
    int m_LPANTABLE[65536], m_RPANTABLE[65536];
    int m_ARTABLE[64], m_DRTABLE[64];

    SCSPDSP m_DSP;

    s16* m_RBUFDST; // this points to where the sample will be stored in the RingBuf

    // LFO
    int m_PLFO_TRI[256], m_PLFO_SQR[256], m_PLFO_SAW[256], m_PLFO_NOI[256];
    int m_ALFO_TRI[256], m_ALFO_SQR[256], m_ALFO_SAW[256], m_ALFO_NOI[256];
    int m_PSCALES[8][256];
    int m_ASCALES[8][256];

    std::minstd_rand noise;
    float gain{};
    void reset() {
        noise.seed(1);
        gain = 1;
        bytes.fill(0);
        m_udata = {};
        std::fill_n(m_Slots, 32, SCSP_SLOT{});
        std::fill_n(m_RINGBUF, 128, 0);
        m_BUFPTR = 0;
        m_DSP = {};
        for (auto& slot : m_Slots)
            slot.EG.state = SCSP_RELEASE;
        LFO_Init();
    }
    Scsp() {
        int i;
        for (i = 0; i < 0x400; ++i) {
            float envDB = ((float)(3 * (i - 0x3ff))) / 32.0f;
            float scale = (float)(1 << SHIFT);
            m_EG_TABLE[i] = (s32)(powf(10.0f, envDB / 20.0f) * scale);
        }

        for (i = 0; i < 0x10000; ++i) {
            int iTL = (i >> 0x0) & 0xff;
            int iPAN = (i >> 0x8) & 0x1f;
            int iSDL = (i >> 0xD) & 0x07;
            float TL;
            float SegaDB = 0.0f;
            float fSDL;
            float PAN;
            float LPAN, RPAN;

            if (iTL & 0x01)
                SegaDB -= 0.4f;
            if (iTL & 0x02)
                SegaDB -= 0.8f;
            if (iTL & 0x04)
                SegaDB -= 1.5f;
            if (iTL & 0x08)
                SegaDB -= 3.0f;
            if (iTL & 0x10)
                SegaDB -= 6.0f;
            if (iTL & 0x20)
                SegaDB -= 12.0f;
            if (iTL & 0x40)
                SegaDB -= 24.0f;
            if (iTL & 0x80)
                SegaDB -= 48.0f;

            TL = powf(10.0f, SegaDB / 20.0f);

            SegaDB = 0;
            if (iPAN & 0x1)
                SegaDB -= 3.0f;
            if (iPAN & 0x2)
                SegaDB -= 6.0f;
            if (iPAN & 0x4)
                SegaDB -= 12.0f;
            if (iPAN & 0x8)
                SegaDB -= 24.0f;

            if ((iPAN & 0xf) == 0xf)
                PAN = 0.0;
            else
                PAN = powf(10.0f, SegaDB / 20.0f);

            if (iPAN < 0x10) {
                LPAN = PAN;
                RPAN = 1.0;
            } else {
                RPAN = PAN;
                LPAN = 1.0;
            }

            if (iSDL)
                fSDL = powf(10.0f, (SDLT[iSDL]) / 20.0f);
            else
                fSDL = 0.0;

            m_LPANTABLE[i] = FIX((4.0f * LPAN * TL * fSDL));
            m_RPANTABLE[i] = FIX((4.0f * RPAN * TL * fSDL));
        }

        m_ARTABLE[0] = m_DRTABLE[0] = 0; // Infinite time
        m_ARTABLE[1] = m_DRTABLE[1] = 0; // Infinite time
        for (i = 2; i < 64; ++i) {
            double step, scale;
            double t = ARTimes[i]; // In ms
            if (t != 0.0) {
                step = (1023 * 1000.0) / (44100.0 * t);
                scale = (double)(1 << EG_SHIFT);
                m_ARTABLE[i] = (int)(step * scale);
            } else
                m_ARTABLE[i] = 1024 << EG_SHIFT;

            t = DRTimes[i]; // In ms
            step = (1023 * 1000.0) / (44100.0 * t);
            scale = (double)(1 << EG_SHIFT);
            m_DRTABLE[i] = (int)(step * scale);
        }
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_RAM || m.region_id || m.address > bytes.size() ||
            m.byte_count > bytes.size() - m.address)
            return false;
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), bytes.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_MMIO || w.port)
            return false;
        unsigned a = w.address & ~1u;
        auto merge = [&](auto& word) {
            using Word = std::remove_reference_t<decltype(word)>;
            word = Word((w.address & 1) ? ((word & 255) | (w.value << 8)) : ((word & 0xff00) | w.value));
        };
        if (a < 0x400) {
            merge(m_Slots[a / 32].udata.data[(a % 32) / 2]);
            UpdateSlotReg(a / 32, a % 32);
        } else if (a < 0x430) {
            merge(m_udata.data[(a - 0x400) / 2]);
            if (a == 0x400)
                gain = float(MVOL()) / 15;
            if (a == 0x402) {
                m_DSP.RBL = 8192u << RBL();
                m_DSP.RBP = RBP();
            }
            if (a == 0x416 && (m_udata.data[11] & 0x1000))
                return false;
        } else if (a < 0x600)
            return false;
        else if (a < 0x700)
            merge(m_RINGBUF[(a - 0x600) / 2]);
        else if (a < 0x780)
            merge(m_DSP.COEF[(a - 0x700) / 2]);
        else if (a < 0x800)
            merge(m_DSP.MADRS[(a & 63) / 2]);
        else if (a < 0xc00) {
            merge(m_DSP.MPRO[(a - 0x800) / 2]);
            if (a == 0xbf0)
                m_DSP.Start();
        } else
            return false;
        return true;
    }
    int Get_AR(int base, int R) {
        int Rate = base + (R << 1);
        return m_ARTABLE[std::clamp(Rate, 0, 63)];
    }

    int Get_DR(int base, int R) {
        int Rate = base + (R << 1);
        return m_DRTABLE[std::clamp(Rate, 0, 63)];
    }

    void Compute_EG(SCSP_SLOT* slot) {
        int octave = (OCT(slot) ^ 8) - 8;
        int rate;
        if (KRS(slot) != 0xf)
            rate = octave + 2 * KRS(slot) + ((FNS(slot) >> 9) & 1);
        else
            rate = 0; // rate = ((FNS(slot) >> 9) & 1);

        slot->EG.volume = 0x17F << EG_SHIFT;
        slot->EG.AR = Get_AR(rate, AR(slot));
        slot->EG.D1R = Get_DR(rate, D1R(slot));
        slot->EG.D2R = Get_DR(rate, D2R(slot));
        slot->EG.RR = Get_DR(rate, RR(slot));
        slot->EG.DL = 0x1f - DL(slot);
        slot->EG.EGHOLD = EGHOLD(slot);
    }

    int EG_Update(SCSP_SLOT* slot) {
        switch (slot->EG.state) {
        case SCSP_ATTACK:
            slot->EG.volume += slot->EG.AR;
            if (slot->EG.volume >= (0x3ff << EG_SHIFT)) {
                if (!LPSLNK(slot)) {
                    slot->EG.state = SCSP_DECAY1;
                    if (slot->EG.D1R >= (1024 << EG_SHIFT)) // Skip SCSP_DECAY1, go directly to SCSP_DECAY2
                        slot->EG.state = SCSP_DECAY2;
                }
                slot->EG.volume = 0x3ff << EG_SHIFT;
            }
            if (slot->EG.EGHOLD)
                return 0x3ff << (SHIFT - 10);
            break;
        case SCSP_DECAY1:
            slot->EG.volume -= slot->EG.D1R;
            if (slot->EG.volume <= 0)
                slot->EG.volume = 0;
            if (slot->EG.volume >> (EG_SHIFT + 5) <= slot->EG.DL)
                slot->EG.state = SCSP_DECAY2;
            break;
        case SCSP_DECAY2:
            if (D2R(slot) == 0)
                return (slot->EG.volume >> EG_SHIFT) << (SHIFT - 10);
            slot->EG.volume -= slot->EG.D2R;
            if (slot->EG.volume <= 0)
                slot->EG.volume = 0;

            break;
        case SCSP_RELEASE:
            slot->EG.volume -= slot->EG.RR;
            if (slot->EG.volume <= 0) {
                slot->EG.volume = 0;
                StopSlot(slot, 0);
            }
            break;
        default:
            return 1 << SHIFT;
        }
        return (slot->EG.volume >> EG_SHIFT) << (SHIFT - 10);
    }

    u32 Step(SCSP_SLOT* slot) {
        int octave = (OCT(slot) ^ 8) - 8 + SHIFT - 10;
        u32 Fn = FNS(slot) + (1 << 10);
        if (octave >= 0) {
            Fn <<= octave;
        } else {
            Fn >>= -octave;
        }

        return Fn;
    }

    void Compute_LFO(SCSP_SLOT* slot) {
        if (PLFOS(slot) != 0)
            LFO_ComputeStep(&(slot->PLFO), LFOF(slot), PLFOWS(slot), PLFOS(slot), 0);
        if (ALFOS(slot) != 0)
            LFO_ComputeStep(&(slot->ALFO), LFOF(slot), ALFOWS(slot), ALFOS(slot), 1);
    }

    void StartSlot(SCSP_SLOT* slot) {
        slot->active = 1;
        slot->cur_addr = 0;
        slot->nxt_addr = 1 << SHIFT;
        slot->step = Step(slot);
        Compute_EG(slot);
        slot->EG.state = SCSP_ATTACK;
        slot->EG.volume = 0x17F << EG_SHIFT;
        slot->Backwards = 0;

        Compute_LFO(slot);
    }

    void StopSlot(SCSP_SLOT* slot, int keyoff) {
        if (keyoff /*&& slot->EG.state!=SCSP_RELEASE*/) {
            slot->EG.state = SCSP_RELEASE;
        } else {
            slot->active = 0;
        }
        slot->udata.data[0] &= ~0x800;
    }

    void UpdateSlotReg(int s, int r) {
        SCSP_SLOT* slot = m_Slots + s;
        switch (r & 0x3f) {
        case 0:
        case 1:
            if (KEYONEX(slot)) {
                for (int sl = 0; sl < 32; ++sl) {
                    SCSP_SLOT* s2 = m_Slots + sl;
                    {
                        if (KEYONB(s2) && s2->EG.state == SCSP_RELEASE /*&& !s2->active*/) {
                            StartSlot(s2);
                        }
                        if (!KEYONB(s2) /*&& s2->active*/) {
                            StopSlot(s2, 1);
                        }
                    }
                }
                slot->udata.data[0] &= ~0x1000;
            }
            break;
        case 0x10:
        case 0x11:
            slot->step = Step(slot);
            break;
        case 0xA:
        case 0xB:
            slot->EG.RR = Get_DR(0, RR(slot));
            slot->EG.DL = 0x1f - DL(slot);
            break;
        case 0x12:
        case 0x13:
            Compute_LFO(slot);
            break;
        }
    }
    inline s32 UpdateSlot(SCSP_SLOT* slot) {
        if (SSCTL(slot) == 3) // manual says cannot be used
        {
            throw std::runtime_error("reserved SCSP sample source");
        }

        s32 sample = 0; // NB: Shouldn't be necessary, but GCC 8.2.1 claims otherwise.
        int step = slot->step;
        u32 addr1, addr2, addr_select;                              // current and next sample addresses
        u32* addr[2] = {&addr1, &addr2};                            // used for linear interpolation
        u32* slot_addr[2] = {&(slot->cur_addr), &(slot->nxt_addr)}; //

        if (PLFOS(slot) != 0) {
            step = int((s64(step) * PLFO_Step(&(slot->PLFO))) >> SHIFT);
        }

        if (PCM8B(slot)) {
            addr1 = slot->cur_addr >> SHIFT;
            addr2 = slot->nxt_addr >> SHIFT;
        } else {
            addr1 = (slot->cur_addr >> (SHIFT - 1)) & ~1;
            addr2 = (slot->nxt_addr >> (SHIFT - 1)) & ~1;
        }

        if (MDL(slot) != 0 || MDXSL(slot) != 0 || MDYSL(slot) != 0) {
            s32 smp =
                (m_RINGBUF[(m_BUFPTR + MDXSL(slot)) & 63] + m_RINGBUF[(m_BUFPTR + MDYSL(slot)) & 63]) / 2;

            smp <<= 0xA;              // associate cycle with 1024
            smp >>= 0x1A - MDL(slot); // ex. for MDL=0xF, sample range corresponds to +/- 64 pi (32=2^5
                                      // cycles) so shift by 11 (16-5 == 0x1A-0xF)
            if (!PCM8B(slot))
                smp <<= 1;

            addr1 += smp;
            addr2 += smp;
        }

        if (SSCTL(slot) == 0) // External DRAM data
        {
            if (PCM8B(slot)) // 8 bit signed
            {
                int8_t p1 = read_byte(SA(slot) + addr1);
                int8_t p2 = read_byte(SA(slot) + addr2);
                s32 s;
                s32 fpart = slot->cur_addr & ((1 << SHIFT) - 1);
                s = (int)(p1 << 8) * ((1 << SHIFT) - fpart) + (int)(p2 << 8) * fpart;
                sample = (s >> SHIFT);
            } else // 16-bit signed
            {
                s16 p1 = read_word(SA(slot) + addr1);
                s16 p2 = read_word(SA(slot) + addr2);
                s32 s;
                s32 fpart = slot->cur_addr & ((1 << SHIFT) - 1);
                s = (int)(p1) * ((1 << SHIFT) - fpart) + (int)(p2)*fpart;
                sample = (s >> SHIFT);
            }
        } else if (SSCTL(slot) == 1)          // Internally generated data (Noise)
            sample = (s16)(noise() & 0xffff); // Unknown algorithm
        else if (SSCTL(slot) >= 2)            // Internally generated data (All 0)
            sample = 0;

        if (SBCTL(slot) & 0x1)
            sample ^= 0x7FFF;
        if (SBCTL(slot) & 0x2)
            sample = (s16)(sample ^ 0x8000);

        if (slot->Backwards)
            slot->cur_addr -= step;
        else
            slot->cur_addr += step;
        slot->nxt_addr = slot->cur_addr + (1 << SHIFT);

        addr1 = slot->cur_addr >> SHIFT;
        addr2 = slot->nxt_addr >> SHIFT;

        if (addr1 >= LSA(slot) && !(slot->Backwards)) {
            if (LPSLNK(slot) && slot->EG.state == SCSP_ATTACK)
                slot->EG.state = SCSP_DECAY1;
        }

        for (addr_select = 0; addr_select < 2; addr_select++) {
            u32 rem_addr;
            switch (LPCTL(slot)) {
            case 0: // no loop
                if (*addr[addr_select] >= LSA(slot) && *addr[addr_select] >= LEA(slot)) {
                    StopSlot(slot, 0);
                }
                break;
            case 1: // normal loop
                if (*addr[addr_select] >= LEA(slot)) {
                    rem_addr = *slot_addr[addr_select] - (LEA(slot) << SHIFT);
                    *slot_addr[addr_select] = (LSA(slot) << SHIFT) + rem_addr;
                }
                break;
            case 2: // reverse loop
                if ((*addr[addr_select] >= LSA(slot)) && !(slot->Backwards)) {
                    rem_addr = *slot_addr[addr_select] - (LSA(slot) << SHIFT);
                    *slot_addr[addr_select] = (LEA(slot) << SHIFT) - rem_addr;
                    slot->Backwards = 1;
                } else if ((*addr[addr_select] < LSA(slot) || (*slot_addr[addr_select] & 0x80000000)) &&
                           slot->Backwards) {
                    rem_addr = (LSA(slot) << SHIFT) - *slot_addr[addr_select];
                    *slot_addr[addr_select] = (LEA(slot) << SHIFT) - rem_addr;
                }
                break;
            case 3:                                  // ping-pong
                if (*addr[addr_select] >= LEA(slot)) // reached end, reverse till start
                {
                    rem_addr = *slot_addr[addr_select] - (LEA(slot) << SHIFT);
                    *slot_addr[addr_select] = (LEA(slot) << SHIFT) - rem_addr;
                    slot->Backwards = 1;
                } else if ((*addr[addr_select] < LSA(slot) || (*slot_addr[addr_select] & 0x80000000)) &&
                           slot->Backwards) // reached start or negative
                {
                    rem_addr = (LSA(slot) << SHIFT) - *slot_addr[addr_select];
                    *slot_addr[addr_select] = (LSA(slot) << SHIFT) + rem_addr;
                    slot->Backwards = 0;
                }
                break;
            }
        }

        if (!SDIR(slot)) {
            if (ALFOS(slot) != 0) {
                sample = sample * ALFO_Step(&(slot->ALFO));
                sample >>= SHIFT;
            }

            if (slot->EG.state == SCSP_ATTACK)
                sample = (sample * EG_Update(slot)) >> SHIFT;
            else
                sample = (sample * m_EG_TABLE[EG_Update(slot) >> (SHIFT - 10)]) >> SHIFT;
        }

        if (!STWINH(slot)) {
            if (!SDIR(slot)) {
                u16 Enc = ((TL(slot)) << 0x0) | (0x7 << 0xd);
                *m_RBUFDST = s16((sample * m_LPANTABLE[Enc]) >> (SHIFT + 1));
            } else {
                u16 Enc = (0 << 0x0) | (0x7 << 0xd);
                *m_RBUFDST = s16((sample * m_LPANTABLE[Enc]) >> (SHIFT + 1));
            }
        }

        return sample;
    }

    void LFO_Init() {
        for (int i = 0; i < 256; ++i) {
            int a, p;
            // Saw
            a = 255 - i;
            if (i < 128)
                p = i;
            else
                p = i - 256;
            m_ALFO_SAW[i] = a;
            m_PLFO_SAW[i] = p;

            // Square
            if (i < 128) {
                a = 255;
                p = 127;
            } else {
                a = 0;
                p = -128;
            }
            m_ALFO_SQR[i] = a;
            m_PLFO_SQR[i] = p;

            // Tri
            if (i < 128)
                a = 255 - (i * 2);
            else
                a = (i * 2) - 256;
            if (i < 64)
                p = i * 2;
            else if (i < 128)
                p = 255 - i * 2;
            else if (i < 192)
                p = 256 - i * 2;
            else
                p = i * 2 - 511;
            m_ALFO_TRI[i] = a;
            m_PLFO_TRI[i] = p;

            // noise
            // The pitch scale table covers -128..127.
            a = noise() & 0xff;
            p = std::min(127, 128 - a);
            m_ALFO_NOI[i] = a;
            m_PLFO_NOI[i] = p;
        }

        for (int s = 0; s < 8; ++s) {
            float limit = PSCALE[s];
            for (int i = -128; i < 128; ++i) {
                m_PSCALES[s][i + 128] = CENTS(((limit * (float)i) / 128.0f));
            }
            limit = -ASCALE[s];
            for (int i = 0; i < 256; ++i) {
                m_ASCALES[s][i] = DB(((limit * (float)i) / 256.0f));
            }
        }
    }

    s32 PLFO_Step(SCSP_LFO_t* LFO) {
        int p;
        LFO->phase = u16(LFO->phase + LFO->phase_step);

        p = LFO->table[LFO->phase >> LFO_SHIFT];
        p = LFO->scale[p + 128];
        return p << (SHIFT - LFO_SHIFT);
    }

    s32 ALFO_Step(SCSP_LFO_t* LFO) {
        int p;
        LFO->phase = u16(LFO->phase + LFO->phase_step);

        p = LFO->table[LFO->phase >> LFO_SHIFT];
        p = LFO->scale[p];
        return p << (SHIFT - LFO_SHIFT);
    }

    void LFO_ComputeStep(SCSP_LFO_t* LFO, u32 LFOF, u32 LFOWS, u32 LFOS, int ALFO) {
        float step = (float)LFOFreq[LFOF] * 256.0f / 44100.0f;
        LFO->phase_step = (u32)((float)(1 << LFO_SHIFT) * step);
        if (ALFO) {
            switch (LFOWS) {
            case 0:
                LFO->table = m_ALFO_SAW;
                break;
            case 1:
                LFO->table = m_ALFO_SQR;
                break;
            case 2:
                LFO->table = m_ALFO_TRI;
                break;
            case 3:
                LFO->table = m_ALFO_NOI;
                break;
            }
            LFO->scale = m_ASCALES[LFOS];
        } else {
            switch (LFOWS) {
            case 0:
                LFO->table = m_PLFO_SAW;
                break;
            case 1:
                LFO->table = m_PLFO_SQR;
                break;
            case 2:
                LFO->table = m_PLFO_TRI;
                break;
            case 3:
                LFO->table = m_PLFO_NOI;
                break;
            }
            LFO->scale = m_PSCALES[LFOS];
        }
    }

    static constexpr unsigned peak_voices = 32, peak_path = VGM_PEAK_DRY_ONLY;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        s32 smpl = 0, smpr = 0;

        for (int sl = 0; sl < 32; ++sl) {

            m_RBUFDST = m_RINGBUF + m_BUFPTR;

            if (m_Slots[sl].active) {
                SCSP_SLOT* slot = m_Slots + sl;
                u16 Enc;

                s32 sample = UpdateSlot(slot);

                // SDIR ("sound direct") sends the raw sample straight to the output,
                // bypassing the envelope generator AND the TL attenuator (the EG/ALFO
                // bypass is handled in UpdateSlot). BOTH downstream mixes -- the DSP
                // input feed here and the direct-output mix below -- must therefore
                // zero TL when SDIR is set, otherwise a slot programmed with SDIR=1 +
                // a large TL is wrongly muted.
                // (Flash Beats keys its SFX with SDIR=1, TL=0xff = -95 dB; in
                // particular its in-game/"Voice" SFX route only through the DSP
                // (DISDL=0, IMXL>0), so without this the effect path is starved to
                // near-silence.)
                u16 eff_tl = SDIR(slot) ? 0 : TL(slot);
                Enc = ((eff_tl) << 0x0) | ((IMXL(slot)) << 0xd);
                m_DSP.MIXS[ISEL(slot)] += (sample * m_LPANTABLE[Enc]) >> (SHIFT - 2);
                u16 dir_tl = SDIR(slot) ? 0 : TL(slot);
                Enc = ((dir_tl) << 0x0) | ((DIPAN(slot)) << 0x8) | ((DISDL(slot)) << 0xd);
                {
                    const auto dl = (sample * m_LPANTABLE[Enc]) >> SHIFT;
                    const auto dr = (sample * m_RPANTABLE[Enc]) >> SHIFT;
                    smpl += dl;
                    smpr += dr;
                    if (peaks) {
                        peaks[sl][0] = std::max(peaks[sl][0], std::abs(float(dl)) / 131072 * gain);
                        peaks[sl][1] = std::max(peaks[sl][1], std::abs(float(dr)) / 131072 * gain);
                    }
                }
            }

            ++m_BUFPTR;
            m_BUFPTR &= 63;
        }

        m_DSP.Step(*this);
        // Discard this frame even if the DSP stopped or aborted early.
        std::fill_n(m_DSP.MIXS, 16, 0);

        for (int i = 0; i < 16; ++i) {
            SCSP_SLOT* slot = m_Slots + i;
            if (EFSDL(slot)) {
                u16 Enc = ((EFPAN(slot)) << 0x8) | ((EFSDL(slot)) << 0xd);
                smpl += (m_DSP.EFREG[i] * m_LPANTABLE[Enc]) >> SHIFT;
                smpr += (m_DSP.EFREG[i] * m_RPANTABLE[Enc]) >> SHIFT;
            }
        }

        for (int i = 0; i < 2; ++i) {
            s32 sum = i ? smpr : smpl;
            float value = DAC18B() ? float(sum) / 131072 : float(sum >> 2) / 32768;
            out[i] = std::clamp(value, -1.f, 1.f) * gain;
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn scsp_entry = Native<Scsp>::entry;
} // namespace vgm
