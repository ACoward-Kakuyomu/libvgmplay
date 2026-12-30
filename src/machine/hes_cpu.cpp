// SPDX-License-Identifier: MIT
// Derived from CPU-HuC6280-cpp cpu.h and cpu.cpp, Copyright (c) 2022 Kunihiro Ando.
// Changed instruction timing, decimal subtraction, IRQ, mapping and block moves.
// The bus is resumed explicitly. No platform, logging or file dependencies.
#include "hes_cpu.hpp"
#include <cassert>
#include <utility>

namespace vgm::hes {
namespace {
constexpr uint8_t N=128, V=64, T=32, B=16, D=8, I=4, Z=2, C=1;
// High nibble = base cycles, low nibble = fetched bytes. Zero means unsupported.
// The five 07 entries start a separately timed transfer after the operands.
constexpr uint8_t timing[256] = {
    0x81, 0x72, 0x31, 0x42, 0x62, 0x42, 0x62, 0x72, 0x31, 0x22, 0x21, 0x00, 0x73, 0x53, 0x73, 0x63,
    0x22, 0x72, 0x72, 0x42, 0x62, 0x42, 0x62, 0x72, 0x21, 0x53, 0x21, 0x00, 0x73, 0x53, 0x73, 0x63,
    0x73, 0x72, 0x31, 0x42, 0x42, 0x42, 0x62, 0x72, 0x41, 0x22, 0x21, 0x00, 0x53, 0x53, 0x73, 0x63,
    0x22, 0x72, 0x72, 0x00, 0x42, 0x42, 0x62, 0x72, 0x21, 0x53, 0x21, 0x00, 0x53, 0x53, 0x73, 0x63,
    0x71, 0x72, 0x31, 0x42, 0x82, 0x42, 0x62, 0x72, 0x31, 0x22, 0x21, 0x00, 0x43, 0x53, 0x73, 0x63,
    0x22, 0x72, 0x72, 0x52, 0x31, 0x42, 0x62, 0x72, 0x21, 0x53, 0x31, 0x00, 0x00, 0x53, 0x73, 0x63,
    0x71, 0x72, 0x21, 0x00, 0x42, 0x42, 0x62, 0x72, 0x41, 0x22, 0x21, 0x00, 0x73, 0x53, 0x73, 0x63,
    0x22, 0x72, 0x72, 0x07, 0x42, 0x42, 0x62, 0x72, 0x21, 0x53, 0x41, 0x00, 0x73, 0x53, 0x73, 0x63,
    0x42, 0x72, 0x21, 0x73, 0x42, 0x42, 0x42, 0x72, 0x21, 0x22, 0x21, 0x00, 0x53, 0x53, 0x53, 0x63,
    0x22, 0x72, 0x72, 0x84, 0x42, 0x42, 0x42, 0x72, 0x21, 0x53, 0x21, 0x00, 0x53, 0x53, 0x53, 0x63,
    0x22, 0x72, 0x22, 0x73, 0x42, 0x42, 0x42, 0x72, 0x21, 0x22, 0x21, 0x00, 0x53, 0x53, 0x53, 0x63,
    0x22, 0x72, 0x72, 0x84, 0x42, 0x42, 0x42, 0x72, 0x21, 0x53, 0x21, 0x00, 0x53, 0x53, 0x53, 0x63,
    0x22, 0x72, 0x21, 0x07, 0x42, 0x42, 0x62, 0x72, 0x21, 0x22, 0x21, 0x00, 0x53, 0x53, 0x73, 0x63,
    0x22, 0x72, 0x72, 0x07, 0x31, 0x42, 0x62, 0x72, 0x21, 0x53, 0x31, 0x00, 0x00, 0x53, 0x73, 0x63,
    0x22, 0x72, 0x00, 0x07, 0x42, 0x42, 0x62, 0x72, 0x21, 0x22, 0x21, 0x00, 0x53, 0x53, 0x73, 0x63,
    0x22, 0x72, 0x72, 0x07, 0x21, 0x42, 0x62, 0x72, 0x21, 0x53, 0x41, 0x00, 0x00, 0x53, 0x73, 0x63,
};
uint16_t word(const uint8_t* bytes) { return uint16_t(bytes[0] | (bytes[1] << 8)); }
}

void Cpu::flag(uint8_t mask, bool on) {
    p = uint8_t(on ? p | mask : p & ~mask);
}

void Cpu::nz(uint8_t value) {
    flag(N, value & N);
    flag(Z, !value);
}

uint8_t Cpu::add(uint8_t lhs, uint8_t rhs, bool subtract) {
    const int carry = p & C;
    const int operand_value = subtract ? rhs ^ 255 : rhs;
    int result = lhs + operand_value + carry;
    if (!(p & D)) {
        flag(V, (~(lhs ^ operand_value) & (lhs ^ result) & N) != 0);
    } else {
        ++cycles;
        if (!subtract) {
            if ((lhs & 15) + (rhs & 15) + carry > 9)
                result += 6;
            if ((result & 0x1f0) > 0x90)
                result += 0x60;
        } else if (lhs <= 0x99 && rhs <= 0x99 && (lhs & 15) <= 9 && (rhs & 15) <= 9) {
            int ones = (lhs & 15) - (rhs & 15) - (1 - carry);
            int tens = (lhs >> 4) - (rhs >> 4) - (ones < 0);
            result = (ones < 0 ? ones + 10 : ones) + 16*(tens < 0 ? tens + 10 : tens) +
                     (tens >= 0 ? 256 : 0);
        } else {
            // Preserve upstream adjustment for invalid decimal digits.
            if ((result & 15) > 9)
                result -= 6;
            if ((result & 0xf0) > 0x90)
                result -= 0x60;
        }
    }
    flag(C, result > 255);
    nz(uint8_t(result));
    return uint8_t(result);
}

Access Cpu::access() const {
    switch (phase) {
    case fetch: case operand: return {pc};
    case push: return {uint16_t(0x2100 | s), true, data};
    case pull: return {uint16_t(0x2100 | uint8_t(s+1))};
    case transferring: return transfer.access(s,y,a,x);
    default: return {addr, phase == write || phase == vdc, data};
    }
}

void Cpu::interrupt(uint16_t vector) {
    assert(boundary());
    phase = push;
    op = 0;
    target = vector;
    cycles = 8;
    elapsed = index = 0;
    data = uint8_t(pc >> 8);
}

unsigned Cpu::finish() {
    assert(cycles > elapsed);
    phase = fetch;
    return cycles - elapsed;
}

unsigned Cpu::complete(uint8_t input) {
    switch (phase) {
    case fetch:
        op = input;
        ++pc;
        size = timing[op] & 15;
        cycles = timing[op] >> 4;
        index = elapsed = 0;
        if (!size) {
            phase = invalid;
            return 0;
        }
        if (size == 1)
            return execute();
        phase = operand;
        break;
    case operand:
        args[index++] = input;
        ++pc;
        if (index+1 == size)
            return execute();
        break;
    case indirect_low:
        low = input;
        addr = op == 0x6c || op == 0x7c ? uint16_t(addr + 1) : uint16_t(0x2000 | uint8_t(addr + 1));
        phase = indirect_high;
        break;
    case indirect_high:
        addr = uint16_t(low | (input << 8));
        if (op == 0x6c || op == 0x7c) {
            pc = addr;
            return finish();
        }
        if ((op & 31) == 0x11)
            addr = uint16_t(addr + y);
        return memory();
    case read: return apply(input);
    case read_x:
        use_x = false;
        data = op < 0x20 ? uint8_t(input | data) : op < 0x40 ? uint8_t(input & data) :
               op < 0x60 ? uint8_t(input ^ data) : add(input,data,false);
        nz(data);
        phase = write;
        break;
    case write: case vdc: return finish();
    case push:
        --s;
        if (op != 0 && op != 0x20 && op != 0x44)
            return finish();
        if (++index == 1)
            data = uint8_t(pc);
        else if (op) {
            pc = target;
            return finish();
        } else if (index == 2) {
            data = uint8_t(target == 0xfff6 ? p | B : p & ~B);
            p = uint8_t((p & ~(D|T)) | I);
        } else {
            addr = target;
            phase = vector_low;
        }
        break;
    case vector_low:
        low = input;
        ++addr;
        phase = vector_high;
        break;
    case vector_high:
        pc = uint16_t(low | (input << 8));
        return finish();
    case pull:
        ++s;
        if (op == 0x40 || op == 0x60) {
            if (index == 0)
                p = input;
            else if (index == 1)
                low = input;
            else {
                pc = uint16_t((low | (input << 8)) + (op == 0x60));
                return finish();
            }
            ++index;
            break;
        }
        if (op == 0x28)
            p = input;
        else {
            (op == 0x68 ? a : op == 0x7a ? y : x) = input;
            nz(input);
        }
        return finish();
    case transferring: {
        auto delay = transfer.complete(input,s,y,a,x);
        if (!transfer.active())
            phase = fetch;
        return delay;
    }
    case invalid: return 0;
    }
    ++elapsed;
    return 1;
}

unsigned Cpu::execute() {
    const auto saved = p;
    use_x = (p & T) && op < 0x80 && ((op & 3) == 1 || (op & 31) == 0x12);
    if (use_x)
        cycles += 3;
    flag(T,false);
    if (size == 7) {
        transfer = Transfer(op,word(args),word(args+2),word(args+4));
        phase = transferring;
        return 1;
    }
    if ((op & 31) == 16 || op == 0x80) {
        constexpr uint8_t flags[]{N,V,C,Z};
        if (op == 0x80 || bool(p & flags[op >> 6]) == bool(op & 32)) {
            pc = uint16_t(pc + int8_t(args[0]));
            if (op != 0x80)
                cycles += 2;
        }
        return finish();
    }
    index = 0;
    switch (op) {
    case 0x00: case 0x20: case 0x44:
        if (!op) {
            ++pc;
            target = 0xfff6;
            p = saved | B;
        } else {
            target = op == 0x20 ? word(args) : uint16_t(pc + int8_t(args[0]));
            --pc;
        }
        data = uint8_t(pc >> 8);
        phase = push;
        break;
    case 0x08: case 0x48: case 0x5a: case 0xda:
        data = op == 8 ? saved : op == 0x48 ? a : op == 0x5a ? y : x;
        phase = push;
        break;
    case 0x28: case 0x40: case 0x60: case 0x68: case 0x7a: case 0xfa:
        index = op == 0x60;
        phase = pull;
        break;
    case 0x4c: pc = word(args); return finish();
    case 0x6c: case 0x7c:
        addr = uint16_t(word(args) + (op == 0x7c ? x : 0));
        phase = indirect_low;
        break;
    case 0x03: case 0x13: case 0x23:
        addr = op == 3 ? 0 : op == 0x13 ? 2 : 3;
        data = args[0];
        phase = vdc;
        break;
    case 0x43: a = pages.tma(args[0]); return finish();
    case 0x53: pages.tam(args[0],a); return finish();
    case 0x54: divisor = 12; return finish();
    case 0xd4: divisor = 3; return finish();
    case 0xf4: flag(T,true); return finish();
    case 0x18: case 0x38: flag(C,op == 0x38); return finish();
    case 0x58: case 0x78: flag(I,op == 0x78); return finish();
    case 0xd8: case 0xf8: flag(D,op == 0xf8); return finish();
    case 0xb8: flag(V,false); return finish();
    case 0x02: std::swap(x,y); return finish();
    case 0x22: std::swap(a,x); return finish();
    case 0x42: std::swap(a,y); return finish();
    case 0x62: a = 0; return finish();
    case 0x82: x = 0; return finish();
    case 0xc2: y = 0; return finish();
    case 0x8a: nz(a=x); return finish();
    case 0x98: nz(a=y); return finish();
    case 0xaa: nz(x=a); return finish();
    case 0xa8: nz(y=a); return finish();
    case 0xba: nz(x=s); return finish();
    case 0x9a: s=x; return finish();
    case 0x1a: nz(++a); return finish();
    case 0x3a: nz(--a); return finish();
    case 0x88: nz(--y); return finish();
    case 0xc8: nz(++y); return finish();
    case 0xca: nz(--x); return finish();
    case 0xe8: nz(++x); return finish();
    case 0xea: return finish();
    case 0x0a: case 0x2a: case 0x4a: case 0x6a: return apply(a);
    case 0xa0: case 0xa2: case 0xc0: case 0xe0: return apply(args[0]);
    case 0x83: case 0xa3: case 0x93: case 0xb3:
        addr = size == 3 ? uint16_t(0x2000 | uint8_t(args[1] + (op == 0xa3 ? x : 0)))
                         : uint16_t(word(args+1) + (op == 0xb3 ? x : 0));
        return memory();
    default:
        if ((op & 31) == 9)
            return apply(args[0]);
        if ((op & 31) == 1 || (op & 31) == 17 || (op & 31) == 18) {
            addr = uint16_t(0x2000 | uint8_t(args[0] + ((op & 31) == 1 ? x : 0)));
            phase = indirect_low;
        } else {
            if ((op & 7) == 7)
                addr = uint16_t(0x2000 | args[0]);
            else if (size == 2) {
                const int offset = op == 0x96 || op == 0xb6 ? y : (op & 16) && op != 0x14 ? x : 0;
                addr = uint16_t(0x2000 | uint8_t(args[0] + offset));
            } else {
                const bool indexed_x = (op & 16) && op != 0x1c && op != 0x9c;
                const int offset = (op & 31) == 25 || op == 0xbe ? y : indexed_x ? x : 0;
                addr = uint16_t(word(args) + offset);
            }
            return memory();
        }
    }
    ++elapsed;
    return 1;
}

unsigned Cpu::memory() {
    phase = read;
    if ((op & 0xe3) == 0x81 || op == 0x92) {
        phase = write;
        data = a;
    }
    switch (op) {
    case 0x84: case 0x94: case 0x8c: phase = write; data = y; break;
    case 0x86: case 0x96: case 0x8e: phase = write; data = x; break;
    case 0x64: case 0x74: case 0x9c: case 0x9e: phase = write; data = 0; break;
    default: break;
    }
    ++elapsed;
    return 1;
}

unsigned Cpu::apply(uint8_t value) {
    if (use_x) {
        data = value;
        addr = uint16_t(0x2000 | x);
        phase = read_x;
        ++elapsed;
        return 1;
    }
    if ((op & 15) == 15) {
        if (bool(value & (1 << ((op >> 4) & 7))) == bool(op & 128)) {
            pc = uint16_t(pc + int8_t(args[1]));
            cycles += 2;
        }
        return finish();
    }
    if ((op & 15) == 7) {
        const int bit = 1 << ((op >> 4) & 7);
        data = uint8_t(op & 128 ? value | bit : value & ~bit);
    } else if (((op & 3) == 1 && op != 0x89) || (op & 31) == 18) {
        switch (op >> 5) {
        case 0: nz(a |= value); break;
        case 1: nz(a &= value); break;
        case 2: nz(a ^= value); break;
        case 3: a = add(a,value,false); break;
        case 5: nz(a=value); break;
        case 6: flag(C,a>=value); nz(uint8_t(a-value)); break;
        case 7: a = add(a,value,true); break;
        default: assert(false);
        }
        return finish();
    } else switch (op) {
    case 0xa0: case 0xa4: case 0xac: case 0xb4: case 0xbc: nz(y=value); return finish();
    case 0xa2: case 0xa6: case 0xae: case 0xb6: case 0xbe: nz(x=value); return finish();
    case 0xc0: case 0xc4: case 0xcc: flag(C,y>=value); nz(uint8_t(y-value)); return finish();
    case 0xe0: case 0xe4: case 0xec: flag(C,x>=value); nz(uint8_t(x-value)); return finish();
    case 0x04: case 0x0c: case 0x14: case 0x1c:
        data = uint8_t(op & 16 ? value & ~a : value | a);
        flag(Z,!data);
        flag(N,value & N);
        flag(V,value & V);
        break;
    case 0x24: case 0x34: case 0x2c: case 0x3c: case 0x89:
    case 0x83: case 0xa3: case 0x93: case 0xb3:
        flag(Z,!(value & ((op & 15) == 3 ? args[0] : a)));
        flag(N,value & N);
        flag(V,value & V);
        return finish();
    case 0xc6: case 0xd6: case 0xce: case 0xde: nz(data=uint8_t(value-1)); break;
    case 0xe6: case 0xf6: case 0xee: case 0xfe: nz(data=uint8_t(value+1)); break;
    default: {
        const int carry = (op & 32) ? (p & C) : 0;
        if (op & 64) {
            flag(C,value & 1);
            data = uint8_t((value >> 1) | (carry << 7));
        } else {
            flag(C,value & 128);
            data = uint8_t((value << 1) | carry);
        }
        nz(data);
        if (size == 1) {
            a = data;
            return finish();
        }
    }
    }
    phase = write;
    ++elapsed;
    return 1;
}
}
