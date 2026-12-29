// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>

namespace vgm::hes {
struct Pages {
    std::array<uint8_t,8> mpr;
    uint8_t latch{};
    uint32_t physical(uint16_t logical) const {
        return (uint32_t(mpr[logical >> 13]) << 13) | (logical & 0x1fff);
    }
    void tam(uint8_t mask, uint8_t value);
    uint8_t tma(uint8_t mask) const;
};

struct Interrupts {
    static constexpr uint64_t frame = 1365*262, divider = 3072;
    uint64_t vblank_at{frame}, timer_at{};
    uint8_t mask{}, pending{}, counter{}, reload{};
    bool vblank_enabled{};
    void enable_timer(uint64_t now, bool enable);
    void advance(uint64_t now);
    uint16_t vector() const;
    uint8_t read_status();
    void ack_timer() { pending &= 0xfb; }
};

struct Access {
    uint16_t address;
    bool write{};
    uint8_t value{};
};

// One access per dispatch. The caller adds any device wait to the returned CPU cycles.
class Transfer {
public:
    Transfer() = default;
    Transfer(uint8_t op, uint16_t src, uint16_t dst, uint16_t length)
        : phase(push_y), opcode(op), source(src), destination(dst), remaining(length ? length : 65536u) {}
    bool active() const { return phase != idle; }
    Access access(uint8_t s, uint8_t y, uint8_t a, uint8_t x) const;
    unsigned complete(uint8_t input, uint8_t& s, uint8_t& y, uint8_t& a, uint8_t& x);

private:
    enum Phase { idle, push_y, push_a, push_x, read_byte, write_byte, pop_x, pop_a, pop_y };
    Phase phase{};
    uint8_t opcode{}, data{};
    uint16_t source{}, destination{};
    uint32_t remaining{};
    int alternate{1};
};
}
