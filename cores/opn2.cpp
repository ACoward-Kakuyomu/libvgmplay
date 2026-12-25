// SPDX-License-Identifier: MIT
#include "native.hpp"
#include "opn_voices.hpp"
#include <ymfm_fm.ipp>
#include <optional>
namespace vgm {
namespace {
struct Opn2 : ymfm::ymfm_interface {
    static constexpr uint32_t channels = 2, divider = 144;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_YM2612, 0, VGM_CAP_REG8 | VGM_CAP_PORT | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_chip_support_v1 variants[]{
        support, {VGM_CHIP_YM2612, VGM_VARIANT_YM3438, support.capabilities}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       2,
                                                       "ymfm.opn2",
                                                       "ymfm YM2612 / YM3438",
                                                       "1.2.0",
                                                       "7c14828549bcfc0fde5347aa32518eb25386d68b",
                                                       "BSD-3-Clause",
                                                       variants};
    static bool flags(uint64_t v) { return !v; }
    // ym3438 inherits the register, timer and DAC state; only generate differs.
    static constexpr unsigned peak_voices = 6;
    struct Engine : ObservedOpn<ymfm::ym3438> {
        using ObservedOpn::ObservedOpn;
        void observe_output(output_data& pcm, bool cmos, float (*peaks)[2]) {
            m_fm.clock(fm_engine::ALL_CHANNELS);
            pcm.clear();
            const int factor = cmos ? 128 : 128 * 64;
            const int divisor = cmos ? 6 : 6 * 65;
            for (unsigned i = 0; i < peak_voices; ++i) {
                output_data raw{};
                if (i == 5 && m_dac_enable) {
                    const int value = int(m_dac_data ^ 256) - 256;
                    raw.data[0] = m_fm.regs().ch_output_0(0x102) ? value : 0;
                    raw.data[1] = m_fm.regs().ch_output_1(0x102) ? value : 0;
                } else {
                    m_fm.output(raw, 5, 256, 1u << i);
                }
                for (unsigned b = 0; b < 2; ++b) {
                    const int sample = raw.data[b];
                    // Only the audio path includes the YM2612 DAC's nonzero idle level.
                    float level = float(std::abs(sample) * factor) / float(divisor * 32768);
                    peaks[i][b] = std::max(peaks[i][b], level);
                    pcm.data[b] += cmos ? sample : dac_discontinuity(sample);
                }
            }
            for (auto& value : pcm.data)
                value = value * factor / divisor;
        }
    };
    std::optional<Engine> chip;
    unsigned voice_count() const { return chip->voice_count(); }
    vgm_voice_info_v1 voice_info(unsigned i) const { return chip->voice_info(i); }
    void voice_state(unsigned id, unsigned clock, vgm_voice_state_v1& s) {
        chip->voice_state(id, clock, s);
    }
    bool cmos{};
    bool configure(uint32_t variant, uint64_t) {
        cmos = variant == VGM_VARIANT_YM3438;
        return true;
    }
    int32_t remaining[2]{};
    void ymfm_set_timer(uint32_t id, int32_t clocks) override { remaining[id] = clocks; }
    void reset() {
        // ym2612::reset alone leaves the DAC latch intact.
        remaining[0] = remaining[1] = -1;
        chip.emplace(*this);
        chip->reset();
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_PORT || w.port > 1)
            return false;
        chip->write(w.port * 2, uint8_t(w.address));
        chip->write(w.port * 2 + 1, uint8_t(w.value));
        chip->observe_key(w);
        return true;
    }
    void sample(float* out, float (*peaks)[2] = nullptr) {
        ymfm::ym2612::output_data pcm;
        if (peaks)
            chip->observe_output(pcm, cmos, peaks);
        else if (cmos)
            chip->generate(&pcm);
        else
            chip->ymfm::ym2612::generate(&pcm);
        for (int i = 0; i < 2; i++) {
            out[i] = pcm.data[i] / 32768.f;
            // OPN2 timer periods are integral multiples of the sample clock divider.
            if (remaining[i] > 0 && (remaining[i] -= int32_t(divider)) <= 0)
                m_engine->engine_timer_expired(i);
        }
    }
};
} // namespace
extern const vgm_get_plugin_api_fn opn2_entry = Native<Opn2>::entry;
} // namespace vgm
