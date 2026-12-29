// SPDX-License-Identifier: MIT
#include "hes.hpp"
#include "hes_cpu.hpp"
#include <algorithm>

namespace vgm {
namespace {
class HesMachine final : public Machine {
    const HesImage& image;
    ProgramState state;
    hes::Cpu cpu;
    hes::Interrupts irq;
    uint8_t selected{};
    bool waiting{}, returned{};

    Status reset() override {
        state.ram = image.ram;
        cpu = {};
        cpu.a = uint8_t(state.song);
        cpu.pages.mpr = image.mpr;
        cpu.pc = image.request;
        pc = cpu.pc;
        selected = 0;
        irq = {};
        returned = waiting = false;
        // Host JSR returns to a virtual PC of zero. Never patch guest instructions.
        auto stack = cpu.pages.physical(0x21ff);
        if (stack < 0x1f0000 || stack >= 0x1f8000)
            return Diagnostic{ErrorCode::unsupported, "HES initial stack outside RAM (song=" +
                std::to_string(state.song) + ", PC=" + std::to_string(cpu.pc) +
                ", cycle=0, physical=" + std::to_string(stack) + ")", {}, {}};
        state.ram[stack-0x1f0000] = state.ram[stack-0x1f0001] = 0xff;
        cpu.s = 0xfd;
        return {};
    }

    Result<BusStep> dispatch(uint64_t now) override {
        irq.advance(now);
        BusStep step{1,{},0};
        if (cpu.boundary()) {
            pc = cpu.pc;
            auto vector = irq.vector();
            if (vector && !(cpu.p & 4)) {
                waiting = false;
                cpu.interrupt(vector);
            } else if (waiting) {
                // Only a permitted interrupt can wake the guest.
                step.delay.reset();
                if (!(cpu.p & 4)) {
                    if (irq.timer_at && !(irq.mask & 4))
                        step.delay = irq.timer_at - now;
                    if (irq.vblank_enabled && !(irq.mask & 2))
                        step.delay = std::min(step.delay.value_or(UINT64_MAX),irq.vblank_at-now);
                }
                return step;
            } else
                step.instructions = 1;
        }

        const auto bus = cpu.access();
        const auto address = cpu.direct_vdc() ? 0x1fe000u + bus.address : cpu.pages.physical(bus.address);
        const auto fail_at = [&](const std::string& reason) {
            return Diagnostic{ErrorCode::unsupported, reason + " (cycle=" + std::to_string(now) +
                              ", physical=" + std::to_string(address) + ")", {}, {}};
        };
        uint8_t input = 0;
        unsigned wait = 0;
        if (address < image.rom.size()) {
            if (cpu.instruction_byte() && !image.supplied[address])
                return fail_at("unmapped HES instruction");
            input = image.rom[address];
        } else if (address >= 0x1f0000 && address < 0x1f8000) {
            auto& cell = state.ram[address-0x1f0000];
            if (bus.write)
                cell = bus.value;
            input = cell;
        } else if (address < 0x1fe000 || cpu.instruction_byte())
            return fail_at("unsupported HES memory");
        else if (address >= 0x1fe800 && address <= 0x1fe809 && bus.write) {
            step.write = BusWrite{{ChipId::huc6280,0}, Variant::standard,
                                   {WriteKind::reg,0,address-0x1fe800,bus.value,8}, {}};
        } else {
            step.internal_io = 1;
            // VDC ports repeat every four bytes up to (but excluding) the VCE.
            const auto port = address < 0x1fe400 ? 0x1fe000u + (address & 3u) : address;
            switch (port) {
            case 0x1fe000:
                wait = 1;
                if (bus.write)
                    selected = bus.value & 31;
                else
                    input = irq.read_status();
                break;
            case 0x1fe001:
                if (bus.write)
                    return fail_at("unsupported HES I/O");
                // Model the undefined status high byte as zero without acknowledging IRQ1.
                input = 0;
                wait = 1;
                break;
            case 0x1fe002: case 0x1fe003:
                if (!bus.write)
                    return fail_at("unsupported HES VDC data read");
                wait = 1;
                if (selected == 5 && port == 0x1fe002)
                    irq.vblank_enabled = bus.value & 8;
                break;
            case 0x1fec00: case 0x1fec01:
                if (!bus.write)
                    input = irq.counter;
                else if (address & 1)
                    irq.enable_timer(now,bus.value & 1);
                else
                    irq.reload = bus.value & 127;
                break;
            case 0x1ff402:
                if (bus.write)
                    irq.mask = bus.value & 7;
                else
                    input = irq.mask;
                break;
            case 0x1ff403:
                if (bus.write)
                    irq.ack_timer();
                else
                    input = irq.pending;
                break;
            default:
                return fail_at("unsupported HES I/O");
            }
        }
        const auto scale = cpu.divisor;
        step.delay = scale*(cpu.complete(input) + wait);
        if (cpu.unsupported())
            return fail_at("unsupported HuC6280 opcode " + std::to_string(cpu.opcode()));
        if (cpu.boundary() && !cpu.pc && cpu.s == 255 &&
            cpu.opcode() == (returned ? 0x40 : 0x60)) {
            returned = waiting = true;
        }
        return step;
    }
public:
    HesMachine(const HesImage& h, ProgramState initial, size_t same_tick)
        : Machine(21477270, 1, {h.image.format, initial.song, same_tick, false}),
          image(h), state(std::move(initial)) {}
};
}

Result<std::unique_ptr<Machine>> start_hes(const HesImage& h, uint32_t song, const Limits& limits) {
    const auto used = h.image.bytes().size() + h.rom.size() + h.ram.size()*2 + h.supplied.size()/8;
    if (used > limits.memory || sizeof(HesMachine) > limits.memory-used)
        return Diagnostic{ErrorCode::overflow, "HES machine memory limit", {}, {}};
    auto state = h.image.start(song, [](const ProgramImage&, ProgramState&) -> Status { return {}; });
    if (auto* error = std::get_if<Diagnostic>(&state))
        return *error;
    auto machine = std::make_unique<HesMachine>(h, std::get<ProgramState>(std::move(state)), limits.same_tick);
    if (auto error = machine->restart())
        return *error;
    return machine;
}
}
