// SPDX-License-Identifier: MIT
#include "kss_machine.hpp"
#include "kss_z80.h"
#include <array>

namespace vgm {
namespace {
constexpr uint32_t clock_hz = 3579545;
class KssMachine final : public Machine {
    const KssImage& k;
    KssMemory memory;
    std::unique_ptr<kss_z80, decltype(&kss_z80_free)> cpu{kss_z80_create(), kss_z80_free};
    uint8_t song, address{}, fm_address{};
    std::array<uint8_t, 16> psg{};
    bool initializing{}, entering{}, warned{};
    uint64_t started{}, deadline{};
    unsigned remainder{};

    void initialize() {
        kss_z80_reset(cpu.get(), song);
        initializing = entering = true;
        address = fm_address = 0;
        psg.fill(0);
        remainder = 0;
        started = deadline = 0;
    }
    Status reset() override {
        memory.reset();
        initialize();
        return {};
    }
    Status advance_deadline() {
        const auto period = clock_hz + remainder;
        const auto delta = period / k.hz;
        if (deadline > UINT64_MAX - delta)
            return Diagnostic{ErrorCode::overflow, "KSS deadline overflow", {}, {}};
        deadline += delta;
        remainder = period % k.hz;
        return {};
    }
    Result<BusStep> dispatch(uint64_t cycle) override {
        if (entering) {
            started = cycle;
            entering = false;
            if (!initializing) {
                if (auto error = advance_deadline())
                    return *error;
            }
            memory.write(0xf37f, 0);
            memory.write(0xf37e, 0);
            kss_z80_enter(cpu.get(), initializing ? k.init : k.play);
        }
        const auto bus = kss_z80_tick(cpu.get());
        if (!initializing && cycle - started >= clock_hz && bus.action != KSS_RETURN)
            return Diagnostic{ErrorCode::overflow, "PLAY time limit", {}, {}};

        BusStep step{1, {}, 0};
        switch (bus.action) {
        case KSS_RETURN:
            if (initializing) {
                initializing = false;
                step.returned = true;
                deadline = cycle;
                if (auto error = advance_deadline())
                    return *error;
            }
            while (deadline < cycle) {
                if (!warned) {
                    warned = true;
                    pending_warning = Diagnostic{ErrorCode::overflow, "KSS PLAY overran its period; skipped calls", {}, {}};
                }
                if (auto error = advance_deadline())
                    return *error;
            }
            entering = true;
            step.delay = deadline - cycle;
            break;
        case KSS_FETCH:
            pc = bus.address;
            step.instructions = 1;
            [[fallthrough]];
        case KSS_READ: {
            auto value = memory.read(bus.address);
            if (auto* error = std::get_if<Diagnostic>(&value))
                return *error;
            kss_z80_supply(cpu.get(), std::get<uint8_t>(value));
            break;
        }
        case KSS_WRITE:
            if (auto reg = memory.write(bus.address, bus.value))
                step.write = BusWrite{{ChipId::scc, 0}, Variant(VGM_VARIANT_SCC_PLUS), *reg, {}};
            break;
        case KSS_OUT:
            switch (uint8_t(bus.address)) {
            case 0xfe:
                memory.select16(bus.value);
                break;
            case 0x7c:
            case 0x7d:
                if (!k.fmpac)
                    return Diagnostic{ErrorCode::unsupported, "KSS FMPAC not declared", {}, {}};
                if (uint8_t(bus.address) == 0x7c) {
                    fm_address = bus.value & 63;
                    step.internal_io = 1;
                } else {
                    step.write = BusWrite{{ChipId::ym2413, 0}, Variant::standard,
                                          {WriteKind::reg, 0, fm_address, bus.value, 8}, {}};
                }
                break;
            case 0xa0:
                address = bus.value & 31;
                step.internal_io = 1;
                break;
            case 0xa1: {
                // Mirror the AY register widths but retain both I/O directions in R7.
                static constexpr uint8_t masks[] = {
                    255,15,255,15,255,15,31,255,31,31,31,255,255,15,255,255
                };
                if (address >= 16)
                    return Diagnostic{ErrorCode::unsupported, "unsupported KSS PSG address", {}, {}};
                psg[address] = bus.value & masks[address];
                step.write = BusWrite{{ChipId::ay8910, 0}, Variant::standard,
                                      {WriteKind::reg, 0, address, bus.value, 8}, {}};
                break;
            }
            default:
                return Diagnostic{ErrorCode::unsupported, "unsupported KSS output port", {}, {}};
            }
            break;
        case KSS_IN:
            if (uint8_t(bus.address) != 0xa2)
                return Diagnostic{ErrorCode::unsupported, "unsupported KSS input port", {}, {}};
            if (address >= 16)
                return Diagnostic{ErrorCode::unsupported, "unsupported KSS PSG address", {}, {}};
            if (address >= 14 && !(psg[7] & (address == 14 ? 0x40 : 0x80)))
                kss_z80_supply(cpu.get(), 0xff);
            else
                kss_z80_supply(cpu.get(), psg[address]);
            step.internal_io = 1;
            break;
        case KSS_IDLE:
            break;
        }
        return step;
    }
public:
    KssMachine(const KssImage& image, KssMemory bus, uint32_t selector, size_t same_tick)
        : Machine(clock_hz, 1, {image.image.format, selector, same_tick, true}),
          k(image), memory(std::move(bus)), song(uint8_t(selector)) {
        if (!cpu)
            throw std::bad_alloc{};
        initialize();
    }
};
}

Result<std::unique_ptr<Machine>> start_kss(const KssImage& k, uint32_t song, const Limits& limits) {
    const auto used = k.image.bytes().size() + k.image.ram_bytes() + k.title_bytes;
    if (used > limits.memory || sizeof(KssMachine) + kss_z80_size() > limits.memory - used)
        return Diagnostic{ErrorCode::overflow, "KSS machine memory limit", {}, {}};
    auto state = KssMemory::start(k, song);
    if (auto* error = std::get_if<Diagnostic>(&state))
        return *error;
    return std::make_unique<KssMachine>(k, std::get<KssMemory>(std::move(state)), song, limits.same_tick);
}
}
