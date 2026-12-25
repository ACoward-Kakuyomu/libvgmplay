// SPDX-License-Identifier: MIT
#include "opm_pitch.hpp"
#include <ymfm.h>
#include <ymfm_fm.h>
// Keep these template definitions out of the OPN and OPL adapters.
#include <ymfm_fm.ipp>

namespace vgm {
double opm_frequency_hz(unsigned clock, std::uint32_t block_freq) {
    // One phase cycle spans 2^20 steps. Exclude operator tuning and LFO.
    const auto step = ymfm::opm_key_code_to_phase_step(block_freq, 0);
    return double(clock) * step / (64.0 * 1048576);
}
}
