// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <array>
#include <bitset>

namespace vgm {
struct PdxSample { uint32_t offset, length; };
using PdxIndex = std::array<PdxSample,96>;
PdxIndex read_pdx(std::span<const uint8_t>, std::bitset<96> used, bool pcm8, Mode = Mode::strict);
size_t decode_lzx(std::span<const uint8_t> input, size_t at, std::span<uint8_t> output);

struct MdxImage {
    ProgramImage image;
    std::string title;
    size_t parts;
    bool pcm8{};
    bool multi_bank{};
    bool bank_selected{};
    uint8_t initial_bank{};
    size_t bank_entries{};
    PdxSample bank_sample(unsigned index) const;
    Mode mode{Mode::strict};
    bool warned_missing_instrument{};
    std::array<size_t,16> start{}, loop{}; // Absolute offsets, zero for no loop.
    std::array<size_t,256> voice{};
    std::bitset<96> used{};
    PdxIndex sample{};
    Status unsupported{};
    std::vector<Diagnostic> warnings{};
    void discard_unused_pdx() {
        if (used.none()) image.resources_.clear();
    }
    Status add(std::string_view, std::span<const uint8_t>, std::vector<Diagnostic>&);
    Status add(std::string_view name, std::span<const uint8_t> data) { return add(name,data,warnings); }
};
Result<MdxImage> probe_mdx(std::span<const uint8_t>, Mode = Mode::strict, const Limits& = {});
}
