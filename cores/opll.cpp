// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Muted generation adapted from ymfm opll_base::generate, Copyright (c) 2021 Aaron Giles.
// See THIRD_PARTY_NOTICES.md for the BSD-3-Clause notice.
#include "native.hpp"
#include "opll_voices.hpp"
#include <ymfm_opl.h>
// Muted rendering calls fm_engine_base directly. Instantiate it here even if
// the optimized ymfm translation unit inlines its own calls.
#include <ymfm_fm.ipp>
#include <optional>
namespace vgm {
namespace {
struct Opll : ymfm::ymfm_interface, OpllVoices {
    static constexpr uint32_t channels = 1, divider = 72;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_YM2413, 0, VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{
        sizeof(vgm_core_descriptor_v1),
        1,
        "ymfm.opll",
        "ymfm YM2413",
        "1.2.0",
        "7c14828549bcfc0fde5347aa32518eb25386d68b",
        "BSD-3-Clause",
        &support};
    static bool flags(uint64_t v) { return !v; }
    struct Engine : ymfm::ym2413 {
        using ymfm::ym2413::ym2413;
        using ymfm::ym2413::m_fm;
    };
    std::optional<Engine> chip;
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) {
        auto& r = chip->m_fm.regs();
        describe_opll(i, r.read(14), r.read(uint16_t(16 + i)), r.read(uint16_t(32 + i)),
                      r.read(uint16_t(48 + i)), clock, s);
    }
    void reset() {
        clear_bank();
        chip.emplace(*this, bank + 8);
        chip->reset();
    }
    bool memory(const vgm_memory_v1& m, bool custom = false) {
        if (!load_melody(m, false, custom))
            return false;
        chip->set_instrument_data(bank + 8);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (!has_rhythm && w.address == 14 && (w.value & 32))
            return false;
        if (!ready || w.kind != VGM_WRITE_REG || w.port)
            return false;
        chip->write_address(uint8_t(w.address));
        chip->write_data(uint8_t(w.value));
        return true;
    }
    static constexpr unsigned peak_voices = 9;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        ymfm::ym2413::output_data pcm;
        if (!muted && !peaks) {
            chip->generate(&pcm);
        } else {
            // Match ymfm opll_base::generate, keeping muted operators' feedback up to date.
            auto& fm = chip->m_fm;
            constexpr auto all = Engine::fm_engine::ALL_CHANNELS;
            fm.clock(all);
            ymfm::ym2413::output_data discarded;
            fm.output(discarded.clear(), 5, 256, muted);
            pcm.clear();
            if (peaks) {
                for (unsigned i = 0; i < peak_voices; ++i) {
                    if (muted & (1u << i))
                        continue;
                    int before = pcm.data[0] + pcm.data[1];
                    fm.output(pcm, 5, 256, 1u << i);
                    int signal = pcm.data[0] + pcm.data[1] - before;
                    peaks[i][0] = std::max(peaks[i][0], std::abs(float(signal)) / (256 * 9));
                }
            } else
                fm.output(pcm, 5, 256, all & ~muted);
            for (int i = 0; i < 2; ++i)
                pcm.data[i] = pcm.data[i] * 128 / 9;
        }
        *out = (pcm.data[0] + pcm.data[1]) / 32768.f;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn opll_entry = Native<Opll>::entry;
} // namespace vgm
