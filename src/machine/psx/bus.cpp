// SPDX-License-Identifier: MIT
#include "machine.hpp"
#include <vgm/player.h>
#include <algorithm>
#include <type_traits>

namespace vgm::psx {
namespace {
[[noreturn]] void unsupported(uint32_t addr, uint64_t time) {
    throw Diagnostic{ErrorCode::unsupported,
                     "unsupported PSF bus access " + std::to_string(addr) + " cycle " + std::to_string(time),
                     {},
                     {}};
}
uint32_t map(uint32_t a, unsigned w, uint64_t time) {
    if ((a >= 0x20000000 && a < 0x80000000) || a >= 0xc0000000 || (w != 1 && w != 2 && w != 4) ||
        (a & (w - 1)))
        unsupported(a, time);
    return a & 0x1fffffff;
}
}
Bus::Bus(const PsfImage& s)
    : ram(s.image.ram_bytes()), compatibility(s.mode == Mode::compatibility), refresh(s.refresh) {
    std::ranges::copy(s.image.bytes(), ram.begin() + s.load);
}
uint16_t& Bus::sound_word(uint32_t index) {
    index &= 0x3ffff;
    if ((control & 64) && index == irq_address && !spu_irq) {
        spu_irq = true;
        stat |= 512;
    }
    return sound[index];
}
uint16_t Bus::transfer(bool store, uint16_t v) {
    if (!transfer_control)
        unsupported(0x1f801da8, cycles);
    if (store)
        store_sound(cursor, v);
    else
        v = sound_word(cursor);
    cursor = (cursor + 1) & 0x3ffff;
    return v;
}
uint32_t Bus::read(uint32_t addr, unsigned w) {
    auto a = map(addr, w, cycles);
    if (a < 0x800000 || a - 0x1f800000 < 1024) {
        auto* p = a < 0x800000 ? ram.data() + (a & 0x1fffff) : scratch.data() + (a & 1023);
        if (w == 4)
            return word_at(p);
        return w == 2 ? p[0] | (uint32_t(p[1]) << 8) : p[0];
    }
    if (compatibility && w == 1 && a == 0x1f801803 && cd_index == 1) {
        ++io;
        return 0xe0; // No command issued and no pending CD interrupt.
    }
    if (w == 4 && a == 0x1f801020 && common_delay) {
        ++io;
        return 0x1325;
    }
    if (compatibility && w == 1 && a - 0x1f801c00u < 24 * 16 && (a & 12) == 8) {
        ++io;
        applied |= adsr_byte;
        const auto pair = spu.read((a - 0x1f801c00u) & ~1u);
        return (pair >> ((a & 1) * 8)) & 0xff;
    }
    if (w == 1)
        unsupported(addr, cycles);
    if (a - 0x1f801100 < 48) {
        auto& t = timers[(a >> 4) % 16];
        switch (a & 15) {
        case 0:
            return t.count;
        case 4: {
            auto m = t.mode;
            t.mode &= 0x7ff;
            return m;
        }
        case 8:
            return t.target;
        }
    }
    if (a == 0x1f801070)
        return stat;
    if (a == 0x1f801074)
        return mask;
    if (w == 4) {
        switch (a) {
        case 0x1f801014:
            return dev4;
        case 0x1f8010c0:
            return madr;
        case 0x1f8010c4:
            return bcr;
        case 0x1f8010c8:
            return chcr;
        case 0x1f8010f0:
            return dpcr;
        case 0x1f8010f4:
            return dicr;
        }
    } else {
        ++io;
        switch (a) {
        case 0x1f801da4:
            return irq_address >> 2;
        case 0x1f801da6:
            return start;
        case 0x1f801da8:
            return transfer(false, 0);
        case 0x1f801daa:
            return control;
        case 0x1f801dac:
            return transfer_control;
        case 0x1f801dae:
            return (control & 63) | (spu_irq ? 64 : 0) | (spu.capture >= 256 ? 2048 : 0);
        default:
            if (a - 0x1f801c00 < 0x260)
                return spu.read(a - 0x1f801c00);
        }
    }
    unsupported(addr, cycles);
}
void Bus::write(uint32_t addr, unsigned w, uint32_t v) {
    auto a = map(addr, w, cycles);
    if (a < 0x800000 || a - 0x1f800000 < 1024) {
        auto* p = a < 0x800000 ? ram.data() + (a & 0x1fffff) : scratch.data() + (a & 1023);
        for (unsigned i = 0; i < w; ++i)
            p[i] = uint8_t(v >> (8 * i));
        return;
    }
    if (compatibility && w == 1 &&
        ((a == 0x1f801800 && v <= 1) || (a == 0x1f801803 && !cd_index && !v))) {
        ++io;
        applied |= cd_init;
        cd_index = uint8_t(v);
        return;
    }
    if (compatibility && w == 4 && a == 0x1f801020 && v == 0x1325) {
        ++io;
        applied |= delay_setting;
        common_delay = true;
        return;
    }
    if (w == 1)
        unsupported(addr, cycles);
    if (a - 0x1f801100 < 48) {
        unsigned index = (a >> 4) & 15;
        auto& t = timers[index];
        switch (a & 15) {
        case 0:
            t.count = uint16_t(v);
            t.hold = true;
            return;
        case 4:
            // GPU pixel clock and horizontal blank duration require a video mode.
            if (index == 0 && ((v & 256) || ((v & 1) && !(v & 2))))
                unsupported(addr, cycles);
            t = {0, uint16_t((v & 1023) | 1024), t.target, true};
            return;
        case 8:
            t.target = uint16_t(v);
            return;
        }
    }
    if (a == 0x1f801070) {
        stat &= v;
        return;
    }
    if (a == 0x1f801074) {
        mask = v & 2047;
        return;
    }
    if (w == 4) {
        switch (a) {
        case 0x1f801014:
            // Bits 21-23 read zero. No address error (bit 28) is generated here.
            dev4 = v & ~0x10e00000u;
            return;
        case 0x1f8010c0:
            madr = v & 0xffffff;
            return;
        case 0x1f8010c4:
            bcr = v;
            return;
        case 0x1f8010c8:
            if (v & 0x01000000) {
                if ((v & 0x500) || ((v & 0x200) && ((bcr - 1u) & 65535) >= 16))
                    unsupported(addr, cycles);
                address = madr & ~3u;
                word = phase = 0;
            }
            chcr = v;
            return;
        case 0x1f8010f0:
            dpcr = v;
            return;
        case 0x1f8010f4:
            dicr = (dicr & 0xff000000 & ~(v & 0x7f000000)) | (v & 0xff807f);
            dma_irq();
            return;
        }
    } else {
        ++io;
        // Count only consecutive zero halfword writes within the SPU register file.
        if (compatibility && a - 0x1f801c00 < 0x260) {
            if (a == 0x1f801c00)
                clear_words = 0;
            if (!v && clear_words < 256 && a == 0x1f801c00u + 2u * clear_words)
                ++clear_words;
            else
                clear_words = 0;
            if (clear_words && !control && !dma_active()) {
                if (a == 0x1f801dac) {
                    transfer_control = 0;
                    applied |= spu_clear;
                    return;
                }
                if (!transfer_control && (a == 0x1f801dae ||
                    ((a == 0x1f801db8 || a == 0x1f801dba) && !spu.read(0x1b8) && !spu.read(0x1ba))))
                    return;
            }
        }
        switch (a) {
        case 0x1f801da4:
            irq_address = (v & 65535) * 4;
            return;
        case 0x1f801da6:
            start = uint16_t(v);
            cursor = start * 4u;
            return;
        case 0x1f801da8:
            transfer(true, uint16_t(v));
            return;
        case 0x1f801daa:
            if (!transfer_control && (v & 0xb0))
                unsupported(addr, cycles);
            control = uint16_t(v);
            if (!(v & 64))
                spu_irq = false;
            return;
        case 0x1f801dac:
            if (v != 4)
                unsupported(addr, cycles);
            transfer_control = 4;
            return;
        default:
            if (a - 0x1f801c00 < 0x200)
                return spu.write(a - 0x1f801c00, uint16_t(v));
        }
    }
    unsupported(addr, cycles);
}
void Bus::dma_irq() {
    bool high = (dicr & 0x8000) || ((dicr & 0x800000) && (dicr & 0x7f000000));
    if (high && !(dicr >> 31))
        stat |= 8;
    dicr = (dicr & 0x7fffffff) | (uint32_t(high) << 31);
}
bool Bus::dma_active() const { return (dpcr & 0x80000) && (chcr & 0x1000000) && (chcr & 0x10000200); }
void Bus::dma_cycle() {
    if (!transfer_control)
        unsupported(0x1f8010c8, cycles);
    if (++phase != 4)
        return;
    phase = 0;
    if (address >= 0x800000) {
        dicr |= 0x8000;
        chcr &= ~0x11000000u;
        dma_irq();
        return;
    }
    if (chcr & 1) {
        auto data = read(address, 4);
        transfer(true, uint16_t(data));
        transfer(true, uint16_t(data >> 16));
    } else {
        uint32_t data = transfer(false, 0);
        write(address, 4, data | (uint32_t(transfer(false, 0)) << 16));
    }
    io += 2;
    address = (address + ((chcr & 2) ? 0xfffffcu : 4u)) & 0xffffff;
    if ((++word & 65535) != (bcr & 65535))
        return;
    word = 0;
    bool done = true;
    if (chcr & 512) {
        madr = address;
        bcr -= 65536;
        done = (bcr >> 16) == 0;
    }
    if (done)
        chcr &= ~0x11000000u;
    if ((done || (dicr & 16)) && (dicr & 0x900000) == 0x900000)
        dicr |= 0x10000000;
    dma_irq();
}
bool Timer::clock(bool blank, bool edge, bool source, unsigned index) {
    if (!(mode & 128))
        mode |= 1024;
    if (mode & 1) {
        unsigned kind = (mode >> 1) & 3;
        if (index == 2) {
            if (kind == 0 || kind == 3)
                return false;
        } else {
            if (edge)
                started = true;
            if (edge && (kind == 1 || kind == 2)) {
                count = 0;
                hold = true;
                return false;
            }
            if ((kind == 0 && blank) || (kind == 2 && !blank) || (kind == 3 && !started))
                return false;
        }
    }
    if (hold) {
        hold = false;
        return false;
    }
    if (!source)
        return false;
    if ((mode & 8) && count == target) {
        count = 0;
        hold = true;
        return false;
    }
    ++count;
    bool match = count == target, top = count == 65535;
    if (!match && !top)
        return false;
    if (match)
        mode |= 2048;
    if (top)
        mode |= 4096;
    if ((fired && !(mode & 64)) || !((match && (mode & 16)) || (top && (mode & 32))))
        return false;
    fired = true;
    mode ^= 1024;
    return !(mode & 1024);
}
// Advance only complete branch/NOP pairs before the next peripheral event.
// Timer edges, including the cycle after a target reset, stay in clock().
unsigned Bus::idle_cycles(unsigned limit) {
    const unsigned lines = refresh == 60 ? 263 : 314;
    const unsigned period = refresh == 60 ? 33868800 / 60 : 33868800 / 50;
    auto n = std::min(limit, (period - 1 - frame) / lines);
    const bool horizontal = timers[1].mode & 256;
    const bool divided = timers[2].mode & 512;
    const auto phase8 = unsigned(cycles & 7);
    for (unsigned i = 0; i < 3; ++i) {
        const auto& t = timers[i];
        // In mode 0x107 timer 1 starts at a frame edge and counts line edges.
        // Neither can occur before the line boundary used to bound n.
        const bool sync107 = i == 1 && (t.mode & 0x3ff) == 0x107;
        if (((t.mode & 1) && !sync107) || t.hold || !(t.mode & (128 | 1024)) ||
            t.count == 65535 || ((t.mode & 8) && t.count == t.target))
            return 0;
        if (i == 1 && horizontal)
            continue;
        const unsigned edge = t.target > t.count ? t.target : 65535;
        const auto distance = edge - t.count;
        n = std::min(n, (i == 2 && divided ? 8 * distance - phase8 : distance) - 1);
    }
    n &= ~1u;
    if (!n)
        return 0;
    frame += lines * n;
    cycles += n;
    timers[0].count += uint16_t(n);
    if (!horizontal)
        timers[1].count += uint16_t(n);
    timers[2].count += uint16_t(divided ? (phase8 + n) / 8 : n);
    io = 0;
    return n;
}
void Bus::clock() {
    ++cycles;
    const unsigned lines = refresh == 60 ? 263 : 314;
    const unsigned period = refresh == 60 ? 33868800 / 60 : 33868800 / 50;
    frame += lines;
    bool h = frame >= period;
    if (h) {
        frame -= period;
        if (++line == lines) {
            line = 0;
            stat |= 1;
        }
    }
    if (timers[0].clock(false, h, true, 0))
        stat |= 16;
    if (timers[1].clock(line < (refresh == 60 ? 23u : 26u), h && !line, h || !(timers[1].mode & 256), 1))
        stat |= 32;
    if (timers[2].clock(false, false, !(timers[2].mode & 512) || !(cycles & 7), 2))
        stat |= 64;
}
Console::Console(const PsfImage& s, size_t limit)
    : Machine(33868800, 1, {VGM_PLAYER_FORMAT_PSF1, 0, limit, false}),
      StereoVoices({"SPU 1", "SPU 2", "SPU 3", "SPU 4", "SPU 5", "SPU 6", "SPU 7", "SPU 8",
                    "SPU 9", "SPU 10", "SPU 11", "SPU 12", "SPU 13", "SPU 14", "SPU 15", "SPU 16",
                    "SPU 17", "SPU 18", "SPU 19", "SPU 20", "SPU 21", "SPU 22", "SPU 23", "SPU 24"}),
      image(s), bus(s) {
    cpu.pc = s.pc;
    cpu.next = s.pc + 4;
    cpu.r[29] = s.sp;
}
vgm_voice_state_v1 Console::state(uint32_t id) const {
    const auto now = *cycle_time(bus.cycles, 33868800, 1);
    const auto& v = bus.spu.voices[id];
    const auto& r = bus.spu.reg;
    vgm_voice_state_v1 s{};
    s.struct_size = sizeof(s);
    s.time = {now.tick, now.frac, 0};
    s.valid_fields = VGM_VOICE_KEY_ON | VGM_VOICE_ACTIVE | VGM_VOICE_PAN;
    s.kind = (r[0xca + id / 16] & (1u << (id % 16))) ? VGM_VOICE_NOISE : VGM_VOICE_PCM;
    s.key_on = v.stage != Voice::release;
    s.active = v.level != 0;
    if (v.level >= 0) {
        s.valid_fields |= VGM_VOICE_LEVEL;
        s.level = uint32_t(v.level * 32767.f);
    }
    s.pan_mask = (r[id * 8] ? 1u : 0u) | (r[id * 8 + 1] ? 2u : 0u);
    return s;
}
vgm_status Console::pcm_state(uint32_t id, vgm_pcm_voice_state_v1& out) {
    auto& spu = bus.spu;
    if (id >= spu.sources.size())
        return VGM_INVALID_ARGUMENT;
    auto& range = spu.sources[id];
    out = {};
    out.struct_size = sizeof(out);
    out.voice_id = id;
    out.voice = state(id);
    out.format = VGM_PLAYER_PCM_PSX_ADPCM;
    out.trigger = range.trigger;
    out.material = range.material;
    if (!range.trigger || out.voice.kind == VGM_VOICE_NOISE)
        return VGM_OK;
    if (!id || !(spu.reg[0xc8 + id / 16] & (1u << (id % 16)))) {
        out.speed = 44100. * pitch_step(spu.reg[id * 8 + 2], false, 0) / 4096.;
        out.valid_fields = VGM_PCM_SPEED;
    }
    // Inspect storage directly. A guest sound_word read could raise an IRQ.
    out.length = range.inspect<16,28>(spu.writes, [&](unsigned pos) { return bus.sound[pos / 2] >> 8; });
    out.material = range.material;
    if (out.length) {
        out.end = out.length;
        out.valid_fields |= VGM_PCM_START | VGM_PCM_END | VGM_PCM_RANGE | VGM_PCM_COMPLETE;
    }
    return VGM_OK;
}
vgm_status Console::copy_samples(uint32_t id, uint64_t offset, std::span<int16_t> dst) {
    vgm_pcm_voice_state_v1 current{};
    auto rc = pcm_state(id, current);
    if (rc != VGM_OK)
        return rc;
    if (!current.length)
        return VGM_UNSUPPORTED;
    if (offset > current.length || dst.size() > current.length - offset)
        return VGM_INVALID_ARGUMENT;
    Adpcm decoder{};
    const unsigned first = bus.spu.sources[id].address / 2;
    for (unsigned i = 0; i < offset + dst.size(); ++i) {
        const unsigned pos = first + i / 28 * 8;
        const auto value = decoder.decode(uint8_t(bus.sound[pos]), bus.sound[pos + 1 + i % 28 / 4], i % 28);
        if (i >= offset)
            dst[i - offset] = value;
    }
    return VGM_OK;
}
size_t Console::drain(std::span<float> out) {
    if (out.size() > count)
        return 0;
    std::copy_n(pending.begin(), out.size(), out.begin());
    count -= out.size();
    consume(out.size() / 2, count / 2);
    if (count && !out.empty())
        std::move(pending.begin() + out.size(), pending.begin() + out.size() + count, pending.begin());
    return out.size();
}
Status Console::reset() {
    cpu = {};
    retired_total = 0;
    pending_warning.reset();
    cpu.pc = image.pc;
    cpu.next = image.pc + 4;
    cpu.r[29] = image.sp;
    bus = Bus(image);
    reset_frames();
    count = 0;
    return {};
}
std::unique_ptr<Console::Snapshot> Console::save_for_seek() const {
    if (count || frames_pending() || pending_warning || retired_total > seek_limit_)
        return {};
    auto point = std::make_unique<Snapshot>(execution_state(), cpu, bus);
    point->execution.used.seek = retired_total;
    // A replay from zero never inspects sample ranges until the seek finishes.
    // Keep the trigger and the start address/generation from the last key-on.
    for (auto& range : point->bus.spu.sources) {
        range.examined = false;
        range.length = 0;
        range.material = 0;
    }
    return point;
}
void Console::restore_for_seek(Snapshot&& point) noexcept {
    static_assert(std::is_nothrow_move_assignable_v<Bus>);
    restore_execution(point.execution);
    retired_total = used_.seek;
    cpu = point.cpu;
    bus = std::move(point.bus);
    count = 0;
    reset_frames();
}
bool Console::cycle(bool sample) {
    pc = cpu.pc;
    bus.io = 0;
    bool instruction = false;
    if (bus.dma_active())
        bus.dma_cycle();
    else
        instruction = cpu.issue(bus, image.mode, pending_warning);
    bus.clock();
    if (sample) {
        if (count + 2 > pending.size())
            throw Diagnostic{ErrorCode::overflow, "SPU queue full", {}, {}};
        for (auto x : bus.spu.sample(bus, muted, next_frame()))
            pending[count++] = x;
    }
    return instruction;
}

void Console::report_compatibility() {
    if (pending_warning || bus.applied == bus.reported)
        return;
    const auto changes = bus.applied & ~bus.reported;
    std::string message = "PSF compatibility:";
    if (changes & Bus::load_compare)
        message += " forwarded zero to immediate branch;";
    if (changes & Bus::cd_init)
        message += " assumed idle CD-ROM;";
    if (changes & Bus::delay_setting)
        message += " COMMON_DELAY timing unchanged;";
    if (changes & Bus::spu_clear)
        message += " accepted SPU zero initialization;";
    if (changes & Bus::empty_append)
        message += " empty strcat;";
    if (changes & Bus::sim_open)
        message += " sim: open returned failure;";
    if (changes & Bus::adsr_byte)
        message += " read SPU ADSR byte;";
    if (changes & Bus::startup_load)
        message += " forwarded startup load to XOR;";
    if (changes & Bus::startup_jump)
        message += " preserved taken startup branch;";
    if (changes & Bus::startup_return)
        message += " skipped startup SetMem;";
    pending_warning = Diagnostic{ErrorCode::unsupported, std::move(message), {}, {}};
    bus.reported = bus.applied;
}

Result<BusStep> Console::dispatch(uint64_t) try {
    const bool instruction = cycle(bus.cycles % 768 == 767);
    report_compatibility();
    return BusStep{1, {}, instruction, bus.io};
} catch (const Diagnostic& d) {
    return d;
}

// The synchronous SPU produces one sample per tick and never forwards a bus
// write. Only the horizon and budget window are shared across cycles.
Result<Step> Console::advance(uint64_t end, unsigned tenths, bool replay) try {
    constexpr unsigned period = 33868800 / 44100;
    const auto max_io = io_limit();
    while (true) {
        const auto tick = bus.cycles / period;
        auto offset = unsigned(bus.cycles % period);
        // Include exactly the cycle starts strictly before the fractional end.
        const unsigned stop = tick < end ? period : tick == end ? (tenths * period + 9) / 10 : 0;
        if (offset >= stop)
            break;
        used_.begin_tick(tick);
        const auto before = used_.second;
        // Finish an initial delay slot before probing. Once the CPU is busy,
        // run to the horizon without further checks for a newly entered loop.
        auto until = cpu.slot ? offset + 1 : offset;
        while (offset < stop) {
            for (; offset < until; ++offset) {
                const bool retired = cycle(offset + 1 == period);
                if (auto reason = used_.charge(retired, bus.io, replay, max_io, seek_limit_))
                    return context({ErrorCode::overflow, reason, {}, {}}, tick);
                if (!bus.cycles)
                    return context({ErrorCode::overflow, "machine cycle overflow", {}, {}}, tick);
            }
            if (offset == stop)
                break;
            until = stop;
            const auto room = std::min(stop, period - 1) - offset;
            auto budget = used_;
            if (room < 2 || !cpu.idle_pair(bus) || room > UINT64_MAX - bus.cycles ||
                budget.charge(room, 0, replay, max_io, seek_limit_))
                continue;
            if (const auto n = bus.idle_cycles(room)) {
                pc = cpu.pc + 4; // Last NOP. The CPU is back at the branch.
                used_.charge(n, 0, replay, max_io, seek_limit_);
                offset += n;
                // Execute the peripheral edge normally, then recheck live code and IRQs.
                until = std::min(stop, offset + 2);
            }
        }
        // Both paths charge retired instructions, excluding DMA and CPU stalls.
        retired_total += used_.second - before;
    }
    report_compatibility();
    return Step{{end, uint32_t((uint64_t(tenths) << 32) / 10)}, {}};
} catch (const Diagnostic& d) {
    return context(d, used_.tick);
}
}
