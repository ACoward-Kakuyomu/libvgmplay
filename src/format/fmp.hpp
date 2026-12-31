// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <array>

namespace vgm {
enum class FmpKind { fm, ssg, rhythm, adpcm };
struct FmpPart {
    FmpKind kind{};
    uint16_t start{0xffff}, loop{0xffff}, end{}; // exclusive end, in file bytes
};
struct FmpSample {
    uint16_t start{}, end{}, delta{};
};
struct FmpLayout {
    std::array<uint16_t,256> sample_refs{}; // 71h command offset, zero if unused
    std::array<FmpSample,256> samples{};
    uint8_t version{}, bar{}, flags{};
    uint16_t fm{}, adpcm{0xffff}, ssg{0xffff};
    std::array<FmpPart,14> parts{}; // file order, including unused slots
    std::string pvi, ppz;
    std::array<std::string,3> comments;
    bool pdzf{};
};
struct FmpImage {
    ProgramImage image;
    FmpLayout layout;
    Status add(std::string_view name, std::span<const uint8_t> bank);
};
Result<FmpLayout> inspect_fmp(std::span<const uint8_t> data);
Result<std::span<const uint8_t>> bind_pvi(FmpLayout& f, std::span<const uint8_t> song,
                                          std::span<const uint8_t> bank);
} // namespace vgm
