// SPDX-License-Identifier: MIT
#pragma once
#include "../../format/spc.hpp"

namespace vgm::spc {
// One completed tick advances both the bus and the free-running timer divider.
// The DSP consumes state at a sample boundary before the next tick starts.
class Cpu {
public:
    explicit Cpu(SpcState snapshot);
    void tick();
    SpcState state;
    Status error;
    std::array<uint8_t,4> output{};
    uint64_t cycles{};
    bool stopped{}, dsp_write{};
    uint8_t dsp_address() const { return select; }
    bool sample_due() const { return cycles && cycles%32==0; }
    bool boundary() const { return phase==0; }
    unsigned instruction_bytes() const { return bytes; }

private:
    struct Timer { uint8_t target{}, counter{}, value{}; };
    std::array<Timer,3> timers{};
    std::array<uint8_t,4> input{};
    uint8_t control, select;
    unsigned phase{}, length{}, bytes{};
    uint16_t start{}, address{}, pointer{};
    uint8_t op{}, data{}, low{};
    void execute();
    void arithmetic();
    void word();
    void control_flow();
    void memory();
    void implied();
    void branch(bool);
    uint8_t read(uint16_t, bool discard=false);
    void write(uint16_t, uint8_t);
    uint8_t fetch();
    uint16_t dp(unsigned offset) const;
    void flag(unsigned mask, bool set);
    uint8_t nz(uint8_t value);
    uint8_t alu(unsigned kind, uint8_t lhs, uint8_t rhs);
    uint8_t modify(uint8_t);
};
}
