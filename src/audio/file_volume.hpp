// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/format.hpp>
#include <cmath>

namespace vgm {
inline int volume_modifier(uint8_t raw) {
    if (raw <= 192)
        return raw;
    return raw == 193 ? -64 : int(raw) - 256;
}
inline double file_master(const Metadata& m) {
    return std::exp2(volume_modifier(m.volume_modifier) / 32.);
}
// The host alone applies the compatibility mix. A muted main bus cannot be a reference.
inline double builtin_paired_level(Mode mode, ChipId id, double main, double paired) {
    if (mode != Mode::compatibility || (id != ChipId::ym2203 && id != ChipId::ym2608) || paired == 0)
        return paired;
    if (main == 0)
        return paired * (id == ChipId::ym2203 ? 0.25 : 0.5);
    return main * 0.5;
}
struct FileLevel {
    double gain = 1;
    bool absolute = false, relative = false;

    void apply(const Volume& v) {
        if (v.relative) {
            gain *= v.value / 256.;
            relative = true;
        } else {
            gain = v.value / 256.;
            absolute = true;
            relative = false;
        }
    }
};
} // namespace vgm
