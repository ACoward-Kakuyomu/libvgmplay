// SPDX-License-Identifier: MIT
#pragma once
#include "machine.hpp"
#include <array>
#include <cstdlib>

namespace vgm {
// Keep dry contributions in step with the machine's pending stereo frames.
// Only a frame actually handed to the renderer belongs to its peak interval.
template<size_t N, size_t Capacity>
class StereoVoices : public SynchronousVoices {
    using Frame = std::array<std::array<int, 2>, N>;
    std::array<vgm_voice_info_v1, N> list{};
    std::array<Frame, Capacity> frames{};
    Frame maximum{};
    size_t queued{};
    bool measuring{}, skipped{};

protected:
    uint32_t muted{};
    explicit StereoVoices(const std::array<const char*, N>& names) {
        for (unsigned i = 0; i < N; ++i)
            list[i] = {sizeof(vgm_voice_info_v1), i, VGM_VOICE_PCM, 0,
                       VGM_VOICE_INFO_MUTE | VGM_VOICE_INFO_STATE, names[i]};
    }
    Frame* next_frame() { return measuring ? &frames[queued++] : nullptr; }
    bool frames_pending() const { return queued != 0; }
    void reset_frames() { queued = 0; clear(measuring); }
    void consume(size_t count, size_t remaining) {
        if (!measuring || !count)
            return;
        // Enabling between pulls can leave one already generated frame unmeasured.
        if (queued < count + remaining) {
            skipped = true;
            count -= std::min(count, count + remaining - queued);
        }
        for (size_t f = 0; f < count; ++f)
            for (unsigned i = 0; i < N; ++i)
                for (unsigned side = 0; side < 2; ++side)
                    maximum[i][side] = std::max(maximum[i][side], std::abs(frames[f][i][side]));
        queued -= count;
        if (queued && count)
            std::move(frames.begin()+count, frames.begin()+count+queued, frames.begin());
    }

public:
    std::span<const vgm_voice_info_v1> info() const override { return list; }
    void mute(uint32_t id, bool value) override {
        if (value) muted |= 1u << id;
        else muted &= ~(1u << id);
    }
    void clear(bool enabled) override {
        measuring = enabled;
        if (!enabled) queued = 0;
        maximum = {};
        skipped = false;
    }
    uint32_t peak_path() const override { return VGM_PEAK_DRY_ONLY; }
    bool skipped_first() const override { return skipped; }
    float peak(uint32_t id, unsigned bus) const override { return maximum[id][bus] / 32768.f; }
};
}
