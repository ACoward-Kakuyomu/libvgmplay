// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include "sample_ram.hpp"

namespace vgm {
struct SpcState {
    uint16_t pc;
    uint8_t a, x, y, psw, sp;
    std::vector<uint8_t> ram;
    std::array<uint8_t, 128> dsp;
    SampleRamWrites<65536> writes{};
    void store(uint16_t addr, uint8_t value) {
        writes.mark(addr);
        ram[addr] = value;
    }
};
struct SpcTags {
    std::string title, game, artist, dumper, comment;
    std::optional<uint64_t> duration, fade, intro, loop;
    std::optional<uint32_t> repeat;
};
struct SpcImage {
    ProgramImage image;
    SpcTags tags{};
    std::vector<Diagnostic> warnings{};
    SpcState restore() const;
};
Result<SpcImage> probe_spc(std::span<const uint8_t>, Mode = Mode::strict, const Limits& = {});
}
