// SPDX-License-Identifier: MIT
#include "decoder.hpp"
namespace vgm {
void Decoder::block(Command& cmd, size_t& next) {
    using enum ChipId;
    constexpr ChipId streams[]{ym2612, rf5c68, rf5c164, pwm, okim6258, huc6280, scsp, nes_apu};
    constexpr ChipId images[]{sega_pcm, ym2608, ym2610,    ym2610,  ymf278b,  ymf271,  ymz280b,
                              ymf278b,  y8950,  multi_pcm, upd7759, okim6295, k054539, c140,
                              k053260,  qsound, es5505,    x1_010,  c352,     ga20,
                              k007232, bsmt2000, ics2115};
    const bool extended = song.metadata.version >= 0x172;
    auto p = cmd.source.offset;
    if (r.u8(p + 1) != 0x66)
        fail(p + 1, "invalid block marker");
    auto type = r.u8(p + 2);
    if (cmd.opcode == 0x68) {
        auto n = r.u24(p + 9);
        Transfer t{type, r.u24(p + 3), r.u24(p + 6), n ? n : 0x1000000u, {}};
        if (extended && (type & 127) == 8) {
            if (mode == Mode::strict)
                fail(p + 2, "ambiguous transfer target for bank 08", ErrorCode::unsupported);
            warn(p, "skipped ambiguous transfer from bank 08");
            return;
        }
        if ((type & 127) < 8) {
            t.chip = ChipKey{streams[type & 127], uint8_t(type >> 7)};
            t.variant = require(*t.chip, VGM_CAP_RAM, p).variant;
        } else {
            warn(p, "skipped unknown transfer type");
            return;
        }
        if (t.length > limits.banks)
            fail(p + 9, "transfer limit", ErrorCode::overflow);
        cmd.payload = t;
        return;
    }
    auto size = r.u32(p + 3);
    Block b{type, uint8_t(size >> 31), next, size & 0x7fffffffu};
    r.bytes(next, b.length);
    next += b.length;
    auto q = b.offset;
    auto prefix = [&](unsigned n) {
        if (b.length < n)
            fail(q, "truncated block header");
        b.offset += n;
        b.length -= n;
    };
    if (type < 128 && b.instance)
        fail(p + 3, "unexpected bank size flag");
    if ((type < 0x7f && (type & 63) > (extended ? 8 : 7)) ||
        (type > (extended ? 0x96 : 0x93) && type < 0xc0) ||
        (type > (extended ? 0xc3 : 0xc2) && type != 0xe0 && type != 0xe1)) {
        warn(p, "skipped unknown data block type");
        return;
    }
    if (type == 0x7f) {
        prefix(6);
        auto bits = r.u8(q + 2);
        if (!bits || bits > 32 || !r.u8(q + 3) || r.u8(q + 3) > bits || r.u8(q) > 1 ||
            r.u8(q + 1) > (r.u8(q) ? 0 : 2) || b.length != size_t(r.u16(q + 4)) * ((bits + 7) / 8))
            fail(q, "invalid PCM table");
        b.compression = Compression{r.u8(q), bits, r.u8(q + 3), r.u8(q + 1), r.u16(q + 4)};
        charge(banks, b.length, p);
    } else if (type < 128) {
        b.expanded = size;
        if (type >= 64) {
            prefix(10);
            auto method = r.u8(q), bits = r.u8(q + 5), packed = r.u8(q + 6), sub = r.u8(q + 7);
            b.expanded = r.u32(q + 1);
            unsigned stride = (bits + 7) / 8;
            if (method > 1 || !bits || bits > 32 || !packed || packed > bits || sub > (method ? 0 : 2) ||
                b.expanded % stride || (uint64_t(b.expanded / stride) * packed + 7) / 8 != b.length)
                fail(q, "invalid compressed PCM");
            b.compression = Compression{method, bits, packed, sub, r.u16(q + 8)};
        }
        charge(banks, b.expanded, p);
        charge(budget, b.expanded, p);
        charge(budget, 2 * sizeof(size_t), p);
        song.bank_sizes[type & 63] += b.expanded;
        ++song.block_counts[type & 63];
    } else if (type < 192) {
        prefix(8);
        b.image_size = r.u32(q);
        b.address = r.u32(q + 4);
        unsigned image = (type - 128) * 2 + b.instance;
        if (type == 0x83)
            b.region_id = 1;
        if (type == 0x90) {
            if (b.address & 0x40000000)
                fail(q + 4, "reserved ES550x ROM flag", ErrorCode::unsupported);
            b.region_id = uint8_t((b.address >> 28) & 3);
            b.high_bytes = (b.address >> 31) != 0;
            b.address &= 0x0fffffff;
            image = 2 * unsigned(std::size(images)) + 2 * b.region_id + b.instance;
        }
        if (b.address > b.image_size || b.length > b.image_size - b.address)
            fail(q, "image write exceeds size");
        b.chip = ChipKey{images[type - 128], b.instance};
        // Several partial writes can populate one image.
        if (b.high_bytes) {
            if (b.image_size > UINT32_MAX / 2)
                fail(q, "ES550x image size overflow", ErrorCode::overflow);
            b.address *= 2;
            b.image_size *= 2;
            if (2 * b.length > song.rom_scratch) {
                charge(budget, 2 * b.length - song.rom_scratch, p);
                song.rom_scratch = 2 * b.length;
            }
        }
        auto& allocated = image_sizes[image];
        if (b.image_size > allocated) {
            charge(banks, b.image_size - allocated, p);
            allocated = b.image_size;
        }
    } else {
        prefix(type < 224 ? 2 : 4);
        b.address = type < 224 ? r.u16(q) : r.u32(q);
        if (uint64_t(b.address) + b.length > (type < 224 ? 65536ull : 0x100000000ull))
            fail(q, "RAM range overflow");
        switch (type) {
        case 0xc0:
            b.chip = ChipKey{rf5c68, b.instance};
            break;
        case 0xc1:
            b.chip = ChipKey{rf5c164, b.instance};
            break;
        case 0xc2:
            b.chip = ChipKey{nes_apu, b.instance};
            break;
        case 0xc3:
            b.chip = ChipKey{k005289, b.instance};
            break;
        case 0xe0:
            b.chip = ChipKey{scsp, b.instance};
            break;
        case 0xe1:
            b.chip = ChipKey{es5503, b.instance};
            break;
        }
        charge(banks, b.length, p);
    }
    if (b.chip)
        b.variant = require(*b.chip, type == 0x87 || type >= 192 ? VGM_CAP_RAM : VGM_CAP_ROM, p).variant;
    cmd.payload = b;
}

void Decoder::stream(Command& cmd) {
    auto p = cmd.source.offset;
    Stream s{};
    if (cmd.opcode <= 0x8f || cmd.opcode == 0xe0) {
        if (cmd.opcode == 0xe0)
            s.start = r.u32(p + 1);
        else {
            s.chip = ChipKey{ChipId::ym2612, 0};
            s.reg = 0x2a;
            cmd.wait = cmd.opcode & 15;
        }
    } else {
        s.id = r.u8(p + 1);
        if (s.id == 0xff && cmd.opcode != 0x94)
            return;
        switch (cmd.opcode) {
        case 0x90: {
            auto id = r.u8(p + 2);
            if ((id & 127) >= chip_count())
                fail(p + 2, "unknown stream chip", ErrorCode::unsupported);
            s.chip = ChipKey{ChipId(id & 127), uint8_t(id >> 7)};
            s.port = r.u8(p + 3);
            s.reg = r.u8(p + 4);
            break;
        }
        case 0x91:
            s.bank = r.u8(p + 2);
            s.step = r.u8(p + 3);
            s.base = r.u8(p + 4);
            break;
        case 0x92:
            s.frequency = r.u32(p + 2);
            break;
        case 0x93:
            s.start = r.u32(p + 2);
            s.mode = r.u8(p + 6);
            s.length = r.u32(p + 7);
            break;
        case 0x95:
            s.block = r.u16(p + 2);
            s.mode = r.u8(p + 4);
            break;
        }
    }
    if (s.chip) {
        uint64_t caps = VGM_CAP_REG8;
        using enum ChipId;
        switch (s.chip->id) {
        case ym2612:
        case ym2608:
        case ym2610:
        case ymf262:
        case ymf278b:
        case ymf271:
        case scc:
            caps |= VGM_CAP_PORT;
            s.kind = WriteKind::port;
            break;
        case sega_pcm:
        case scsp:
        case x1_010:
        case c352:
        case k005289:
        case bsmt2000:
            fail(p + 2, "unsupported DAC stream destination encoding", ErrorCode::unsupported);
        case pwm:
            caps = VGM_CAP_PACKED;
            s.width_bits = 12;
            break;
        case qsound:
            caps = VGM_CAP_REG16;
            s.width_bits = 16;
            break;
        default:
            break;
        }
        s.variant = require(*s.chip, caps | register_caps(s.chip->id, s.reg), p).variant;
    }
    cmd.payload = s;
}
} // namespace vgm
