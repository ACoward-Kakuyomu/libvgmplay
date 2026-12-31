// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include "opm_pitch.hpp"
#include <ymfm.h>
#include <ymfm_fm.h>
// Keep these template definitions out of the OPN and OPL adapters.
#include <ymfm_fm.ipp>

namespace vgm {
// Commit falling edges before another write at the same time can cancel
// them. Do not advance the envelope clock, timers, feedback or PCM.
void opm_latch_release(ymfm::ym2151::fm_engine& fm, unsigned channel, unsigned released) {
    for (unsigned i = 0; i < 4; ++i)
        if (released & (1u << i))
            fm.debug_channel(channel)->debug_operator(i)->prepare();
}

// Disjoint masks visit each channel exactly once, including its feedback update.
void opm_observe(ymfm::ym2151::fm_engine& fm, float* out, float (*peaks)[2]) {
    ymfm::ym2151::output_data sum{};
    fm.clock(ymfm::ym2151::fm_engine::ALL_CHANNELS);
    for (unsigned i = 0; i < 8; ++i) {
        auto before = sum;
        fm.output(sum, 0, 32767, 1u << i);
        for (unsigned b = 0; b < 2; ++b)
            peaks[i][b] = std::max(peaks[i][b], std::abs(float(sum.data[b] - before.data[b])) / 32768);
    }
    sum.roundtrip_fp();
    for (unsigned b = 0; b < 2; ++b)
        out[b] = float(sum.data[b]) / 32768;
}

double opm_frequency_hz(unsigned clock, std::uint32_t block_freq) {
    // One phase cycle spans 2^20 steps. Exclude operator tuning and LFO.
    const auto step = ymfm::opm_key_code_to_phase_step(block_freq, 0);
    return double(clock) * step / (64.0 * 1048576);
}
}
