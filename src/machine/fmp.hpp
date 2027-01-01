// SPDX-License-Identifier: MIT
#pragma once
#include "../format/fmp.hpp"
#include "machine.hpp"
#include "stereo_voices.hpp"
#include <bitset>

namespace vgm {
inline constexpr size_t ppz_capacity=(256*62400+44099)/44100+1;
class Ppz8 final : public StereoVoices<8,ppz_capacity> {
    struct Voice {
        uint64_t phase{}, step{};
        uint32_t end{}, loop{UINT32_MAX};
        uint8_t instrument{}, volume{8}, pan{5};
    };
    PpzBank bank;
    std::vector<int16_t> decoded;
    std::array<Voice,8> voices{};
    std::array<float,2*ppz_capacity> samples{};
    uint64_t frame{};
    size_t queued{};
    uint16_t gain;
    Ppz8(const PpzBank&, std::span<const uint8_t>, size_t count, uint16_t gain);
    bool generate(uint64_t end);
public:
    static Result<std::unique_ptr<Ppz8>> create(const PpzBank&, std::span<const uint8_t> wave,
                                               size_t budget, uint16_t gain);
    void reset();
    Status start(unsigned id, uint8_t instrument, uint32_t loop=UINT32_MAX, uint32_t end=UINT32_MAX);
    void stop(unsigned id) { voices[id].end=0; }
    void speed(unsigned id, uint32_t value);
    void volume(unsigned id, uint8_t value) { if (value<16) voices[id].volume=value; }
    void pan(unsigned id, uint8_t value) { if (value<10) voices[id].pan=value; }
    bool advance_to(uint64_t cycle) { return generate(cycle/128); }
    size_t drain(std::span<float>);
    vgm_voice_state_v1 state(uint32_t id) const override;
};

Result<std::unique_ptr<Machine>> start_fmp(const FmpImage& source, const Limits& limits, bool scan = false);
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
