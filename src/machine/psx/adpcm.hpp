// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>

namespace vgm::psx {
const std::array<int16_t, 512>& gaussian();
struct Bus;
uint16_t pitch_step(uint16_t pitch, bool modulated, int16_t previous);
struct Adpcm {
    std::array<int16_t, 4> history{};
    // Index 0..27 within the packet. Data word contains four little-endian nibbles.
    int16_t decode(uint8_t header, uint16_t word, unsigned index);
    int16_t interpolate(uint16_t phase) const;
};
struct Reader {
    Adpcm decoder{};
    uint16_t block{}, repeat{}, header{}, phase{};
    unsigned index{}, decoded{};
    bool ended{};
    int16_t sample(Bus&);
    bool advance(Bus&, uint16_t step);

  private:
    void fetch(Bus&);
};
}
