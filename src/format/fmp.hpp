// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <array>

namespace vgm {
inline constexpr size_t fmp_opna_ram_size = 256 * 1024;
enum class FmpKind { fm, ssg, rhythm, adpcm };
struct FmpPart {
    FmpKind kind{};
    uint16_t start{0xffff}, loop{0xffff}, end{}; // exclusive end, in file bytes
};
struct FmpSample {
    uint16_t start{}, end{}, delta{};
    bool suppressed{};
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
    uint16_t z8x_hint{}; // Offset of the first byte after the third comment line.
};
struct PpzBank {
    // Contiguous half-open ranges in decoded mono samples. Unused ends stay zero.
    std::array<uint32_t,129> boundary{};
};
Result<PpzBank> inspect_ppz_pvi(std::span<const uint8_t> bank);
struct FmpImage {
    ProgramImage image;
    FmpLayout layout;
    Mode mode;
    std::optional<uint32_t> opna_index, ppz_index;
    PpzBank ppz_bank{};
    Status add(std::string_view name, std::span<const uint8_t> bank,
               std::vector<Diagnostic>& warnings);
};
Result<FmpLayout> inspect_fmp(std::span<const uint8_t> data);
Result<std::span<const uint8_t>> bind_pvi(FmpLayout& f, std::span<const uint8_t> song,
                                          std::span<const uint8_t> bank, Status* correction = nullptr);
} // namespace vgm
