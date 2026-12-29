// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"

namespace vgm {
struct PsfImage {
    ProgramImage image; // Text or completed composite. Load at the physical RAM offset below.
    uint32_t load, pc, sp;
    uint32_t refresh{};
    double volume{1.};
    std::string title{}, artist{};
    std::optional<uint64_t> duration{}, fade{};
    std::vector<Diagnostic> warnings{};

    Status supply(std::string_view, std::span<const uint8_t>, std::vector<Diagnostic>&);
    std::string name{};
    bool base{};
    std::vector<std::string> refs{};
    std::vector<PsfImage> layers{}; // Flat list of unique, validated libraries until composition.
    Limits remaining{};
    Mode mode{Mode::strict};
};
Result<PsfImage> probe_psf(std::span<const uint8_t>, Mode = Mode::strict, const Limits& = {});
}
