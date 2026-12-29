// SPDX-License-Identifier: MIT
#include "hes_bus.hpp"
#include <bit>
#include <cassert>

namespace vgm::hes {
void Pages::tam(uint8_t mask, uint8_t value) {
    if (!mask)
        return;
    latch = value;
    for (unsigned i = 0; i < mpr.size(); ++i)
        if (mask & (1u << i))
            mpr[i] = value;
}

uint8_t Pages::tma(uint8_t mask) const {
    return mask ? mpr[std::bit_width(unsigned(mask))-1] : latch;
}

void Interrupts::enable_timer(uint64_t now, bool enable) {
    if (!enable)
        timer_at = 0;
    else if (!timer_at) {
        counter = reload;
        timer_at = now + divider;
    }
}

void Interrupts::advance(uint64_t now) {
    if (now >= vblank_at) {
        if (vblank_enabled)
            pending |= 2;
        vblank_at += ((now - vblank_at)/frame + 1)*frame;
    }
    if (!timer_at || now < timer_at)
        return;
    const auto steps = (now - timer_at)/divider + 1;
    timer_at += steps*divider;
    if (steps <= counter)
        counter = uint8_t(counter - steps);
    else {
        pending |= 4;
        counter = uint8_t(reload - (steps - counter - 1) % (reload + 1u));
    }
}

uint16_t Interrupts::vector() const {
    const int allowed = pending & ~mask;
    return allowed & 4 ? 0xfffa : allowed & 2 ? 0xfff8 : 0;
}

uint8_t Interrupts::read_status() {
    const bool blank = pending & 2;
    pending &= 0xfd;
    return blank ? 0x20 : 0;
}

Access Transfer::access(uint8_t s, uint8_t y, uint8_t a, uint8_t x) const {
    assert(active());
    if (phase == read_byte)
        return {source};
    if (phase == write_byte)
        return {destination, true, data};
    if (phase <= push_x)
        return {uint16_t(0x2100 | s), true, phase == push_y ? y : phase == push_a ? a : x};
    return {uint16_t(0x2100 | uint8_t(s + 1))};
}

unsigned Transfer::complete(uint8_t input, uint8_t& s, uint8_t& y, uint8_t& a, uint8_t& x) {
    assert(active());
    // Seven instruction bytes precede the pushes. The first data read is at cycle 12.
    if (phase <= push_x) {
        --s;
        phase = phase == push_y ? push_a : phase == push_a ? push_x : read_byte;
        return phase == read_byte ? 3 : 1;
    }
    if (phase == read_byte) {
        data = input;
        phase = write_byte;
        return 3;
    }
    if (phase == write_byte) {
        source = uint16_t(source + (opcode == 0xc3 ? -1 : opcode == 0xf3 ? alternate : 1));
        if (opcode != 0xd3)
            destination = uint16_t(destination + (opcode == 0xc3 ? -1 : opcode == 0xe3 ? alternate : 1));
        alternate = -alternate;
        phase = --remaining ? read_byte : pop_x;
        return 3;
    }
    ++s;
    if (phase == pop_x) {
        x = input;
        phase = pop_a;
    } else if (phase == pop_a) {
        a = input;
        phase = pop_y;
    } else {
        y = input;
        phase = idle;
        return 3;
    }
    return 1;
}
}
