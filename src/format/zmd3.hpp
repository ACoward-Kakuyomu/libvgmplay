// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <map>

namespace vgm {
struct Zmd3Op {
    size_t offset{}, destination{}, index{};
    unsigned op{}, value{}, step{}, gate{};
    bool tie{}, returns{};
};
struct Zmd3Track {
    size_t start{};
    unsigned type{}, channel{}, divisor{};
    bool active{}, disabled{}, no_off{};
    std::vector<Zmd3Op> code;
};
struct Zmd3Image {
    ProgramImage image;
    unsigned clock{}, tempo{};
    std::map<unsigned,size_t> tones{};
    std::vector<Zmd3Track> tracks{};
    int bank_type{-1};
    size_t bank_start{}, bank_size{};
};
Result<Zmd3Image> probe_zmd3(std::span<const uint8_t>,const Limits& = {});
}
