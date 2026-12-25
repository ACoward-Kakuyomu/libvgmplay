// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cmath>

namespace vgm {
// Called from the instrumented ymfm copy at the original FM summing point.
template <class Fm, unsigned Buses>
void opl_output(Fm& fm, typename Fm::output_data& sum, unsigned shift, float (*peaks)[Buses],
                int left = 0, int right = 0) {
    if (!peaks) {
        fm.output(sum, shift, 32767, Fm::ALL_CHANNELS);
        return;
    }
    auto measure = [&](unsigned i, const auto& before) {
        for (unsigned j = 0; j < Fm::OUTPUTS; ++j) {
            unsigned bus = j;
            float value = std::abs(float(sum.data[j] - before.data[j])) / 32768;
            if constexpr (Buses == 6) {
                // OPL4 routes C/D directly and A/B through the shared mix.
                bus = j < 2 ? j + 4 : j - 2;
                if (j < 2)
                    value *= float(j ? right : left) / 2048;
            }
            peaks[i][bus] = std::max(peaks[i][bus], value);
        }
    };
    fm.observe_output(measure, sum, shift, 32767, Fm::ALL_CHANNELS);
}
} // namespace vgm
