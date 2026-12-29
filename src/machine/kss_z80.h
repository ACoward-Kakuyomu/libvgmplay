// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct kss_z80 kss_z80;
enum kss_action { KSS_IDLE, KSS_FETCH, KSS_READ, KSS_WRITE, KSS_IN, KSS_OUT, KSS_RETURN };
typedef struct kss_bus {
    enum kss_action action;
    uint16_t address;
    uint8_t value;
} kss_bus;

size_t kss_z80_size(void);
kss_z80* kss_z80_create(void);
void kss_z80_free(kss_z80*);
void kss_z80_reset(kss_z80*, uint8_t song);
void kss_z80_enter(kss_z80*, uint16_t entry);
kss_bus kss_z80_tick(kss_z80*);
void kss_z80_supply(kss_z80*, uint8_t value);
#ifdef __cplusplus
}
#endif
