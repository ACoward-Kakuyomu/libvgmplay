// SPDX-License-Identifier: MIT
#pragma once
#include "adpcm.hpp"
#include "reverb.hpp"
#include "spu.h"
#include <vgm/format.hpp>

namespace vgm::psx {
struct Voice {
    Reader reader{};
    enum Stage { attack, decay, sustain, release } stage{release};
    float level{};
    void envelope(spu_device&, uint16_t low, uint16_t high);
};
struct Sound {
    Sound();
    std::array<Voice, 24> voices{};
    std::array<uint16_t, 256> reg{};
    spu_device rates;
    Reverb reverb;
    unsigned capture{}, noise_phase{}, seed{12345};
    int16_t noise{32767};
    uint16_t read(unsigned offset) const;
    void write(unsigned offset, uint16_t value);
    std::array<float, 2> sample(Bus&);
};
}
