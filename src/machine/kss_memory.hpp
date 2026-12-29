// SPDX-License-Identifier: MIT
#pragma once
#include "../format/kss.hpp"
#include <array>

namespace vgm {
// The Player owns the immutable image for the lifetime of each machine.
class KssMemory {
public:
    static Result<KssMemory> start(const KssImage&, uint32_t song);
    void reset();
    Result<uint8_t> read(uint16_t address) const;
    std::optional<RegisterWrite> write(uint16_t address, uint8_t value);
    void select16(uint8_t value);
private:
    KssMemory(const KssImage& k, ProgramState state);
    const KssImage& k_;
    ProgramState state_;
    std::array<std::optional<size_t>, 2> rom_{};
    size_t missing_at_{};
};
}
