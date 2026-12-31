// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2003-2017 smf
// Adapted from MAME f34f02505e32c1993c6a782b6814232cbfc74e36 psx.cpp.
// Standalone integer subset, delayed writes, local bus and cycle accounting.
// Terms: third_party/mame/docs/legal/BSD-3-Clause
#include "machine.hpp"
#include <algorithm>
#include <sstream>
#include "../../../third_party/mame/src/devices/cpu/psx/psxdefs.h"

namespace vgm::psx {
static constexpr unsigned jump_registers[] = {31, 29, 30, 16, 17, 18, 19, 20, 21, 22, 23, 28};

void Cpu::trap(unsigned code) {
    startup = {};
    if (interrupted)
        throw Diagnostic{ErrorCode::unsupported, "nested PSF exception in IRQ hook", {}, {}};
    cause = (cause & 0x700) | (code << 2) | (slot ? 0x80000000u : 0);
    epc = pc - (slot ? 4 : 0);
    sr = (sr & ~63u) | ((sr << 2) & 63);
    pc = (sr & 0x400000) ? 0xbfc00180 : 0x80000080;
    next = pc + 4;
    slot = false;
    kernel_entry = pc == 0x80000080;
}
static bool ram_word(uint32_t a) {
    return !(a & 3) && (a < 0x800000 || a - 0x80000000u < 0x800000 || a - 0xa0000000u < 0x800000);
}

bool Cpu::idle_pair(const Bus& bus) const {
    if (slot || pending || wait || next != pc + 4 || kernel_entry || interrupted ||
        callback != Callback::idle || startup.expected || compare_ins || (cause & 0x700) ||
        (bus.stat & bus.mask) || bus.dma_active())
        return false;
    // Exclude BIOS vectors (including a vector in the delay slot) and RAM wrap.
    const auto offset = pc & 0x1fffff;
    if (!ram_word(pc) || offset < 0x100 || offset > 0x1ffff8)
        return false;
    const auto* words = bus.ram.data() + offset;
    const auto ins = Bus::word_at(words);
    const bool self = ins == 0x1000ffff ||
                      (INS_OP(ins) == OP_J && (((pc + 4) & 0xf0000000) | (INS_TARGET(ins) << 2)) == pc);
    return self && Bus::word_at(words + 4) == 0;
}

// An IRQ handler dispatches controller data through an empty table entry.
// Inspect only ordinary RAM. A real routine at address zero must still run.
static bool empty_dispatch(const Cpu& cpu, const Bus& bus) {
    const auto pos = cpu.pc & 0x1fffff;
    if (!cpu.interrupted || cpu.slot || cpu.next != cpu.pc + 4 || cpu.r[3] != 75 * 4 || cpu.r[6] != 24 ||
        !ram_word(cpu.pc) || pos < 20 || pos > 0x200000 - 8)
        return false;
    const auto* call = bus.ram.data() + pos;
    // sll v1,2 / lui v0 / addu v0,v1 / lw v0 / sll a3,16 / jalr v0 / or a3,t3,a3
    const auto high = Bus::word_at(call - 16), load = Bus::word_at(call - 8);
    if (Bus::word_at(call - 20) != 0x00031880 || (high >> 16) != 0x3c02 ||
        Bus::word_at(call - 12) != 0x00431021 || (load >> 16) != 0x8c42 ||
        Bus::word_at(call - 4) != 0x00073c00 || Bus::word_at(call + 4) != 0x01673825)
        return false;
    const auto entry = (high << 16) + cpu.r[3] + uint32_t(int16_t(load));
    return ram_word(entry) && !Bus::word_at(bus.ram.data() + (entry & 0x1fffff)) &&
           std::all_of(bus.ram.begin(), bus.ram.begin() + 0xa0, [](uint8_t x) { return x == 0; });
}

static bool empty_vector(const Bus& bus) {
    return std::all_of(bus.ram.begin() + 0x80, bus.ram.begin() + 0xa0, [](uint8_t x) { return x == 0; });
}

// A driver passes the two master volume values as output pointers to its getter.
// Check the call and both sides of the getter relative to the return address.
// All speculative reads must stay in ordinary RAM, never MMIO.
static bool volume_readback(const Cpu& cpu, Bus& bus) {
    const auto& r = cpu.r;
    const auto ra = r[31];
    if ((ra & 3) || ra < 0x80000010 || ra >= 0x80200000 || r[3] != 127 || r[4] != 127 ||
        r[5] != 127 || r[6] != 127 || !empty_vector(bus))
        return false;
    const auto left = bus.read(ra - 16, 4), right = bus.read(ra - 12, 4), call = bus.read(ra - 8, 4);
    // lh a0,n(gp); lh a1,n+2(gp); jal getter; nop
    if ((left >> 16) != 0x8784 || (right >> 16) != 0x8785 || INS_OP(call) != OP_JAL || bus.read(ra - 4, 4))
        return false;
    const auto args = r[28] + uint32_t(int16_t(left));
    if (args - 0x80000000u > 0x1ffffc || (args & 1) || r[28] + uint32_t(int16_t(right)) != args + 2 ||
        bus.read(args, 2) != 127 || bus.read(args + 2, 2) != 127)
        return false;
    const auto entry = 0x80000000u | ((call & 0x03ffffffu) << 2);
    const bool first = cpu.volume_stores == Cpu::VolumeStores::unused;
    if (entry > 0x801fff90 || cpu.pc != entry + (first ? 0x48u : 0x68u) ||
        (!first && cpu.volume_caller != ra))
        return false;
    // Resolve the getter's LUI/LW pair and verify that the LHU offsets select MVOL L/R.
    const auto hi = bus.read(entry, 4), lo = bus.read(entry + 4, 4);
    const auto pointer = (hi << 16) + uint32_t(int16_t(lo));
    return (hi >> 16) == 0x3c02 && (lo >> 16) == 0x8c42 && !(pointer & 3) &&
           pointer - 0x80000000u < 0x200000 && bus.read(pointer, 4) == 0x1f801c00 &&
           bus.read(entry + 12, 4) == 0x94430180 && bus.read(entry + 16, 4) == 0x94460182 &&
           bus.read(entry + 0x48, 4) == 0xa4830000 && bus.read(entry + 0x68, 4) == 0xa4a60000 &&
           bus.read(entry + 0x6c, 4) == 0x03e00008;
}

// The startup stub patches 27 words, then jumps into the patched code.
// Recognize only the cached RAM sequence, before changing any operand.
static bool startup_loop(const Cpu& c, const Bus& bus) {
    const auto src = c.r[4], dst = c.r[5];
    auto block = [](uint32_t p, uint32_t size) {
        return !(p & 3) && p >= 0x80000000 && p <= 0x80200000 - size;
    };
    if (!block(c.pc, 40) || !block(src, 108) || !block(dst, 108) || c.r[3] != dst + 108 ||
        (dst < c.pc + 40 && dst + 108 > c.pc) || (dst < src + 108 && dst + 108 > src))
        return false;
    const auto* code = bus.ram.data() + (c.pc & 0x1fffff);
    // LW s0,(a0); LW s1,(a1); XOR; SW; advance both; SLTU; BNE; J destination.
    return Bus::word_at(code + 4) == 0x8cb10000 && Bus::word_at(code + 8) == 0x02118026 &&
           Bus::word_at(code + 12) == 0xacb00000 && Bus::word_at(code + 16) == 0x20840004 &&
           Bus::word_at(code + 20) == 0x20a50004 && Bus::word_at(code + 24) == 0x00a3102b &&
           Bus::word_at(code + 28) == 0x1440fff8 && Bus::word_at(code + 32) == (0x08000000 | ((dst & 0x1fffff) >> 2)) &&
           !Bus::word_at(code + 36);
}

bool Cpu::issue(Bus& bus, Mode mode, Status& warning) {
    auto warn = [&](const std::string& message) {
        if (warning)
            warning->message += "; " + message;
        else
            warning = Diagnostic{ErrorCode::unsupported, message, {}, {}};
    };
    if (wait) {
        --wait;
        return false;
    }
    // Only the immediately following issue can use this load, never an IRQ return.
    const auto expected = compare_ins;
    compare_ins = 0;
    constexpr uint32_t timer_return = 0xfffffff0;
    if (callback != Callback::idle && pc == timer_return) {
        if (callback != Callback::returning || slot)
            throw Diagnostic{ErrorCode::unsupported, "invalid PSF timer callback return", {}, {}};
        pending = 0;
        callback = Callback::idle;
        r = interrupted->registers;
        hi = interrupted->hi;
        lo = interrupted->lo;
        epc = interrupted->epc;
        interrupted.reset();
        if (timer_manual_ack) {
            // Continue through the normal exception hook with IRQ6 still pending.
            pc = 0x80000080;
            kernel_entry = true;
        } else {
            bus.stat &= ~0x40u;
            sr = irq_status;
            pc = epc;
        }
        next = pc + 4;
        return false;
    }
    cause = (cause & ~1024u) | ((bus.stat & bus.mask) ? 1024u : 0u);
    auto commit = [&] {
        if (pending)
            r[pending] = value;
        pending = 0;
    };
    if ((sr & 1) && (sr & cause & 0x700)) {
        commit();
        // Snapshot the request before peripherals advance to vector entry.
        irq_status = sr;
        const auto sources = bus.stat & bus.mask;
        requires_auto_ack = vblank_auto_ack && (sources & 1) && (sr & 0x400);
        const bool dma4 = (bus.dicr & 0xff008000u) == 0x90000000u;
        const bool external = (sr & cause & 0x300) == 0;
        // After timer acknowledgement, re-evaluate DMA4 and any guest-acknowledged VBlank.
        const bool timer_dma = dma4 && (sources == 0x48 || (sources == 0x49 && !requires_auto_ack));
        const bool timer_vblank = sources == 0x41 && !requires_auto_ack && timer_handler;
        const bool isolated_timer = sources == 0x40 && (timer_enabled || (timer_handler && !timer_manual_ack));
        const bool timer_first = timer_enabled && interrupt_hook && !timer_manual_ack && (timer_dma || timer_vblank);
        timer_requested = external && (isolated_timer || timer_first);
        // With both acknowledgements delegated to the guest, leave both requests pending for one hook.
        const bool guest_pair = sources == 0x41 && timer_manual_ack && !timer_handler && !timer_enabled &&
                                !vblank_auto_ack;
        hook_irq_supported = external && (sources == 1 || sources == 0x40 || guest_pair ||
                                          ((sources == 8 || sources == 9) && dma4));
        trap(0);
        return false;
    }
    if (pc & 3) {
        commit();
        bad = pc;
        trap(4);
        return false;
    }
    auto restore_status = [&] { sr = (sr & ~15u) | ((sr >> 2) & 15); };
    if (kernel_entry) {
        // Eight NOPs would fall through to the BIOS dispatcher with a stale t1.
        if (pc == 0x80000080 && empty_vector(bus)) {
            if ((cause & 0x7c) == 0) {
                if (timer_requested) {
                    timer_requested = false;
                    if (!timer_enabled) {
                        // DisableEvent suppresses notification, not the isolated timer acknowledgement.
                        bus.stat &= ~0x40u;
                        sr = irq_status;
                        pc = epc;
                        next = pc + 4;
                        kernel_entry = false;
                        return false;
                    }
                    interrupted = Interrupted{r, hi, lo, irq_status, epc, (cause >> 31) != 0};
                    callback = Callback::running;
                    pc = timer_handler;
                    next = pc + 4;
                    r[31] = timer_return;
                    kernel_entry = false;
                    return false;
                }
                if (requires_auto_ack)
                    throw Diagnostic{ErrorCode::unsupported, "unsupported PSF VBlank auto-acknowledgement", {}, {}};
                if (!interrupt_hook || !hook_irq_supported)
                    throw Diagnostic{ErrorCode::unsupported,
                                     std::string(interrupt_hook ? "unsupported PSF IRQ source" : "PSF IRQ without hook") +
                                         " at cycle " + std::to_string(bus.cycles),
                                     {},
                                     {}};
                // The guest can change its setjmp buffer after registration.
                auto addr = *interrupt_hook;
                const auto target = bus.read(addr, 4);
                if (!ram_word(target))
                    throw Diagnostic{ErrorCode::invalid_input, "invalid PSF IRQ hook target", {}, {}};
                interrupted = Interrupted{r, hi, lo, irq_status, epc, (cause >> 31) != 0};
                interrupted->registers[26] = 0; // k0 is not preserved by the BIOS.
                for (auto reg : jump_registers) {
                    r[reg] = addr == *interrupt_hook ? target : bus.read(addr, 4);
                    addr += 4;
                }
                r[2] = 1;
                pc = target;
                next = pc + 4;
                kernel_entry = false;
                wait = 11; // Twelve context words including this issue cycle.
                return false;
            }
            const auto code = (cause >> 2) & 31;
            if (code != 8) {
                std::ostringstream message;
                message << "PSF ";
                switch (code) {
                case 4:
                case 5:
                    message << (code == 4 ? "AdEL" : "AdES") << " BadVAddr=0x" << std::hex << bad;
                    break;
                case 9:
                    message << "BREAK";
                    break;
                case 12:
                    message << "arithmetic overflow";
                    break;
                default:
                    message << "exception " << code;
                }
                message << " EPC=0x" << std::hex << epc << " Cause=0x" << cause
                        << " with empty vector at cycle " << std::dec << bus.cycles;
                throw Diagnostic{ErrorCode::unsupported, message.str(), {}, {}};
            }
            if ((cause & 0x80000000u) || (r[4] != 1 && r[4] != 2))
                throw Diagnostic{ErrorCode::unsupported,
                                 "unsupported PSF SYSCALL " + std::to_string(r[4]) + " with empty vector at cycle " +
                                     std::to_string(bus.cycles),
                                 {},
                                 {}};
            if (!ram_word(epc + 4))
                throw Diagnostic{ErrorCode::invalid_input, "invalid PSF SYSCALL return", {}, {}};
            // IE was pushed to bit 2 on entry. Bit 10 masks the external interrupt line.
            constexpr uint32_t interrupt_bits = 0x404;
            if (r[4] == 1) {
                r[2] = (sr & interrupt_bits) == interrupt_bits;
                sr &= ~interrupt_bits;
            } else {
                sr |= interrupt_bits;
            }
            restore_status();
            pc = epc + 4;
            next = pc + 4;
            kernel_entry = false;
            return false;
        }
        kernel_entry = false;
    }
    auto physical = pc & 0x1fffffff;
    if (startup.expected && pc != startup.expected)
        startup = {};
    const bool bios = pc < 0xc0000000 && (pc < 0x20000000 || pc >= 0x80000000) &&
                      (physical == 0xa0 || physical == 0xb0 || physical == 0xc0);
    if (startup.expected == 0xa0 && bios && r[9] == 0x9f && r[4] == startup.source + 108 &&
        r[5] == startup.destination + 108 && r[31] == startup.destination + 8 && !r[2] &&
        !pending && !slot && !interrupted && next == 0xa4) {
        startup = {};
        bus.applied |= Bus::startup_return;
        pc = r[31];
        next = pc + 4;
        return true;
    }
    if (bios && physical == 0xb0 && r[9] == 0x17 && interrupted) {
        if (callback != Callback::idle)
            throw Diagnostic{ErrorCode::unsupported, "PSF ReturnFromException inside timer callback", {}, {}};
        if (slot)
            throw Diagnostic{ErrorCode::invalid_input, "PSF ReturnFromException in delay slot", {}, {}};
        commit();
        const auto k0 = r[26];
        r = interrupted->registers;
        r[26] = k0;
        hi = interrupted->hi;
        lo = interrupted->lo;
        sr = interrupted->status;
        // For a delay-slot interrupt the saved EPC already points at the branch.
        pc = interrupted->epc;
        next = pc + 4;
        interrupted.reset();
        return true;
    }
    const bool spu_event = physical == 0xb0 && r[4] == 0xf0000009 && r[5] == 0x20;
    const bool open_timer = physical == 0xb0 && r[9] == 8 && r[4] == 0xf2000002 && r[5] == 2 && r[6] == 0x1000;
    const bool open_event = open_timer || (spu_event && r[9] == 8 && r[6] == 0x2000 && r[7] == 0);
    const bool deliver_event = spu_event && r[9] == 7;
    const bool test_event = physical == 0xb0 && r[9] == 0x0b;
    const bool wait_event = physical == 0xb0 && r[9] == 0x0a;
    const bool enable_event = physical == 0xb0 && r[9] == 0x0c;
    const bool disable_timer = physical == 0xb0 && r[9] == 0x0d && timer_handler &&
                               r[4] == 0xf1000000u + timer_slot;
    const bool hook = physical == 0xb0 && r[9] == 0x19;
    const bool change_pad_ack = physical == 0xb0 && r[9] == 0x5b && r[4] <= 1;
    const bool change_counter_ack = physical == 0xc0 && r[9] == 0x0a &&
                                    ((r[4] == 2 && r[5] == 0) || (r[4] == 3 && r[5] <= 1));
    const bool remove_cd = physical == 0xa0 && r[9] == 0x72;
    const bool save_context = physical == 0xa0 && r[9] == 0x13;
    const bool append = physical == 0xa0 && r[9] == 0x15;
    const bool open_file = physical == 0xb0 && r[9] == 0x32 && r[5] == 1;
    if (bios && mode == Mode::compatibility && (append || open_file) && !slot && !pending &&
        ram_word(r[31]) && ram_word(r[4] & ~3u)) {
        // A single physical RAM span, including the terminator. Never resolve a host path.
        const auto tail = std::span(bus.ram).subspan(r[4] & 0x1fffff);
        const auto text = tail.first(std::min<size_t>(256, tail.size()));
        const auto end = std::ranges::find(text, 0);
        if (end != text.end()) {
            if (append && ram_word(r[5] & ~3u) && !bus.ram[r[5] & 0x1fffff]) {
                r[2] = r[4];
                bus.applied |= Bus::empty_append;
            } else if (open_file && end - text.begin() > 4 && text[0] == 's' && text[1] == 'i' &&
                       text[2] == 'm' && text[3] == ':') {
                r[2] = UINT32_MAX;
                bus.applied |= Bus::sim_open;
            } else {
                throw Diagnostic{ErrorCode::unsupported, "unsupported PSF BIOS string or device", {}, {}};
            }
            ++bus.io;
            pc = r[31];
            next = pc + 4;
            return true;
        }
    }
    if (bios && (open_event || enable_event || disable_timer || deliver_event || wait_event || test_event || hook ||
                 change_pad_ack || change_counter_ack || remove_cd || save_context ||
                 (physical == 0xa0 && r[9] == 0x39))) {
        // Read operands before the delayed load commits, as for a guest instruction.
        const auto ra = r[31], start = r[4], size = r[5];
        if (slot || !ram_word(ra))
            throw Diagnostic{ErrorCode::invalid_input, "invalid PSF BIOS return", {}, {}};
        if ((hook || save_context) && (!ram_word(start) || (start & 0x1fffff) > 0x200000 - 48))
            throw Diagnostic{ErrorCode::invalid_input, hook ? "invalid PSF HookEntryInt buffer"
                                                            : "invalid PSF setjmp buffer", {}, {}};
        constexpr uint32_t event_base = 0xf1000000;
        if (open_event) {
            // Slots are allocated in order and start disabled.
            if (open_timer) {
                if (!r[7] || !ram_word(r[7]))
                    throw Diagnostic{ErrorCode::invalid_input, "invalid PSF timer callback", {}, {}};
                if (timer_handler)
                    throw Diagnostic{ErrorCode::unsupported, "duplicate PSF timer callback", {}, {}};
                if (event_count < 16) {
                    timer_slot = event_count;
                    timer_handler = r[7];
                }
            }
            commit();
            r[2] = event_count < 16 ? event_base + event_count++ : UINT32_MAX;
        } else if (enable_event || disable_timer) {
            const auto index = start - event_base;
            commit();
            if (index == timer_slot && timer_handler)
                timer_enabled = enable_event;
            else if (index < event_count)
                enabled_spu_events |= 1u << index;
            r[2] = 1; // EnableEvent also succeeds for an unused or invalid handle.
        } else if (deliver_event) {
            // Only SPU polling slots participate in this notification.
            commit();
            ready_spu_events |= enabled_spu_events;
        } else if (wait_event || test_event) {
            const auto index = start - event_base;
            if (index == timer_slot && timer_handler)
                throw Diagnostic{ErrorCode::unsupported, "polling PSF timer callback", {}, {}};
            if (index >= event_count)
                throw Diagnostic{ErrorCode::unsupported,
                                 test_event ? "unissued PSF TestEvent handle" : "unissued PSF WaitEvent handle",
                                 {},
                                 {}};
            const auto bit = 1u << index;
            if (wait_event && (enabled_spu_events & bit) && !(ready_spu_events & bit))
                throw Diagnostic{ErrorCode::unsupported, "blocking PSF WaitEvent is unsupported", {}, {}};
            commit();
            r[2] = (ready_spu_events & bit) != 0;
            ready_spu_events &= ~bit;
        } else if (change_counter_ack) {
            commit();
            r[2] = start == 3 && vblank_auto_ack;
            if (start == 3)
                vblank_auto_ack = size != 0;
            else
                timer_manual_ack = true;
        } else if (change_pad_ack || remove_cd) {
            // No PAD/card handler is running and CD is uninitialized. Preserve IRQs and v0.
            commit();
        } else if (hook) {
            // The guest can edit the saved registers independently of registration.
            commit();
            interrupt_hook = start;
        } else if (r[9] == 0x39) {
            // InitHeap registers an interval only. Live code can occupy this area.
            if (!ram_word(start) || !size || uint64_t(start & 0x7fffff) + size > 0x800000)
                throw Diagnostic{ErrorCode::invalid_input, "invalid PSF InitHeap range", {}, {}};
            commit();
            heap = {start, size, (start & 0x1fffff) + size > 0x200000};
        } else {
            // setjmp: save the validated context in guest RAM.
            uint32_t addr = start;
            for (auto reg : jump_registers) {
                bus.write(addr, 4, r[reg]);
                addr += 4;
            }
            commit();
            r[2] = 0;
            wait = 12;
        }
        pc = ra;
        next = ra + 4;
        return true;
    }
    if (bios)
        throw Diagnostic{ErrorCode::unsupported,
                         "PSF BIOS vector " + std::to_string(physical) + " function " + std::to_string(r[9]) +
                             " cycle " + std::to_string(bus.cycles),
                         {},
                         {}};
    if (physical >= 0x800000 || pc >= 0xc0000000)
        throw Diagnostic{
            ErrorCode::unsupported, "unsupported PSF instruction fetch " + std::to_string(pc), {}, {}};
    // Fetch from live RAM, including guest patches. Keep the bus diagnostic
    // for unmapped segments whose low address bits alias physical RAM.
    const auto ins = ram_word(pc) ? Bus::word_at(bus.ram.data() + (physical & 0x1fffff)) : bus.read(pc, 4);
    const auto op = INS_OP(ins), fn = INS_FUNCT(ins);
    if (op == OP_SPECIAL && ((fn >= 16 && fn <= 19) || (fn >= 24 && fn <= 27)) && bus.cycles < ready)
        return false;
    if (ins == 0x8c900000 && mode == Mode::compatibility && !startup.expected && !slot && !pending &&
        !interrupted && next == pc + 4 && !(bus.applied & Bus::startup_load) && startup_loop(*this, bus))
        startup = {pc, r[4], r[5], pc, 0};
    if (startup.expected) {
        const auto dst = startup.destination;
        startup.expected = pc + 4;
        if (startup.bytes == 108) {
            // JAL stub; NOP; ...; ADDIU t2,zero,A0; JR t2; ADDIU t1,zero,9F.
            if (pc == startup.loop + 36)
                startup.expected = dst; // Final J delay slot.
            else if (pc == dst) {
                const auto* code = bus.ram.data() + (dst & 0x1fffff);
                if (ins != (0x0c000000 | (((dst + 96) & 0x1fffff) >> 2)) || Bus::word_at(code + 4) ||
                    INS_OP(Bus::word_at(code + 8)) != OP_JAL || Bus::word_at(code + 12) ||
                    Bus::word_at(code + 96) != 0x240a00a0 || Bus::word_at(code + 100) != 0x01400008 ||
                    Bus::word_at(code + 104) != 0x2409009f)
                    startup = {};
            } else if (pc == dst + 4)
                startup.expected = dst + 96;
            else if (pc == dst + 104)
                startup.expected = 0xa0;
        } else if (pc == startup.loop + 8) {
            if (ins == 0x02118026 && pending == 17 && r[4] == startup.source + startup.bytes &&
                r[5] == dst + startup.bytes && !slot) {
                commit();
                bus.applied |= Bus::startup_load;
            } else
                startup = {};
        }
    }
    const auto rs = INS_RS(ins), rt = INS_RT(ins), rd = INS_RD(ins), a = r[rs], b = r[rt],
               sh = INS_SHAMT(ins);
    const auto imm = INS_IMMEDIATE(ins), sx = uint32_t(int16_t(imm));
    const auto merge = pending == rt && rt ? value : b;
    auto previous = pending, old = r[rt];
    commit();
    uint32_t after = next + 4;
    bool branch = false;
    auto jump = [&](uint32_t target) {
        branch = true;
        after = target;
    };
    auto cond = [&](bool take) { jump(take ? pc + 4 + sx * 4 : pc + 8); };
    auto set = [&](uint32_t reg, uint32_t v) {
        if (reg)
            r[reg] = v;
    };
    auto load = [&](uint32_t v) {
        if (previous == rt)
            r[rt] = old;
        pending = rt;
        value = v;
    };
    auto unsupported = [&] {
        throw Diagnostic{ErrorCode::unsupported,
                         "unsupported PSF instruction " + std::to_string(ins) + " at " + std::to_string(pc) +
                             " cycle " + std::to_string(bus.cycles),
                         {},
                         {}};
    };
    switch (op) {
    case OP_SPECIAL:
        switch (fn) {
        case FUNCT_SLL:
            set(rd, b << sh);
            break;
        case FUNCT_SRL:
            set(rd, b >> sh);
            break;
        case FUNCT_SRA:
            set(rd, uint32_t(int32_t(b) >> sh));
            break;
        case FUNCT_SLLV:
            set(rd, b << (a & 31));
            break;
        case FUNCT_SRLV:
            set(rd, b >> (a & 31));
            break;
        case FUNCT_SRAV:
            set(rd, uint32_t(int32_t(b) >> (a & 31)));
            break;
        case FUNCT_JR:
            if (callback == Callback::running && ins == 0x03e00008 && a == timer_return && !slot)
                callback = Callback::returning;
            jump(a);
            break;
        case FUNCT_JALR:
            if (!a && ins == 0x0040f809 && !previous && empty_dispatch(*this, bus)) {
                if (mode == Mode::strict || !warned_null_call) {
                    const auto message = "PSF null indirect call at " + std::to_string(pc) +
                                         " index 75 cycle " + std::to_string(bus.cycles);
                    if (mode == Mode::strict)
                        throw Diagnostic{ErrorCode::unsupported, message, {}, {}};
                    warn(message + " skipped");
                    warned_null_call = true;
                }
                jump(pc + 8); // Keep the link and execute the delay slot once.
            } else {
                jump(a);
            }
            set(rd, pc + 8);
            break;
        case FUNCT_SYSCALL:
            trap(8);
            return true;
        case FUNCT_BREAK:
            trap(9);
            return true;
        case FUNCT_MFHI:
            set(rd, hi);
            break;
        case FUNCT_MFLO:
            set(rd, lo);
            break;
        case FUNCT_MTHI:
            hi = a;
            break;
        case FUNCT_MTLO:
            lo = a;
            break;
        case FUNCT_MULT:
        case FUNCT_MULTU: {
            bool sign = fn == FUNCT_MULT;
            uint64_t product = sign ? uint64_t(int64_t(int32_t(a)) * int32_t(b)) : uint64_t(a) * b;
            lo = uint32_t(product);
            hi = uint32_t(product >> 32);
            auto size = sign && int32_t(a) < 0 ? ~a : a;
            ready = bus.cycles + (size < 2048 ? 6 : size < 1048576 ? 9 : 13);
            break;
        }
        case FUNCT_DIV:
        case FUNCT_DIVU: {
            bool sign = fn == FUNCT_DIV;
            ready = bus.cycles + 36;
            if (!b) {
                hi = a;
                lo = sign && int32_t(a) < 0 ? 1u : UINT32_MAX;
            } else if (sign) {
                lo = uint32_t(int64_t(int32_t(a)) / int32_t(b));
                hi = uint32_t(int64_t(int32_t(a)) % int32_t(b));
            } else {
                lo = a / b;
                hi = a % b;
            }
            break;
        }
        case FUNCT_ADD:
        case FUNCT_SUB: {
            auto result =
                int64_t(int32_t(a)) + (fn == FUNCT_ADD ? int64_t(int32_t(b)) : -int64_t(int32_t(b)));
            if (result < INT32_MIN || result > INT32_MAX) {
                trap(12);
                return true;
            }
            set(rd, uint32_t(result));
            break;
        }
        case FUNCT_ADDU:
            set(rd, a + b);
            break;
        case FUNCT_SUBU:
            set(rd, a - b);
            break;
        case FUNCT_SLT:
            set(rd, int32_t(a) < int32_t(b));
            break;
        case FUNCT_SLTU:
            set(rd, a < b);
            break;
        case FUNCT_AND:
            set(rd, a & b);
            break;
        case FUNCT_OR:
            set(rd, a | b);
            break;
        case FUNCT_XOR:
            set(rd, a ^ b);
            break;
        case FUNCT_NOR:
            set(rd, ~(a | b));
            break;
        default:
            unsupported();
        }
        break;
    case OP_REGIMM:
        if (rt != 0 && rt != 1 && rt != 16 && rt != 17)
            unsupported();
        if (rt & 16)
            set(31, pc + 8);
        cond((int32_t(a) >= 0) == bool(rt & 1));
        break;
    case OP_JAL:
        set(31, pc + 8);
        [[fallthrough]];
    case OP_J:
        if (startup.expected && pc == startup.loop + 32 && slot && op == OP_J) {
            startup.bytes += 4;
            if (startup.bytes < 108 && next == startup.loop && r[2] == 1) {
                startup.expected = startup.loop;
                bus.applied |= Bus::startup_jump;
                break;
            }
            if (startup.bytes != 108 || next != pc + 4 || r[2])
                startup = {};
        }
        jump(((pc + 4) & 0xf0000000) | (INS_TARGET(ins) << 2));
        break;
    case OP_BEQ:
        if (expected == ins && pc == compare_pc && previous == rs && !slot && next == pc + 4 &&
            !interrupted && !value && a && ram_word(a & ~3u) &&
            !Bus::word_at(bus.ram.data() + ((pc + 4) & 0x1fffff))) {
            // Forward zero only to this comparison. The normal writeback already ran.
            bus.applied |= Bus::load_compare;
            cond(true);
        } else {
            cond(a == b);
        }
        break;
    case OP_BNE:
        cond(a != b);
        break;
    case OP_BLEZ:
        cond(int32_t(a) <= 0);
        break;
    case OP_BGTZ:
        cond(int32_t(a) > 0);
        break;
    case OP_ADDI:
        if ((~(a ^ sx) & (a ^ (a + sx))) >> 31) {
            trap(12);
            return true;
        }
        [[fallthrough]];
    case OP_ADDIU:
        set(rt, a + sx);
        break;
    case OP_SLTI:
        set(rt, int32_t(a) < int32_t(sx));
        break;
    case OP_SLTIU:
        set(rt, a < sx);
        break;
    case OP_ANDI:
        set(rt, a & imm);
        break;
    case OP_ORI:
        set(rt, a | imm);
        break;
    case OP_XORI:
        set(rt, a ^ imm);
        break;
    case OP_LUI:
        set(rt, imm << 16);
        break;
    case OP_COP0:
        if (ins == 0x42000010)
            restore_status();
        else if (rs == RS_MFC) {
            switch (rd) {
            case 8:
                load(bad);
                break;
            case 12:
                load(sr);
                break;
            case 13:
                load(cause);
                break;
            case 14:
                load(epc);
                break;
            case 15:
                load(2);
                break;
            default:
                unsupported();
            }
        } else if (rs == RS_MTC) {
            if (rd == 12)
                sr = b;
            else if (rd == 13)
                cause = (cause & ~768u) | (b & 768);
            else if (rd == 14)
                epc = b;
            else
                unsupported();
        } else
            unsupported();
        break;
    default: {
        if (op < OP_LB || op > OP_SWR || op == 39 || op == 44 || op == 45)
            unsupported();
        auto addr = a + sx, offset = (addr & 3) * 8, aligned = addr & ~3u;
        bool partial = op == OP_LWL || op == OP_LWR || op == OP_SWL || op == OP_SWR;
        unsigned width = (op & 3) == 0 ? 1u : (op & 3) == 1 ? 2u : 4u;
        if (!partial && (addr & (width - 1))) {
            if (mode == Mode::compatibility && op == OP_SH && addr == 127 && b == 127 &&
                volume_stores != VolumeStores::done && !slot && !previous && next == pc + 4 &&
                !(sr & 0x410000) && !interrupted && volume_readback(*this, bus)) {
                if (volume_stores == VolumeStores::unused) {
                    warn("PSF ignored invalid master volume readback pointer 0x7f");
                    volume_caller = r[31];
                    volume_stores = VolumeStores::left;
                } else {
                    volume_stores = VolumeStores::done;
                }
                break;
            }
            bad = addr;
            trap(op >= OP_SB ? 5 : 4);
            return true;
        }
        // Isolated cache writes must never alter the backing RAM.
        if (sr & 0x10000)
            unsupported();
        if ((addr & 0x1fffffff) < 0x800000)
            wait = 6;
        if (partial && (addr & 0x1fffffff) >= 0x800000 && ((addr & 0x1fffffff) - 0x1f800000) >= 1024)
            unsupported();
        switch (op) {
        case OP_LB:
            load(uint32_t(int8_t(bus.read(addr, 1))));
            break;
        case OP_LH:
            load(uint32_t(int16_t(bus.read(addr, 2))));
            break;
        case OP_LBU:
        case OP_LHU:
        case OP_LW:
            load(bus.read(addr, width));
            // Two specific LW / BEQ reg,zero / NOP sequences in driver startup.
            if (mode == Mode::compatibility && (ins == 0x8d220014 || ins == 0x8e040010) &&
                !value && !slot && !interrupted && next == pc + 4 && ram_word(addr) &&
                ram_word(pc) && ram_word(pc + 4) && ram_word(pc + 8)) {
                compare_pc = pc + 4;
                compare_ins = ins == 0x8d220014 ? 0x1040001a : 0x10800005;
            }
            break;
        case OP_LWL:
            load((merge & ~(UINT32_MAX << (24 - offset))) | (bus.read(aligned, 4) << (24 - offset)));
            break;
        case OP_LWR:
            load((merge & ~(UINT32_MAX >> offset)) | (bus.read(aligned, 4) >> offset));
            break;
        case OP_SWL:
            bus.write(aligned, 4,
                      (bus.read(aligned, 4) & ~(UINT32_MAX >> (24 - offset))) | (b >> (24 - offset)));
            break;
        case OP_SWR:
            bus.write(aligned, 4, (bus.read(aligned, 4) & ~(UINT32_MAX << offset)) | (b << offset));
            break;
        default:
            bus.write(addr, width, b);
        }
    }
    }
    pc = next;
    next = after;
    slot = branch;
    return true;
}
}
