// SPDX-License-Identifier: MIT
#include "decoder.hpp"
#include <algorithm>

namespace vgm {
namespace {
struct Slot {
    size_t chip = SIZE_MAX;
    bool excess{}, warned_excess{}, warned_invalid{};
};
constexpr ChipId types[] = {ChipId::ay8910, ChipId::ym2203, ChipId::ym2612, ChipId::ym2608,
                            ChipId::ym2151, ChipId::ym2413, ChipId::ym3526, ChipId::ym3812, ChipId::ymf262};

uint32_t long_wait(ByteReader r, size_t& p) {
    uint32_t value = 0;
    for (unsigned shift = 0;; shift += 7) {
        const auto b = r.u8(p++);
        if (shift == 28 && b > 15)
            fail(p - 1, "S98 wait too large", ErrorCode::overflow);
        value |= uint32_t(b & 127) << shift;
        if (!(b & 128))
            break;
    }
    if (value > UINT32_MAX - 2)
        fail(p - 1, "S98 wait overflow", ErrorCode::overflow);
    return value + 2;
}
// Some loggers split a patch upload and its final attenuation across a 1 ms
// wait. The previous note can still be audible during release.
struct OpnaPatch {
    uint64_t off{};
    bool active{}, algorithm{}, pan{};
    unsigned release{};
    std::array<unsigned, 6> groups{};
    std::array<Command*, 4> before{};
    std::array<unsigned, 4> after{};

    void record(Command& cmd, const RegisterWrite& reg, bool same_sync) {
        const auto address = reg.address & ~3u;
        if (address == 0xb0)
            algorithm = true;
        else if (address == 0xb4)
            pan = true;
        else if (address >= 0x30 && address <= 0x8c) {
            const auto slot = (address >> 2) & 3;
            groups[(address >> 4) - 3] |= 1u << slot;
            if (address >= 0x80 && same_sync && reg.value == 0xff)
                release |= 1u << slot;
            if ((address >> 4) == 4) {
                if (!same_sync)
                    after[slot] = reg.value & 0x7f;
                else if (release == 15)
                    before[slot] = &cmd;
            }
        }
    }

