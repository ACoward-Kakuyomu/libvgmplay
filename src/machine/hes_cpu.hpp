// SPDX-License-Identifier: MIT
// Adapted from CPU-HuC6280-cpp, Copyright (c) 2022 Kunihiro Ando.
// Replaced platform dependencies with per-access CPU state.
#pragma once
#include "hes_bus.hpp"

namespace vgm::hes {
class Cpu {
public:
    uint8_t a{}, x{}, y{}, s{255}, p{4};
    uint16_t pc{};
    Pages pages{};
    unsigned divisor{3};

    bool boundary() const { return phase == fetch; }
    bool instruction_byte() const { return phase == fetch || phase == operand; }
    bool direct_vdc() const { return phase == vdc; }
    bool unsupported() const { return phase == invalid; }
    uint8_t opcode() const { return op; }
    void interrupt(uint16_t vector);
    Access access() const;
    // CPU cycles to the next access. Use the divisor from before the call.
    unsigned complete(uint8_t input);

private:
    enum Phase { fetch, operand, indirect_low, indirect_high, read, write, vdc, read_x,
                 push, pull, vector_low, vector_high, transferring, invalid };
    Phase phase{fetch};
    Transfer transfer;
    uint8_t op{}, args[6]{}, size{}, index{}, data{}, low{};
    uint16_t addr{}, target{};
    unsigned elapsed{}, cycles{};
    bool use_x{};
    unsigned execute();
    unsigned memory();
    unsigned apply(uint8_t value);
    unsigned finish();
    void nz(uint8_t value);
    void flag(uint8_t mask, bool on);
    uint8_t add(uint8_t lhs, uint8_t rhs, bool subtract);
};
}
