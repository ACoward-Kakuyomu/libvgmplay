// SPDX-License-Identifier: MIT
#pragma once
#include "nsf_units.hpp"

namespace vgm::nsf {
struct Dmc {
    uint16_t start{0xc000}, address{}, length{1}, remaining{};
    uint8_t sample{}, buffer{}, shift{}, bits{8};
    int timer{}, period{};
    bool loop{}, irq_enabled{}, irq{}, full{}, silent{true};

    bool request() const { return remaining && !full; }
    void supply(uint8_t data);
    void tick();
};

struct Vrc6 {
    bool write(uint16_t address, uint8_t value);
    int tick();
    std::array<int,3> output{};
    unsigned shift() const { return (flags & 4) ? 8 : (flags & 2) ? 4 : 0; }
    bool halted() const { return flags & 1; }
    const auto& voice(unsigned i) const { return voices[i]; }
private:
    struct Voice {
        int period{}, remaining{}, step{};
        uint8_t control{};
        bool enabled{};
    };
    std::array<Voice,3> voices{};
    uint8_t accumulator{}, flags{};
};

struct N163 {
    void select(uint8_t value) { selector = value; }
    uint8_t read() { return ram[index()]; }
    void write(uint8_t value) { ram[index()] = value; }
    int tick();
    unsigned count() const { return 1+((ram[0x7f] >> 4) & 7); }
    unsigned owner() const { return slot; }
    struct Parameters { int frequency, length, volume; };
    Parameters parameters(unsigned i) const {
        const auto* v = ram.data() + (0x78 - i*8);
        return {v[0] | (v[2] << 8) | ((v[4] & 3) << 16),
                256 - (v[4] & 0xfc), v[7] & 15};
    }
private:
    size_t index() {
        const auto address = selector & 127;
        if (selector & 128)
            selector = uint8_t(128 | ((address + 1) & 127));
        return address;
    }
    std::array<uint8_t,128> ram{};
    uint8_t selector{};
    unsigned slot{7};
    int cycles{}, output{};
};

struct Mmc5 {
    bool write(uint16_t address, uint8_t value);
    uint8_t status() const { return uint8_t((pulse[0].length ? 1 : 0) | (pulse[1].length ? 2 : 0)); }
    bool irq() const { return pending && (control & 128); }
    uint8_t acknowledge() {
        const uint8_t value = irq() ? 128 : 0;
        pending = false;
        return value;
    }
    void observe(uint16_t address, uint8_t value) {
        if ((control & 1) && address >= 0x8000 && address < 0xc000)
            input(value);
    }
    int tick();
    uint8_t dac{};
    std::array<int,2> output{};
    const Square& voice(unsigned i) const { return pulse[i]; }
private:
    void input(uint8_t value) {
        pending = value == 0;
        if (value)
            dac = value;
    }
    Square pulse[2]{Square(true),Square(false)};
    int divider{};
    uint8_t control{};
    bool pending{};
};

struct Apu {
    explicit Apu(bool is_pal);
    void write(uint16_t address, uint8_t value);
    uint8_t status();
    bool irq() const { return frameIrqActive || dmc.irq || mmc5.irq(); }
    void tick(uint8_t devices = 0);
    Vrc6 vrc6;
    N163 n163;
    Mmc5 mmc5;
    Fds fds{96000};

    Square square1{true}, square2{false};
    Triangle triangle;
    Noise noise;
    Dmc dmc;
    // Inputs to the two nonlinear tables, in sixteenths of a DAC step.
    using Levels = std::array<uint16_t,5>;
    Levels levels{};
    // Absolute post-mute contributions of IDs 5..19 before shared DC removal.
    std::array<float,15> expansion{};
    uint32_t mute{};
    bool ready{};
    double left{};
private:
    std::array<int,3> vrc6_sum{};
    std::array<int,2> pulse_sum{};
    std::array<int,8> n163_sum{};
    int dac_sum{};
    double mmc5_dc{};
    double vrc6_dc{}, n163_dc{};
    bool pal, frameIrqActive{}, frameIrqEnabled{};
    int frameStep{}, frameCounter{}, sequence{}, next_sequence{}, delay{};
    uint32_t phase{};
    bool odd{};
    int accCount{}, smpSquare1{}, smpSquare2{}, smpTriangle{}, smpDmc{}, triValue{};

    double prevL{}, prevR{}, accL{}, accR{}, dcValue{}, right{};
    std::array<int,512> squareTable{};
    std::array<int,3264> tndTable{};
#include "nsf_clocks.inc"
};
}
