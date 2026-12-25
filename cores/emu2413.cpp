// SPDX-License-Identifier: MIT
#include "native.hpp"
#include "opll_voices.hpp"
#include <emu2413.h>

namespace vgm {
namespace {
struct Emu2413 : OpllVoices {
    static constexpr uint32_t channels = 1, divider = 72;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_YM2413, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_chip_support_v1 variants[]{
        support, {VGM_CHIP_YM2413, VGM_VARIANT_VRC7, support.capabilities}};
    static constexpr vgm_core_descriptor_v1 descriptor{
        sizeof(vgm_core_descriptor_v1),
        2,
        "emu2413",
        "emu2413 YM2413",
        "1.2.0",
        "cfcf0386c8bc1eba283cd032c5e27e75ee10d94d",
        "MIT",
        variants};
    static bool flags(uint64_t v) { return !v; }

    bool configure(uint32_t variant, uint64_t) {
        vrc7 = variant == VGM_VARIANT_VRC7;
        return true;
    }
    unsigned voice_count() const { return vrc7 ? 6 : 9; }

    // One step per call without upstream resampling. Native tracks clock / 72 exactly.
    std::unique_ptr<OPLL, decltype(&OPLL_delete)> chip{OPLL_new(72, 1), OPLL_delete};
    void reset() {
        if (!chip)
            throw std::bad_alloc();
        OPLL_reset(chip.get());
        if (vrc7)
            OPLL_setChipType(chip.get(), OPLL_VRC7);
        clear_bank();
    }
    bool memory(const vgm_memory_v1& m, bool custom = false) {
        if (!load_melody(m, vrc7, custom))
            return false;
        OPLL_setPatch(chip.get(), bank);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (!vrc7 && !has_rhythm && w.address == 14 && (w.value & 32))
            return false;
        if (!ready || w.kind != VGM_WRITE_REG || w.port)
            return false;
        // The upstream VRC7 mode disables rhythm but still renders all nine
        // channels. Exclude channels 7-9 and the mirror of channel 7.
        const auto slot = w.address & 15;
        if (vrc7 && (w.address == 0x0e || (w.address >= 0x10 && ((slot >= 6 && slot <= 8) || slot == 15))))
            return true;
        OPLL_writeReg(chip.get(), w.address, uint8_t(w.value));
        return true;
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) {
        auto* r = chip->reg;
        describe_opll(i, r[14], r[16 + i], r[32 + i], r[48 + i], clock, s);
    }
    static constexpr unsigned peak_voices = 9;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        int sample = OPLL_calc(chip.get());
        if (muted || peaks) {
            // Keep all feedback and noise updates. Remove both roles of each physical channel.
            constexpr unsigned ids[]{0,1,2,3,4,5,6,7,8,6,7,7,8,8};
            int signal[9]{};
            for (unsigned i = 0; i < 14; ++i) {
                if (muted & (1u << ids[i]))
                    sample -= chip->ch_out[i];
                else if (peaks)
                    signal[ids[i]] += chip->ch_out[i];
            }
            if (peaks)
                for (unsigned i = 0; i < voice_count(); ++i)
                    peaks[i][0] = std::max(peaks[i][0], std::abs(float(signal[i])) / 32768);
        }
        *out = int16_t(sample) / 32768.f;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn emu2413_entry = Native<Emu2413>::entry;
} // namespace vgm
