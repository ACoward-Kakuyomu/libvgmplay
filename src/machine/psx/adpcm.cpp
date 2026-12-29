// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) pSXAuthor, R. Belmont
// Copyright (c) 2026 kyorohiro (standalone adaptation and C interface)
// Adapted from Tetorica cd57151d84d443e9e507c9ac0c63e47c723baeeb mame-ps1-spu/spu.cpp.
// Terms: third_party/tetorica/cores/mame-ps1-spu/LICENSE
// Decode on demand, saturate prediction, remap reserved shifts and generate coefficients by formula.
#include "adpcm.hpp"
#include "machine.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vgm::psx {
const std::array<int16_t, 512>& gaussian() {
    static const auto table = [] {
        std::array<double, 512> raw{};
        double sum = 0.;
        for (unsigned j = 0; j < 512; ++j) {
            const double x = std::numbers::pi * (511.5 - j);
            const double c = std::cos(2 * x / 1023);
            raw[j] = (0.34 + 0.5 * c + 0.16 * c * c) * std::sin(x / 500) / x;
            sum += raw[j];
        }
        std::array<int16_t, 512> result{};
        for (unsigned i = 0; i < 128; ++i) {
            const std::array<unsigned, 4> taps{255 - i, 511 - i, 256 + i, i};
            double mean = 0;
            for (auto j : taps)
                mean += raw[j] * 0.25;
            for (auto j : taps)
                result[j] = int16_t(std::lround(8160 + (raw[j] - mean) * (4177920 / sum)));
        }
        return result;
    }();
    return table;
}
int16_t Adpcm::decode(uint8_t header, uint16_t word, unsigned index) {
    constexpr int filters[][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    const auto& f = filters[header < 0x50 ? header >> 4 : 0];
    const int shift = (header & 15) > 12 ? 9 : header & 15;
    const int nibble = (word >> ((index & 3) * 4)) & 15;
    const int delta = (nibble < 8 ? nibble : nibble - 16) * (4096 >> shift);
    const int prediction = (history[3] * f[0] + history[2] * f[1] + 32) >> 6;
    history = {history[1], history[2], history[3], int16_t(std::clamp(delta + prediction, -32768, 32767))};
    return history[3];
}
int16_t Adpcm::interpolate(uint16_t phase) const {
    const auto& g = gaussian();
    const unsigned i = (phase >> 4) & 255;
    const int v = ((g[255 - i] * history[0]) >> 15) + ((g[511 - i] * history[1]) >> 15) +
                  ((g[256 + i] * history[2]) >> 15) + ((g[i] * history[3]) >> 15);
    return int16_t(std::clamp(v, -32768, 32767));
}
}

namespace vgm::psx {
uint16_t pitch_step(uint16_t pitch, bool modulated, int16_t previous) {
    if (modulated)
        pitch = uint16_t((int32_t(int16_t(pitch)) * (32768 + int32_t(previous))) >> 15);
    return std::min<uint16_t>(pitch, 0x4000);
}
void Reader::fetch(Bus& bus) {
    // Addresses in the voice registers count eight bytes, RAM indexes count halfwords.
    const unsigned base = 4u * block;
    if (!decoded) {
        header = bus.sound_word(base);
        if (header & 0x400)
            repeat = block;
    }
    while (decoded <= index) {
        decoder.decode(uint8_t(header), bus.sound_word(base + 1 + decoded / 4), decoded);
        ++decoded;
    }
}
int16_t Reader::sample(Bus& bus) {
    fetch(bus);
    return decoder.interpolate(phase);
}
bool Reader::advance(Bus& bus, uint16_t step) {
    unsigned pos = phase + step;
    phase = uint16_t(pos & 4095);
    index += pos >> 12;
    if (index < 28)
        return false;
    // Complete skipped source samples for predictor continuity. Defer the
    // next block read until the next output sample, including during silence.
    unsigned remainder = index - 28;
    index = 27;
    fetch(bus);
    index = remainder;
    decoded = 0;
    if (header & 0x100) {
        ended = true;
        block = repeat;
        return !(header & 0x200);
    }
    block = uint16_t(block + 2);
    return false;
}
}
