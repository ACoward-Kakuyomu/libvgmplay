// SPDX-License-Identifier: MIT
#include "kss_z80.h"
#include <stdlib.h>
#define CHIPS_IMPL
#include <z80.h>

struct kss_z80 {
    z80_t cpu;
    uint64_t pins;
    uint16_t instruction_sp;
};
size_t kss_z80_size(void) { return sizeof(kss_z80); }
kss_z80* kss_z80_create(void) { return malloc(sizeof(kss_z80)); }
void kss_z80_free(kss_z80* z) { free(z); }

void kss_z80_reset(kss_z80* z, uint8_t song) {
    z80_t* c = &z->cpu;
    z80_init(c);
    c->af = (uint16_t)(song << 8);
    c->bc = c->de = c->hl = c->ix = c->iy = c->wz = 0;
    c->af2 = c->bc2 = c->de2 = c->hl2 = 0;
}
void kss_z80_enter(kss_z80* z, uint16_t entry) {
    z->instruction_sp = 0;
    z->cpu.sp = 0xf37e;
    z->pins = z80_prefetch(&z->cpu, entry);
}
void kss_z80_supply(kss_z80* z, uint8_t value) {
    Z80_SET_DATA(z->pins, value);
}

kss_bus kss_z80_tick(kss_z80* z) {
    z80_t* c = &z->cpu;
    const uint64_t p = z->pins = z80_tick(c, z->pins);
    kss_bus event = {KSS_IDLE, Z80_GET_ADDR(p), Z80_GET_DATA(p)};
    if (p & Z80_MREQ) {
        if (z80_opdone(c)) {
            // Overlapping fetch after RET, taken RET cc, or RETN/RETI.
            // Require the stack pop as well as the address and opcode.
            const uint8_t op = c->opcode;
            if (event.address == 0 && z->instruction_sp == 0xf37e && c->sp == 0xf380 &&
                (op == 0xc9 || (op & 0xc7) == 0xc0 || (op & 0xc7) == 0x45))
                event.action = KSS_RETURN;
            else
                event.action = KSS_FETCH;
            z->instruction_sp = c->sp;
        } else if (p & Z80_RD)
            event.action = KSS_READ;
        else if (p & Z80_WR)
            event.action = KSS_WRITE;
    } else if ((p & (Z80_IORQ | Z80_M1)) == Z80_IORQ) {
        if (p & Z80_RD)
            event.action = KSS_IN;
        else if (p & Z80_WR)
            event.action = KSS_OUT;
    }
    return event;
}
