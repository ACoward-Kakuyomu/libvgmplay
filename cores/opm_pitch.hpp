// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <ymfm_opm.h>

namespace vgm {
void opm_observe(ymfm::ym2151::fm_engine&, float* out, float (*peaks)[2]);
void opm_latch_release(ymfm::ym2151::fm_engine&, unsigned channel, unsigned released);
double opm_frequency_hz(unsigned clock, std::uint32_t block_freq);
}
