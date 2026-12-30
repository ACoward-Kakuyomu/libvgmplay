// SPDX-License-Identifier: MIT
// Adapted from LakeSnes, Copyright (c) 2021-2023 angelo_wf and contributors.
// See third_party/lakesnes/LICENSE.txt.
#pragma once
#include "../../format/spc.hpp"

namespace vgm::spc {
int interpolate(uint8_t phase, std::array<int,4> samples);
int16_t brr_sample(uint8_t header, unsigned nibble, int16_t last, int16_t previous);

struct RateCounter {
    unsigned value{};
    void advance() { value=value ? value-1 : 30719; }
    bool due(unsigned rate) const;
};

class Dsp {
public:
    explicit Dsp(const SpcState& snapshot);
    // Called after each accepted CPU register strobe, including repeated values.
    void written(SpcState& state, uint8_t address);
    struct Source {
        SampleRange range;
        int16_t last{}, previous{};
        bool pending{};
    };
    std::array<Source,8> sources{};
    using Dry = std::array<std::array<int,2>,8>;
    std::array<int16_t,2> sample(SpcState& state, uint32_t muted = 0, Dry* contributions = nullptr);
    struct Status { bool keyed, active; unsigned gain; };
    Status status(unsigned i) const {
        const auto& v = voices[i];
        return {v.started && v.mode != Mode::release, v.started && !v.delay && v.gain > 0, unsigned(v.gain)};
    }

private:
    enum class Mode { attack, decay, sustain, release };
    struct Voice {
        Mode mode{Mode::release};
        bool started{};
        int gain{}, hidden{}, delay{}, phase{};
        uint16_t block{};
        unsigned offset{1}, cursor{};
        std::array<int16_t,12> history{};
        void envelope(const RateCounter&, uint8_t adsr1, uint8_t adsr2, uint8_t gain_reg);
    };
    int voice(SpcState&, unsigned index, int previous);
    std::array<Voice,8> voices{};
    RateCounter counter{};
    unsigned noise{0x4000};
    uint8_t pending{};
    bool even{true};
    unsigned echo_offset{}, echo_length{}, fir_index{};
    std::array<std::array<int,8>,2> fir{};
};
}
