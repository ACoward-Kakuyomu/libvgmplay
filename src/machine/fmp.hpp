// SPDX-License-Identifier: MIT
#pragma once
#include "../format/fmp.hpp"
#include "machine.hpp"
#include <bitset>

namespace vgm {
Result<std::unique_ptr<Machine>> start_fmp(const FmpImage& source, const Limits& limits);
Result<std::unique_ptr<Machine>> start_fmp(std::span<const uint8_t> data, const Limits& limits = {},
                                           std::span<const uint8_t> pvi = {});
// File slots, including the three split FM3 streams. Shared offsets still
// represent independent streams with their own playback state.
class FmpProgress {
    std::bitset<14> active, waiting, looping;
public:
    explicit FmpProgress(const FmpLayout& layout) {
        for (size_t i=0; i<layout.parts.size(); ++i) {
            active[i] = layout.parts[i].start != 0xffff;
            looping[i] = layout.parts[i].loop != 0xffff;
        }
        waiting = active;
    }
    enum Result { more, lap, stopped };
    Result finish(size_t slot) {
        waiting.reset(slot);
        if (!looping[slot]) active.reset(slot);
        if (active.none()) return stopped;
        if (waiting.any()) return more;
        waiting = active;
        return lap;
    }
    bool playing(size_t slot) const { return active[slot]; }
};
} // namespace vgm
