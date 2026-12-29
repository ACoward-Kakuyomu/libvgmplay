// SPDX-License-Identifier: MIT
#include "decoder.hpp"
#include <algorithm>

namespace vgm {
ChipRequirement& Decoder::require(ChipKey key, uint64_t caps, size_t at) {
    auto id = static_cast<unsigned>(key.id);
    if (key.instance && (key.id == ChipId::rf5c68 || key.id == ChipId::rf5c164 ||
                         key.id == ChipId::pwm || key.id == ChipId::qsound)) {
        if (mode == Mode::strict)
            fail(at, "second instance of single chip");
        warn(at, "unsupported second instance of single chip");
    }
    auto& slot = index[id * 2 + key.instance];
    if (!slot) {
        uint32_t hz = 0;
        if (old_fm && id >= 1 && id <= 3) {
            bool conflict = (old_fm > 5000000 && id != 2) || (old_fm < 5000000 && id == 2);
            for (auto& c : song.chips)
                if (c.chip.id != ChipId::sn76489 && c.chip.id != key.id)
                    conflict = true;
            if (conflict) {
                if (mode == Mode::strict)
                    fail(at, "legacy FM clock conflicts with opcode");
                warn(at, "using shared FM clock despite conflicting opcode");
            }
            hz = old_fm;
        } else
            warn(at, "command targets undeclared chip or clock");
        append(song.chips, ChipRequirement{key, variants[id], hz, 0}, at);
        slot = song.chips.size();
    }
    auto& c = song.chips[slot - 1];
    c.required_caps |= caps;
    return c;
}

void Decoder::extra(size_t p) {
    ByteReader h{r.bytes(0, start)};
    auto size = h.u32(p);
    if (size < 4 || size % 4)
        fail(p, "invalid extra header size");
    h.bytes(p, size);
    size_t first = 0, last = 0;
    bool shared_volume = false;
    for (unsigned field : {4u, 8u}) {
        if (size <= field || !h.u32(p + field))
            continue;
        size_t table = h.relative(p + field);
        if (table < p + size)
            fail(p + field, "overlapping extra header");
        auto n = h.u8(table);
        // Some writers also point the unused second-clock field at the volume table.
        // Resolve this before checking the longer, five-byte clock entries.
        if (field == 4 && mode == Mode::compatibility && size >= 12 && n &&
            h.relative(p + 8) == table &&
            std::ranges::none_of(song.chips, [](const auto& c) { return c.chip.instance == 1; })) {
            shared_volume = true;
            continue;
        }
        size_t stride = field == 4 ? 5 : 4;
        size_t finish = table + 1 + n * stride;
        h.bytes(table + 1, n * stride);
        if (table < last && finish > first)
            fail(table, "overlapping extra tables");
        first = table;
        last = finish;
        for (size_t q = table + 1; q < finish; q += stride) {
            auto tag = h.u8(q);
            unsigned id = tag & 127;
            if (id >= chip_count())
                fail(q, "unknown extra chip");
            if (field == 4) {
                auto slot = index[2 * id + 1];
                if (tag >= 128 || !slot || !h.u32(q + 1))
                    fail(q, "missing dual chip or second clock");
                song.chips[slot - 1].clock_hz = h.u32(q + 1);
                if (id == unsigned(ChipId::multi_pcm))
                    second_multi_pcm_clock_at = q + 1;
                if (id == unsigned(ChipId::k054539))
                    second_k054539_clock_at = q + 1;
            } else {
                if (shared_volume && (h.u8(q + 1) != 0 || !index[2 * id]))
                    fail(q, "invalid volume target in shared extra table");
                if (h.u8(q + 1) & 0xfe) {
                    if (mode == Mode::strict)
                        fail(q + 1, "reserved extra volume flags");
                    warn(q + 1, "ignored reserved extra volume flags");
                }
                auto vol = h.u16(q + 2);
                append(song.metadata.volumes,
                       Volume{{ChipId(id), uint8_t(h.u8(q + 1) & 1)},
                              tag >= 128,
                              vol >= 32768,
                              uint16_t(vol & 32767),
                              q},
                       q);
            }
        }
    }
    if (shared_volume)
        warn(p + 4, "ignoring second clock offset shared with volume table (no dual chip)");
}

bool valid_utf8(std::string_view bytes) {
    for (size_t i = 0; i < bytes.size();) {
        unsigned a = uint8_t(bytes[i++]);
        if (a < 128)
            continue;
        if (a < 0xc2 || a > 0xf4)
            return false;
        unsigned n = a < 0xe0 ? 1 : a < 0xf0 ? 2 : 3;
        unsigned cp = a & (63u >> n);
        if (bytes.size() - i < n)
            return false;
        for (unsigned k = 0; k < n; ++k) {
            unsigned b = uint8_t(bytes[i++]);
            if ((b & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (b & 63);
        }
        if ((n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff)
            return false;
    }
    return true;
}

void append_utf8(std::string& field, uint32_t cp) {
    auto emit = [&](unsigned v) { field.push_back(static_cast<char>(v)); };
    if (cp < 128)
        emit(cp);
    else {
        if (cp < 2048)
            emit(192 | (cp >> 6));
        else {
            if (cp < 65536)
                emit(224 | (cp >> 12));
            else {
                emit(240 | (cp >> 18));
                emit(128 | ((cp >> 12) & 63));
            }
            emit(128 | ((cp >> 6) & 63));
        }
        emit(128 | (cp & 63));
    }
}

void Decoder::gd3(size_t p) {
    if (r.u32(p) != 0x20336447)
        fail(p, "invalid GD3 signature");
    if (r.u32(p + 4) != 0x100)
        fail(p + 4, "unsupported GD3 version", ErrorCode::unsupported);
    auto n = r.u32(p + 8);
    if (n > limits.gd3)
        fail(p + 8, "GD3 limit", ErrorCode::overflow);
    if (n % 2)
        fail(p + 8, "odd GD3 length");
    p += 12;
    r.bytes(p, n);
    if (n > budget / 4)
        fail(p, "GD3 memory limit", ErrorCode::overflow);
    charge(budget, size_t(n) * 4, p);
    size_t stop = p + n;
    for (auto& field : song.metadata.gd3) {
        while (true) {
            if (p >= stop)
                fail(p, "missing GD3 terminator");
            uint32_t cp = r.u16(p);
            p += 2;
            if (!cp)
                break;
            if (cp >= 0xd800 && cp <= 0xdfff) {
                if (cp >= 0xdc00 || p == stop || (r.u16(p) & 0xfc00) != 0xdc00)
                    fail(p - 2, "invalid UTF-16 surrogate");
                cp = 65536 + ((cp - 0xd800) << 10) + (r.u16(p) & 1023);
                p += 2;
            }
            append_utf8(field, cp);
        }
    }
    if (stop != r.data.size())
        warn(stop, "padding after GD3");
    if (p != stop) {
        if (mode == Mode::strict)
            fail(p, "unexpected GD3 fields");
        for (auto q = p; q < stop; q += 2)
            if (r.u16(q))
                fail(q, "unexpected GD3 fields");
        warn(p, "ignored trailing GD3 zero padding");
    }
}

void Decoder::header() {
    r.bytes(0, 64);
    auto& m = song.metadata;
    auto v = m.version = r.u32(8);
    switch (v) {
    case 0x100:
    case 0x101:
    case 0x110:
    case 0x150:
    case 0x151:
    case 0x160:
    case 0x161:
    case 0x170:
    case 0x171:
    case 0x172:
        break;
    default:
        fail(8, "unsupported VGM version", ErrorCode::unsupported);
    }
    if (uint64_t(r.u32(4)) + 4 != r.data.size())
        warn(4, "EOF differs from input size");
    start = v < 0x150 ? 64 : r.relative(52);
    if (start < 64 || start >= r.data.size())
        fail(52, "invalid data offset");
    end = r.data.size();
    if (r.u32(20)) {
        end = r.relative(20);
        if (end <= start)
            fail(20, "GD3 overlaps header or stream");
        gd3(end);
    }
    if (r.u32(28))
        loop = r.relative(28);
    m.declared_ticks = r.u32(24);
    m.declared_loop = r.u32(32);
    if (v >= 0x101)
        m.rate = r.u32(36);
    m.feedback = v < 0x110 ? 9 : r.u16(40);
    m.shift = v < 0x110 ? 16 : r.u8(42);
    size_t ext = 0;
    if (v >= 0x170 && start >= 192 && r.u32(188)) {
        ext = r.relative(188);
        if (ext < 192 || ext >= start)
            fail(188, "extra header outside header");
    }
    // Bytes shared with extra header or event data read as zero.
    std::array<uint8_t, 0x100> fields{};
    std::copy_n(r.data.begin(), std::min(fields.size(), ext ? ext : start), fields.begin());
    ByteReader h{fields};
    if (v >= 0x150)
        m.volume_modifier = h.u8(124);
    // Some 1.50 logs already carry the complete PSSJ-3 tuple.
    if (v >= 0x151 || (v == 0x150 && h.u32(40) == 0x05100022))
        m.sn_flags = h.u8(43);
    if (v >= 0x151) {
        m.sega_interface = h.u32(60);
        m.ay_type = h.u8(120);
        m.ay_flags = h.u8(121);
        m.ym2203_flags = h.u8(122);
        m.ym2608_flags = h.u8(123);
        m.loop_modifier = h.u8(127);
    }
    if (v >= 0x160)
        m.loop_base = h.u8(126);
    if (v >= 0x161) {
        m.oki_flags = h.u8(148);
        m.k054539_flags = h.u8(149);
        m.c140_type = h.u8(150);
    }
    if (v >= 0x171) {
        m.es5503_channels = h.u8(212);
        m.es5506_channels = h.u8(213);
        m.c352_divider = h.u8(214);
    }
    if (v >= 0x172)
        m.msm5205_flags = h.u8(0xd7);
    constexpr unsigned offsets[]{0xc,  0x10, 0x2c, 0x30, 0x38, 0x40, 0x44, 0x48, 0x4c, 0x50, 0x54,
                                 0x58, 0x5c, 0x60, 0x64, 0x68, 0x6c, 0x70, 0x74, 0x80, 0x84, 0x88,
                                 0x8c, 0x90, 0x98, 0x9c, 0xa0, 0xa4, 0xa8, 0xac, 0xb0, 0xb4, 0xb8,
                                 0xc0, 0xc4, 0xc8, 0xcc, 0xd0, 0xd8, 0xdc, 0xe0,
                                 0xe4, 0xe8, 0xec, 0xf0, 0xf4, 0xf8, 0xfc};
    static_assert(std::size(offsets) == std::tuple_size_v<decltype(m.clocks)>);
    for (unsigned i = 0; i < chip_count(); i++) {
        if (v < (i < 2 ? 0x100u : i < 4 ? 0x110u : i < 19 ? 0x151u : i < 32 ? 0x161u : 0x171u))
            break;
        auto raw = m.clocks[i] = h.u32(offsets[i]);
        if (!raw)
            continue;
        if (i == 1 && v < 0x110) {
            old_fm = raw;
            continue;
        }
        bool dual = v >= 0x151 && i != 5 && i != 16 && i != 17 && i != 31;
        bool flag = v >= 0x151 && (i <= 3 || i == 8 || i == 9 || i == 20 || i == 22 || i == 24 || i == 25 ||
                                   i == 37 || i == 39 || i == VGM_CHIP_MSM5205);
        bool second = dual && (raw & 0x40000000);
        auto hz = raw & ~((dual ? 0x40000000u : 0u) | (flag ? 0x80000000u : 0u));
        if (!hz) {
            if (mode == Mode::strict)
                fail(offsets[i], "zero chip clock");
            warn(offsets[i], "zero chip clock");
        }
        if (flag && (raw >> 31) && i != 9 && i != 24 && i != 39 && (i != 0 || second))
            variants[i] = i == VGM_CHIP_SN76489 ? Variant(VGM_VARIANT_T6W28) : Variant::alternate;
        if (i == 18)
            variants[i] = m.ay_type == 0      ? Variant::standard
                          : m.ay_type == 0x10 ? Variant(VGM_VARIANT_YM2149)
                                              : Variant(0x100u + m.ay_type);
        if (i == 28)
            variants[i] = Variant(m.c140_type);
        for (uint8_t j = 0; j <= (second ? 1 : 0); j++) {
            append(song.chips, ChipRequirement{{ChipId(i), j}, variants[i], hz, 0}, offsets[i]);
            index[2 * i + j] = song.chips.size();
        }
    }
    if (ext)
        extra(ext);
    for (auto& req : song.chips) {
        // VGM's conventional QSound clock represents a 60 MHz DSP.
        if (req.chip.id == ChipId::qsound && req.clock_hz == 4000000)
            req.clock_hz *= 15;
    }
    if (mode == Mode::compatibility) {
        for (auto& req : song.chips) {
            // apply after second-chip overrides, once per clock field.
            if (req.chip.id == ChipId::multi_pcm && req.clock_hz == 8000000) {
                req.clock_hz = 10000000;
                if (auto at = req.chip.instance ? second_multi_pcm_clock_at : 0x88)
                    warn(at,
                         "MultiPCM: using 10000000 Hz instead of 8000000 Hz in compatibility mode");
            }
            if (req.chip.id == ChipId::k054539 && req.clock_hz == 48000) {
                req.clock_hz *= 384;
                if (auto at = req.chip.instance ? second_k054539_clock_at : 0xa0)
                    warn(at, "K054539: treating 48000 as output rate; using 18432000 Hz input clock");
            }
        }
    }
    r.data = r.data.first(end);
}

std::optional<uint64_t> S98Info::advance(uint32_t count, uint32_t& phase) const {
    const uint64_t x = uint64_t(count) * remainder + phase;
    const auto carry = x / denominator;
    if (count && quotient > (UINT64_MAX - carry) / count)
        return {};
    phase = static_cast<uint32_t>(x % denominator);
    return count * quotient + carry;
}

static Result<Song> decode(std::span<const uint8_t> input, Mode mode, const Limits& limits, bool allow_s98) {
    Decoder d{{}, {}, mode, limits, limits.memory, limits.banks};
    try {
        d.song.mode = mode;
        d.song.bytes = unpack(input, limits, allow_s98);
        charge(d.budget, input.size(), 0);
        charge(d.budget, d.song.bytes.capacity(), 0);
        d.song.same_tick_limit = limits.same_tick;
        d.song.stream_write_limit = limits.stream_writes;
        d.r.data = d.song.bytes;
        if (d.r.u8(0) == 'S') {
#ifdef VGM_DISABLE_S98
            fail(0, "S98 disabled", ErrorCode::unsupported);
#else
            d.s98();
#endif
        } else {
            d.header();
            d.commands();
        }
        return std::move(d.song);
    } catch (Diagnostic& error) {
        error.opcode = d.opcode;
        error.source->tick = d.song.ticks;
        error.source->order = d.song.commands.size();
        return error;
    }
}
Result<Song> probe(std::span<const uint8_t> input, Mode mode, const Limits& limits) {
    return decode(input, mode, limits, false);
}
Result<Song> probe_input(std::span<const uint8_t> input, Mode mode, const Limits& limits) {
    return decode(input, mode, limits, true);
}
} // namespace vgm
