// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <span>

namespace vgm {
// Return the first strong local peak close to the best correlation.
// The caller selects the window. Zero means no usable period.
inline double pcm_period(std::span<const int16_t> x, double& periodicity) noexcept {
    periodicity = 0;
    if (x.size() < 32)
        return 0;
    const size_t limit = std::min<size_t>(512, (x.size() + 2) / 4);
    const size_t width = x.size() - limit - 1;
    const double mean = std::accumulate(x.begin(), x.end(), 0.) / double(x.size());
    std::array<double, 514> loss{};
    double threshold = .10;
    for (size_t lag = 7; lag <= limit + 1; ++lag) {
        double cross = 0, a2 = 0, b2 = 0;
        for (size_t i = 0; i < width; ++i) {
            const double a = x[i] - mean, b = x[i + lag] - mean;
            a2 += a * a;
            b2 += b * b;
            cross += a * b;
        }
        loss[lag] = a2 * b2 > 0 ? 1 - cross / std::sqrt(a2 * b2) : 1;
        if (lag >= 8 && lag <= limit)
            threshold = std::min(threshold, loss[lag] + .01);
    }
    for (size_t k = 8; k <= limit; ++k) {
        if (loss[k] > threshold || loss[k] >= loss[k - 1] || loss[k] > loss[k + 1])
            continue;
        // A perfect match needs no interpolation. Unequal edge samples can bias its neighbours.
        if (loss[k] <= 0) {
            if (4 * k > x.size())
                return 0;
            periodicity = 1;
            return double(k);
        }
        const double curvature = (loss[k - 1] - loss[k]) + (loss[k + 1] - loss[k]);
        const double offset = (loss[k - 1] - loss[k + 1]) / (2 * curvature);
        const double t = double(k) + std::clamp(offset, -.5, .5);
        // Test the four-cycle boundary after interpolation, including half-sample periods.
        if (std::round(4 * t) > double(x.size()))
            return 0;
        periodicity = 1 - loss[k];
        return std::clamp(t, 8., std::min(512., double(x.size()) / 4));
    }
    return 0;
}
} // namespace vgm
