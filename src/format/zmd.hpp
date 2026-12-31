// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <array>

namespace vgm {
struct ZmdCommand {
    size_t offset, target{};
    uint8_t op;
    int16_t depth{}; // E6 pitch modulation in 1/64 semitone units.
};
struct ZmdTrack {
    uint16_t channel{};
    size_t depth{};
    std::vector<ZmdCommand> commands;
};
struct ZmdImage {
    ProgramImage image;
    unsigned tempo{120};
    std::array<size_t,201> voices{};
    std::vector<ZmdTrack> tracks{};
    bool pcm{};
    Status unsupported{};
};
Result<ZmdImage> probe_zmd2(std::span<const uint8_t>, const Limits& = {});
}
