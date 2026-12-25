// SPDX-License-Identifier: MIT
#include "native.hpp"
#include <emu76489.h>
#include <bit>
namespace vgm {
struct Psg {
    static constexpr uint32_t channels = 2;
    uint32_t divider = 16;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_SN76489, 0, VGM_CAP_REG8 | VGM_CAP_STEREO_MASK | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "emu76489",
                                                       "emu76489",
                                                       "1.2.0",
                                                       "bf4ac14ac580d6276341b3b821636d2c1d1b3c52",
                                                       "MIT",
                                                       &support};
    static constexpr uint64_t pssj3_flags = 0x05100022;
    static bool flags(uint64_t v) {
        const auto config = v & ~uint64_t{0x0f000000};
        return v == pssj3_flags || (v & ~uint64_t{0x06000000}) == 0x100009 ||
               config == 0x0f0003 || config == 0x100006 || config == 0x11000c || config == 0x10100022;
    }
    uint32_t seed_mask = 0x8000, white_taps = 9, periodic_tap = 1;
    bool zero_period_1024{}, xnor{};
    bool mono{};
    float scale{};
    bool configure(uint32_t, uint64_t flags) {
        if (flags) {
            seed_mask = 1u << (((flags >> 16) & 255) - 1);
            white_taps = uint32_t(flags & 0xffff);
            if (flags != pssj3_flags)
                periodic_tap = white_taps & (~white_taps + 1u);
        }
        zero_period_1024 = (flags & 0x01000000) != 0;
        divider = (flags & 0x08000000) ? 2 : 16;
        xnor = (flags & 0x10000000) != 0;
        mono = (flags & 0x04000000) != 0;
        scale = (flags & 0x02000000) ? -1.f / 32768 : 1.f / 32768;
        return true;
    }
    // One internal step per call. Native applies the configured clock divider.
    std::unique_ptr<SNG, decltype(&SNG_delete)> chip{SNG_new(16, 1), SNG_delete};
    void reset() {
        if (!chip)
            throw std::bad_alloc();
        SNG_reset(chip.get());
        chip->noise_seed = seed_mask;
        if (zero_period_1024)
            for (auto& period : chip->freq)
                period = 1024;
    }
    bool write(const vgm_write_v1& w) {
        if (w.address)
            return false;
        if (w.kind == VGM_WRITE_STEREO && w.port == 6) {
            if (!mono)
                SNG_writeGGIO(chip.get(), w.value);
            return true;
        }
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        auto v = w.value;
        // Upstream routes all continuation bytes to freq[adr >> 1], out of bounds for 6/7.
        auto latch = chip->adr;
        if (!(v & 128) && ((latch & 1) || latch == 6))
            v = 128 | (latch << 4) | (v & 15);
        const auto seed = chip->noise_seed;
        const bool change_mode = (w.value & 128) && ((v >> 2) & 1) != chip->noise_mode;
        SNG_writeIO(chip.get(), v);
        if (chip->adr == 6)
            chip->noise_seed = xnor && !change_mode ? seed : seed_mask;
        // SNG_writeIO preserves only the ten register bits on partial writes.
        if (zero_period_1024 && chip->adr < 6 && !(chip->adr & 1)) {
            auto& period = chip->freq[chip->adr >> 1];
            if (!period)
                period = 1024;
        }
        return true;
    }
    unsigned muted{};
    unsigned voice_count() const { return 4; }
    void apply_mute(unsigned mask) { muted = mask; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        constexpr const char* names[]{"Tone 1", "Tone 2", "Tone 3", "Noise"};
        return {sizeof(vgm_voice_info_v1), i, uint32_t(i == 3 ? VGM_VOICE_NOISE : VGM_VOICE_TONE), 0,
                VGM_VOICE_INFO_STATE | VGM_VOICE_INFO_MUTE, names[i]};
    }
    void voice_state(unsigned i, unsigned clock, vgm_voice_state_v1& s) {
        s.valid_fields = VGM_VOICE_LEVEL | VGM_VOICE_PAN;
        s.level = i == 3 ? chip->noise_volume : chip->volume[i];
        s.pan_mask = ((chip->stereo >> (i + 4)) & 1) | (((chip->stereo >> i) & 1) << 1);
        if (i < 3 && chip->freq[i] > 1) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = double(clock) / (2 * divider * chip->freq[i]);
        }
    }
    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int32_t pcm[2];
        const auto stereo = chip->stereo;
        chip->stereo &= ~(muted * 0x11u);
        // One upstream step shifts on counter bit 10. Only the low bit feeds
        // this sample, so replace the inserted bit before the next step.
        const bool shift = white_taps != 9 && ((chip->noise_count + 1) & 0x400);
        const auto seed = chip->noise_seed;
        SNG_calc_stereo(chip.get(), pcm);
        if (peaks) {
            for (unsigned i = 0; i < 4; ++i) {
                const float value = std::abs(chip->ch_out[i] * scale);
                if (chip->stereo & (16u << i))
                    peaks[i][0] = std::max(peaks[i][0], value);
                if (chip->stereo & (1u << i))
                    peaks[i][1] = std::max(peaks[i][1], value);
            }
        }
        if (shift) {
            const bool high = chip->noise_mode ? ((std::popcount(seed & white_taps) & 1) != int(xnor))
                                                : (seed & periodic_tap) != 0;
            chip->noise_seed = (seed >> 1) | (high ? seed_mask : 0);
        }
        chip->stereo = stereo;
        for (int i = 0; i < 2; i++)
            out[i] = pcm[i] * scale;
    }
};
extern const vgm_get_plugin_api_fn psg_entry = Native<Psg>::entry;
} // namespace vgm