    Command* apply() const {
        if (!algorithm || !pan || std::ranges::find(before, nullptr) != before.end() ||
            !std::ranges::all_of(groups, [](unsigned mask) { return mask == 15; }))
            return nullptr;
        Command* first = nullptr;
        for (size_t i = 0; i < before.size(); ++i) {
            auto& value = std::get<Write>(before[i]->payload).reg.value;
            if ((value & 0x7f) < after[i]) {
                value = (value & 0x80) | after[i];
                if (!first || before[i]->source.order < first->source.order)
                    first = before[i];
            }
        }
        return first;
    }
};

void correct_opna_levels(Decoder& decoder) {
    auto& song = decoder.song;
    // The command vector is complete. Remember only the last TL per operator.
    std::array<std::array<OpnaPatch, 8>, 2> patches{};
    std::array<bool, 2> warned{};
    uint64_t sync = 0;
    for (auto& cmd : song.commands) {
        if (song.loop == cmd.source.order)
            patches = {};
        sync += cmd.wait;
        const auto* write = std::get_if<Write>(&cmd.payload);
        if (!write || write->chip.id != ChipId::ym2608)
            continue;
        const auto instance = write->chip.instance;
        const auto& reg = write->reg;
        if (reg.port == 0 && reg.address == 0x28) {
            auto& patch = patches[instance][reg.value & 7];
            const auto keys = reg.value >> 4;
            if (patch.active && keys == 15 && sync == patch.off + 1) {
                if (auto* first = patch.apply(); first && !warned[instance]) {
                    decoder.warn(first->source.offset, "compatibility: corrected S98 YM2608 patch TL across 1 ms wait");
                    auto& warning = song.warnings.back();
                    warning.source = first->source;
                    warning.chip = write->chip;
                    warned[instance] = true;
                }
            }
            patch = {};
            patch.active = keys == 0;
            patch.off = sync;
        } else if ((reg.address & 3) != 3) {
            auto& patch = patches[instance][reg.port * 4 + (reg.address & 3)];
            if (patch.active && sync - patch.off <= 1)
                patch.record(cmd, reg, sync == patch.off);
        }
    }
}
} // namespace

void Decoder::s98() {
    const auto version = r.u8(3);
    if (version < '0' || version > '9')
        fail(3, "invalid S98 version");
    const bool v1 = version == '1';
    if (!v1 && version != '3')
        fail(3, "unsupported S98 version", ErrorCode::unsupported);
    r.bytes(0, 32);
    if (r.u32(12))
        fail(12, "compressed S98", ErrorCode::unsupported);
    auto& info = song.s98.emplace();
    info.version = version - '0';
    if (v1 && r.u32(8) && r.u32(8) != 1000)
        fail(8, "unsupported S98 V1 timer field", ErrorCode::unsupported);
    info.numerator = r.u32(4) ? r.u32(4) : 10;
    info.denominator = r.u32(8) ? r.u32(8) : 1000;
    const auto rate = uint64_t(info.numerator) * ticks_per_second();
    info.quotient = rate / info.denominator;
    info.remainder = static_cast<uint32_t>(rate % info.denominator);
    info.tag = r.u32(16);
    start = r.u32(20);
    loop = r.u32(24);
    const auto count = v1 ? 0 : r.u32(28);
    if (count > 64)
        fail(28, "too many S98 devices");
    if (start < 32 + count * 16 || start >= r.data.size())
        fail(20, "invalid S98 dump offset");
    end = r.data.size();
    if (v1) {
        if (info.tag && (info.tag < 32 || info.tag >= start))
            fail(16, "invalid S98 V1 title offset");
    } else if (info.tag) {
        if (info.tag <= start || info.tag >= end)
            fail(16, "invalid S98 tag offset");
        end = info.tag;
    }
    if (info.tag && (v1 ? start - info.tag : r.data.size() - end) > limits.gd3)
        fail(16, "S98 tag limit", ErrorCode::overflow);
    r.data = r.data.first(end);
    if (loop && (loop < start || loop >= end))
        fail(24, "invalid S98 loop offset");

    std::array<Slot, 64> slots{};
    std::array<uint8_t, 48> instances{};
    const auto slot_count = count ? count : 1;
    for (unsigned i = 0; i < slot_count; ++i) {
        const size_t at = 32 + 16 * i;
        const auto type = count ? r.u32(at) : 4;
        if (!type)
            continue;
        if (type > std::size(types) && type != 15 && type != 16) {
            if (mode == Mode::strict)
                fail(at, "unknown S98 device", ErrorCode::unsupported);
            warn(at, "ignored unknown S98 device");
            continue;
        }
        const auto id = type == 16 ? ChipId::sn76489 : type == 15 ? ChipId::ay8910 : types[type - 1];
        const auto hz = count ? r.u32(at + 4) : 7987200;
        if (!hz)
            fail(at + 4, "zero S98 clock");
        auto pan = count ? r.u32(at + 8) : 0;
        const unsigned mask = type == 2 ? 255 : id == ChipId::ay8910 ? 63 :
                              (type == 6 || type == 7 || type == 8 || type == 16) ? 3 : 0;
        if (pan & ~mask) {
            if (mode == Mode::strict)
                fail(at + 8, "unsupported S98 PAN", ErrorCode::unsupported);
            warn(at + 8, "ignored unsupported S98 PAN bits");
            pan &= mask;
        }
        const auto index_id = static_cast<size_t>(id);
        const auto instance = instances[index_id]++;
        if (instance >= 2) {
            slots[i].excess = true;
            continue;
        }
        info.pan[index_id * 2 + instance] = static_cast<uint8_t>(pan);
        if (type == 16) {
            song.metadata.feedback = 9;
            song.metadata.shift = 16;
        }
        slots[i].chip = song.chips.size();
        const auto variant = type == 1 ? Variant(VGM_VARIANT_YM2149) : Variant::standard;
        const uint64_t caps = id == ChipId::ym2608 ? VGM_CAP_REG8 | VGM_CAP_PORT
                              : pan && id == ChipId::ay8910 ? VGM_CAP_STEREO_MASK : 0;
        append(song.chips, ChipRequirement{{id, instance}, variant, hz, caps}, at);
    }

    uint32_t phase = 0, loop_phase = 0;
    size_t same = 0;
    for (size_t p = start; p < end;) {
        opcode.reset();
        const auto at = p;
        if (song.commands.size() >= limits.commands || ++same > limits.same_tick)
            fail(at, "S98 command budget", ErrorCode::overflow);
        const auto op = r.u8(p++);
        opcode = op;
        if (at == loop && op != 0xfd) {
            song.loop = song.commands.size();
            loop_phase = phase;
        }
        Command cmd{{at, song.ticks, song.commands.size()}, op};
        if (op < 128) {
            const auto data = r.bytes(p, 2);
            p += 2;
            const unsigned slot = op >> 1;
            if (slot >= slot_count)
                fail(at, "S98 device outside table");
            auto& s = slots[slot];
            if (s.excess && !s.warned_excess) {
                if (mode == Mode::strict)
                    fail(at, "S98 third chip instance", ErrorCode::unsupported);
                warn(at, "ignored writes to excess S98 chip instance");
                s.warned_excess = true;
            }
            if (s.chip != SIZE_MAX) {
                auto& req = song.chips[s.chip];
                const auto id = req.chip.id;
                const bool ports = id == ChipId::ym2612 || id == ChipId::ym2608 || id == ChipId::ymf262;
                const bool sn = id == ChipId::sn76489;
                if ((!ports && (op & 1)) || (sn && data[0] > 1) || (id == ChipId::ay8910 && data[0] > 15)) {
                    if (mode == Mode::strict)
                        fail(at, "invalid S98 port or register");
                    if (!s.warned_invalid)
                        warn(at, "ignored invalid S98 port or register");
                    s.warned_invalid = true;
                } else {
                    RegisterWrite w{ports ? WriteKind::port : WriteKind::reg, op & 1u, data[0], data[1], 8};
                    if (sn && data[0] == 1) {
                        w = {WriteKind::stereo, 6, 0, data[1], 8};
                        req.required_caps |= VGM_CAP_STEREO_MASK;
                    } else {
                        req.required_caps |= VGM_CAP_REG8;
                        if (ports)
                            req.required_caps |= VGM_CAP_PORT;
                    }
                    cmd.payload = Write{req.chip, req.variant, w};
                }
            }
        } else if (op >= 0xfe) {
            cmd.wait = op == 0xff ? 1 : long_wait(r, p);
            const auto delta = info.advance(cmd.wait, phase);
            if (!delta || *delta > UINT64_MAX - song.ticks)
                fail(at, "S98 time overflow", ErrorCode::overflow);
            song.ticks += *delta;
            if (*delta)
                same = 0;
        } else if (op != 0xfd) {
            fail(at, "unknown S98 opcode length", ErrorCode::unsupported);
        }
        append(song.commands, std::move(cmd), at);
        if (op != 0xfd)
            continue;
        opcode.reset();
        if (loop && !song.loop)
            fail(24, "S98 loop is not a command boundary");
        info.end_fraction = phase;
        if (song.loop) {
            song.loop_ticks = song.ticks - song.commands[*song.loop].source.tick;
            info.loop_whole = song.loop_ticks - (phase < loop_phase);
            info.loop_fraction = phase >= loop_phase ? phase - loop_phase :
                                 info.denominator - (loop_phase - phase);
            if (!info.loop_whole)
                fail(24, "S98 loop shorter than one tick",
                     info.loop_fraction ? ErrorCode::unsupported : ErrorCode::invalid_input);
        }
        for (; p < end; ++p) {
            if (!r.u8(p))
                continue;
            if (mode == Mode::strict)
                fail(p, "unexpected data after S98 end");
            warn(p, "ignored data after S98 end");
            break;
        }
        if (info.tag)
            s98_tags();
        if (mode == Mode::compatibility && uint64_t(info.numerator) * 1000 == info.denominator &&
            instances[static_cast<size_t>(ChipId::ym2608)])
            correct_opna_levels(*this);
        return;
    }
    opcode.reset();
    fail(end, "missing S98 end");
}
} // namespace vgm
