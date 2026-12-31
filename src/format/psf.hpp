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

    static constexpr size_t point_bytes = 3u << 20;
    size_t seek_slots() const {
        // Decoded inputs are already charged. Composition allocates a separate image.
        const auto reserved = image.ram_bytes() + 640 * 1024 +
                              (image.resource_count() ? image.bytes().size() : 0);
        if (remaining.memory <= reserved)
            return 0;
        const size_t available = remaining.memory - reserved;
        constexpr size_t scratch = 4u << 20, cap = 64u << 20;
        return available > scratch ? ((available < cap ? available : cap) - scratch) / point_bytes : 0;
    }
};
Result<PsfImage> probe_psf(std::span<const uint8_t>, Mode = Mode::strict, const Limits& = {});
}
