// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>
#include <span>

namespace vgm::psx {
struct Bus;
using Stereo = std::array<int16_t, 2>;
const std::array<int16_t, 39>& halfband();

struct Reverb {
    void set_base(uint16_t esa) { cursor = base = unsigned(esa) * 4; }
    Stereo process(Bus&, std::span<const uint16_t, 32>, Stereo input);

  private:
    unsigned base{}, cursor{}, head{};
    bool right{};
    std::array<Stereo, 39> down{}, up{};
    Stereo pair{};
};
}
