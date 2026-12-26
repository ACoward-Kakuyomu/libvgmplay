// SPDX-License-Identifier: MIT
#include "decoder.hpp"
namespace vgm {
namespace {
enum class Kind { unknown, reserved, nop, write, wait, end, block, transfer, stream };
struct Op {
    Kind kind;
    unsigned size;
};
constexpr auto table(unsigned v) {
    std::array<Op, 256> t{};
    auto range = [&](unsigned first, unsigned last, Kind kind, unsigned size) {
        for (unsigned i = first; i <= last; i++)
            t[i] = {kind, size};
    };
    t[0] = {Kind::nop, 1};
    range(0x30, 0x3f, Kind::reserved, 2);
    range(0x40, 0x4e, Kind::reserved, v <= 0x160 ? 2 : 3);
    range(0xc0, 0xdf, Kind::reserved, 4);
    range(0xe0, 0xff, Kind::reserved, 5);
    range(0x4f, 0x50, Kind::write, 2);
    range(0x51, v >= 0x151 ? 0x5f : 0x54, Kind::write, 3);
    t[0x61] = {Kind::wait, 3};
    range(0x62, 0x63, Kind::wait, 1);
    t[0x66] = {Kind::end, 1};
    if (v >= 0x110)
        range(0x70, 0x7f, Kind::wait, 1);
    if (v >= 0x150) {
        t[0x67] = {Kind::block, 7};
        range(0x80, 0x8f, Kind::stream, 1);
        t[0xe0] = {Kind::stream, 5};
    }
    if (v >= 0x151) {
        t[0x30] = t[0x3f] = {Kind::write, 2};
        range(0xa0, 0xb2, Kind::write, 3);
        range(0xc0, 0xc2, Kind::write, 4);
        range(0xd0, 0xd1, Kind::write, 4);
    }
    if (v >= 0x160) {
        t[0x68] = {Kind::transfer, 12};
        unsigned i = 0x90;
        for (unsigned n : {5, 5, 6, 11, 2, 5})
            t[i++] = {Kind::stream, n};
    }
    if (v >= 0x161) {
        range(0xb3, 0xbb, Kind::write, 3);
        range(0xc3, 0xc4, Kind::write, 4);
        range(0xd2, 0xd4, Kind::write, 4);
    }
    if (v >= 0x171) {
        t[0x31] = {Kind::write, 2};
        range(0xbc, 0xbf, Kind::write, 3);
        range(0xc5, 0xc8, Kind::write, 4);
        range(0xd5, 0xd6, Kind::write, 4);
        t[0xe1] = {Kind::write, 5};
    }
    if (v >= 0x172) {
        t[0x32] = {Kind::write, 2};
        range(0x40, 0x44, Kind::write, 3);
        t[0xc9] = {Kind::write, 4};
    }
    return t;
}
} // namespace
void Decoder::write(Command& cmd) {
    using enum ChipId;
    auto op = cmd.opcode;
    auto p = cmd.source.offset + 1;
    auto a = r.u8(p);
    ChipKey key{sn76489, 0};
    RegisterWrite w{WriteKind::reg, 0, 0, a, 8};
    if (op == 0xb0 && a >= 0x38 && a <= 0x3a && mode == Mode::compatibility) {
        // folding 0x38 onto 0x08 would change the channel enable mask.
        constexpr const char* messages[]{"ignored undefined RF5C68 register 0x38",
                                         "ignored undefined RF5C68 register 0x39",
                                         "ignored undefined RF5C68 register 0x3a"};
        warn(p - 1, messages[a - 0x38]);
        return;
    }
    if (op == 0xb1 && a > 8 && mode == Mode::compatibility) {
        warn(p - 1, "ignored undefined RF5C164 register");
        return;
    }
    if (op == 0x31) {
        key = {a & 64 ? ym2203 : ay8910, uint8_t(a >> 7)};
        w.kind = WriteKind::stereo;
        w.value = a & 63;
    } else if (op == 0x32) {
        key = {msm5205, uint8_t(a >> 7)};
        w.address = (a >> 4) & 7;
        w.value = a & 15;
        w.width_bits = 4;
    } else if (op >= 0x40 && op <= 0x44) {
        constexpr ChipId chips[]{mikey, k007232, k005289, msm5232, ics2115};
        key = {chips[op - 0x40], uint8_t(a >> 7)};
        w.address = a & 127;
        w.value = r.u8(p + 1);
        if (op == 0x42) {
            w.address >>= 4;
            w.value |= (a & 15) << 8;
            w.width_bits = 12;
        }
    } else if (op <= 0x50) {
        key.instance = op == 0x30 || op == 0x3f;
        if (op == 0x3f || op == 0x4f) {
            w.kind = WriteKind::stereo;
            w.port = 6;
        }
    } else if (op < 0xb0 && op != 0xa0) {
        constexpr ChipId fm[]{ym2413, ym2612, ym2612, ym2151, ym2203,  ym2608, ym2608, ym2610,
                              ym2610, ym3812, ym3526, y8950,  ymz280b, ymf262, ymf262};
        unsigned n = op & 15;
        key = {fm[n - 1], uint8_t(op >= 0xa1)};
        w.address = a;
        w.value = r.u8(p + 1);
        if (n == 2 || n == 3 || n == 6 || n == 7 || n == 8 || n == 9 || n >= 14) {
            w.kind = WriteKind::port;
            w.port = n & 1;
        }
    } else {
        constexpr ChipId bchips[]{rf5c68,     rf5c164,  pwm,      game_boy, nes_apu, multi_pcm,
                                  upd7759,    okim6258, okim6295, huc6280,  k053260, pokey,
                                  wonderswan, saa1099,  es5505,   ga20};
        constexpr ChipId cchips[]{sega_pcm, rf5c68,     rf5c164, multi_pcm, qsound,
                                  scsp,     wonderswan, vsu,     x1_010, bsmt2000};
        constexpr ChipId dchips[]{ymf278b, ymf271, scc, k054539, c140, es5503, es5505};
        key.id = op == 0xa0  ? ay8910
                 : op < 0xc0 ? bchips[op & 15]
                 : op < 0xd0 ? cchips[op & 15]
                 : op < 0xe0 ? dchips[op & 15]
                             : c352;
        auto b = r.u8(p + 1);
        if (op == 0xc0) {
            key.instance = b >> 7;
            b &= 127;
        } else if (key.id != rf5c68 && key.id != rf5c164 && key.id != pwm && key.id != qsound) {
            key.instance = a >> 7;
            a &= 127;
        }
        w.address = a;
        w.value = b;
        if (op == 0xb2) {
            w.address = a >> 4;
            w.value = ((a & 15) << 8) | b;
            w.width_bits = 12;
        }
        if (op >= 0xc0) {
            auto c = r.u8(p + 2);
            w.value = c;
            if (op <= 0xc2) {
                w.kind = WriteKind::mmio;
                w.address = a | (b << 8);
            } else if (op == 0xc3) {
                w.kind = WriteKind::bank;
                w.value = r.u16(p + 1);
                w.width_bits = 16;
            } else if (op == 0xc4) {
                w.address = c;
                w.value = (a << 8) | b;
                w.width_bits = 16;
            } else if (op >= 0xd0 && op <= 0xd2) {
                w.kind = WriteKind::port;
                w.port = a;
                w.address = b;
            } else if (op == 0xc9 || op == 0xd6) {
                w.value = (b << 8) | c;
                w.width_bits = 16;
            } else {
                w.address = (a << 8) | b;
                if (op < 0xd0 && op != 0xc7)
                    w.kind = WriteKind::mmio;
                if (op == 0xe1) {
                    w.value = (c << 8) | r.u8(p + 3);
                    w.width_bits = 16;
                }
            }
        }
    }
    uint64_t caps = w.width_bits == 12 ? VGM_CAP_PACKED : w.width_bits == 16 ? VGM_CAP_REG16 : VGM_CAP_REG8;
    switch (w.kind) {
    case WriteKind::port:
        caps |= VGM_CAP_PORT;
        break;
    case WriteKind::bank:
        caps = VGM_CAP_BANK;
        break;
    case WriteKind::mmio:
        caps = VGM_CAP_MMIO;
        break;
    case WriteKind::stereo:
        caps = VGM_CAP_STEREO_MASK;
        break;
    default:
        break;
    }
    caps |= register_caps(key.id, w.address);
    cmd.payload = Write{key, require(key, caps, p - 1).variant, w};
}

void Decoder::commands() {
    auto ops = table(song.metadata.version);
    // Avoid keeping both the old and new command arrays during large reallocations.
    // This is only a sizing pass. Leave malformed input diagnostics to the decoder.
    if (end - start >= (4u << 20)) {
        size_t entries = 0;
        for (size_t p = start; p < end && entries < limits.commands;) {
            auto spec = ops[r.u8(p)];
            if (spec.kind == Kind::unknown || spec.size > end - p)
                break;
            auto next = p + spec.size;
            if (spec.kind == Kind::block) {
                auto length = r.u32(p + 3) & 0x7fffffffu;
                if (length > end - next)
                    break;
                next += length;
            }
            ++entries;
            if (spec.kind == Kind::end) {
                if (entries <= budget / sizeof(Command) && entries <= song.commands.max_size()) {
                    charge(budget, entries * sizeof(Command), start);
                    song.commands.reserve(entries);
                }
                break;
            }
            p = next;
        }
    }
    size_t count = 0;
    size_t ignored6258 = 0, first6258Warning = 0;
    for (size_t p = start; p < end;) {
        opcode.reset();
        if (p == loop)
            song.loop = song.commands.size();
        if (song.commands.size() >= limits.commands || ++count > limits.same_tick)
            fail(p, "command budget", ErrorCode::overflow);
        auto op = r.u8(p);
        opcode = op;
        auto spec = ops[op];
        Command cmd{{p, song.ticks, song.commands.size()}, op};
        if (spec.kind == Kind::unknown)
            fail(p, "unknown opcode length", ErrorCode::unsupported);
        r.bytes(p, spec.size);
        auto next = p + spec.size;
        switch (spec.kind) {
        case Kind::reserved:
            if (mode == Mode::strict)
                fail(p, "reserved opcode", ErrorCode::unsupported);
            warn(p, "skipped reserved opcode");
            break;
        case Kind::nop:
            warn(p, "NOP");
            break;
        case Kind::write:
            // bit 7 selects the instance. Keep the slot even at a loop boundary.
            if (op == 0xb7 && mode == Mode::compatibility && (r.u8(p + 1) & 0x7f) == 0x17) {
                if (++ignored6258 == 1) {
                    first6258Warning = song.warnings.size();
                    warn(p, "ignored OKIM6258 register 0x17 writes: ");
                }
                break;
            }
            write(cmd);
            break;
        case Kind::wait:
            cmd.wait = op == 0x61 ? r.u16(p + 1) : op == 0x62 ? 735 : op == 0x63 ? 882 : (op & 15) + 1;
            break;
        case Kind::transfer:
        case Kind::block:
            block(cmd, next);
            break;
        case Kind::stream:
            stream(cmd);
            break;
        default:
            break;
        }
        append(song.commands, cmd, p);
        if (cmd.wait) {
            count = 0;
            song.ticks += cmd.wait;
        }
        if (op == 0x66) {
            opcode.reset();
            if (loop) {
                if (!song.loop)
                    fail(28, "loop not on command boundary");
                song.loop_ticks = song.ticks - song.commands[*song.loop].source.tick;
                if (!song.loop_ticks)
                    fail(28, "zero duration loop");
            }
            if (ignored6258)
                song.warnings[first6258Warning].message += std::to_string(ignored6258);
            if (song.metadata.declared_ticks != song.ticks)
                warn(24, "total ticks differ");
            if (song.metadata.declared_loop != song.loop_ticks)
                warn(32, "loop ticks differ");
            if (next != end)
                warn(next, "padding after end");
            if (old_fm && !index[2] && !index[4] && !index[6])
                require({old_fm > 5000000 ? ChipId::ym2612 : ChipId::ym2413, 0}, 0, 16);
            return;
        }
        p = next;
    }
    opcode.reset();
    fail(end, "missing end command");
}
} // namespace vgm
