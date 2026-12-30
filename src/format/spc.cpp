// SPDX-License-Identifier: MIT
#include "spc.hpp"
#include "decoder.hpp"
#include <vgm/player.h>
#include <algorithm>
#include <bit>

namespace vgm {
SpcState SpcImage::restore() const {
    ByteReader r{image.bytes()};
    const auto ram = r.bytes(0x100, 65536);
    SpcState state{r.u16(0x25), r.u8(0x27), r.u8(0x28), r.u8(0x29), r.u8(0x2a), r.u8(0x2b),
                   {ram.begin(), ram.end()}, {}};
    if (state.ram[0xf1] & 0x80)
        std::ranges::copy(r.bytes(0x101c0, 64), state.ram.begin() + 0xffc0);
    std::ranges::copy(r.bytes(0x10100, 128), state.dsp.begin());
    return state;
}

namespace {
constexpr size_t base_size = 0x10200;
std::string text(ByteReader r, size_t at, size_t length) {
    auto field = r.bytes(at, length);
    std::string_view bytes(reinterpret_cast<const char*>(field.data()), length);
    bytes = bytes.substr(0, bytes.find('\0'));
    std::string result;
    if (!decode_text(bytes, valid_utf8(bytes), result))
        fail(at, "invalid SPC text");
    return result;
}

SpcTags id666(ByteReader r, std::vector<Diagnostic>& warnings) {
    SpcTags t;
    t.title = text(r, 0x2e, 32);
    t.game = text(r, 0x4e, 32);
    t.dumper = text(r, 0x6e, 16);
    t.comment = text(r, 0x7e, 32);
    auto decimal = [](std::span<const uint8_t> field, std::optional<uint64_t>& value) {
        bool padding = false;
        for (auto b : field) {
            if (b == ' ' && !value)
                continue;
            if (!b || b == ' ')
                padding = true;
            else if (padding || b < '0' || b > '9')
                return false;
            else
                value = value.value_or(0) * 10 + (b - '0');
        }
        return true;
    };
    const auto date = r.bytes(0x9e, 11);
    const bool text_date = std::ranges::all_of(date, [](uint8_t b) {
        return !b || b == ' ' || b == '/' || b == '-' || (b >= '0' && b <= '9');
    });
    const bool blank = !r.u24(0xa9) && !r.u32(0xac);
    const bool binary_artist = blank && r.u8(0xb0) && r.u8(0xb0) != ' ';
    const bool ascii = text_date && !binary_artist && decimal(r.bytes(0xa9, 3), t.duration) &&
                       decimal(r.bytes(0xac, 5), t.fade);
    if (ascii) {
        if (t.duration)
            *t.duration *= 1000;
        if (!blank && !r.u32(0x9e) && r.u24(0xa9) <= 999 && r.u32(0xac) <= 99999 && !r.u8(0xb0))
            warnings.push_back({ErrorCode::invalid_input, "ambiguous ID666 time, using text",
                                FilePosition{0xa9, 0, 0}, {}});
    } else {
        t.duration = uint64_t(r.u24(0xa9)) * 1000;
        t.fade = r.u32(0xac);
    }
    t.artist = text(r, ascii ? 0xb1 : 0xb0, 32);
    if (r.u8(ascii ? 0xd1 : 0xd0))
        warnings.push_back({ErrorCode::unsupported, "ignored ID666 mute setting",
                            FilePosition{size_t(ascii ? 0xd1 : 0xd0), 0, 0}, {}});
    return t;
}

void xid6(ByteReader r, SpcImage& s) {
    if (r.data.size() - base_size < 8 || r.u32(base_size) != 0x36646978 ||
        r.u32(base_size + 4) != r.data.size() - base_size - 8)
        fail(base_size, "invalid xid6 chunk");
    auto t = s.tags;
    std::optional<int64_t> intro, loop;
    int64_t end = 0;
    bool ignored = false;
    auto ms = [](int64_t ticks) { return uint64_t(ticks + 32) / 64; };
    for (size_t p = base_size + 8; p < r.data.size();) {
        const auto id = r.u8(p), type = r.u8(p + 1);
        const auto field = r.u16(p + 2);
        const size_t bytes = type ? field : 0;
        const size_t padded = (bytes + 3) & ~size_t{3};
        if (padded > r.data.size() - p - 4)
            throw Diagnostic{ErrorCode::invalid_input, "item length " + std::to_string(bytes) +
                " exceeds remaining " + std::to_string(r.data.size() - p - 4) + " bytes including padding",
                FilePosition{p, 0, 0}, {}};
        const auto data = r.data.subspan(p + 4, padded);
        if (std::ranges::any_of(data.subspan(bytes), [](auto b) { return b != 0; }))
            fail(p, "invalid xid6 padding");
        if ((type == 4 && bytes != 4) ||
            (type == 1 && (!bytes || bytes > 256 || data[bytes - 1])))
            fail(p, "invalid xid6 field");
        if ((id >= 1 && id <= 4) || id == 7 || id == 0x10 || id == 0x13) {
            if (type != 1)
                fail(p, "invalid xid6 string");
            auto value = text(r, p + 4, bytes);
            if (!value.empty()) {
                switch (id) {
                case 1: t.title = std::move(value); break;
                case 2: t.game = std::move(value); break;
                case 3: t.artist = std::move(value); break;
                case 4: t.dumper = std::move(value); break;
                case 7: t.comment = std::move(value); break;
                }
            }
        } else if (id >= 0x30 && id <= 0x33) {
            if (type != 4)
                fail(p, "invalid xid6 time");
            const int64_t ticks = std::bit_cast<int32_t>(r.u32(p + 4));
            if (ticks > 383999999 || ticks < (id == 0x32 ? -383999999 : 0))
                fail(p, "xid6 time out of range");
            switch (id) {
            case 0x30: intro = ticks; t.intro = ms(ticks); break;
            case 0x31: loop = ticks; t.loop = ms(ticks); break;
            case 0x32: end = ticks; break;
            case 0x33: t.fade = ms(ticks); break;
            }
        } else if (id >= 0x34 && id <= 0x36) {
            if (type || field > 255)
                fail(p, "invalid xid6 playback field");
            if (id == 0x35)
                t.repeat = field;
            else if (field)
                ignored = true;
        }
        p += 4 + padded;
    }
    const bool fill_missing = !intro && !t.duration && loop.value_or(0) > 0 && t.repeat.value_or(0) > 0;
    if (fill_missing || (intro && (!loop.value_or(0) || t.repeat))) {
        // Each term is bounded by 383999999 ticks and repeat by 255.
        const auto total = intro.value_or(0) + loop.value_or(0) * t.repeat.value_or(0) + end;
        if (total < 0)
            fail(base_size, "negative xid6 duration");
        t.duration = ms(total);
    }
    if (ignored)
        s.warnings.push_back({ErrorCode::unsupported, "ignored xid6 mute or mixing level",
                              FilePosition{base_size, 0, 0}, {}});
    s.tags = std::move(t);
}
}

Result<SpcImage> probe_spc(std::span<const uint8_t> data, Mode mode, const Limits& limits) try {
    ByteReader r{data};
    r.bytes(0, base_size);
    if (std::string_view(reinterpret_cast<const char*>(data.data()), 33) !=
        "SNES-SPC700 Sound File Data v0.30" || r.u8(0x24) != 30)
        fail(0, "unsupported SPC version", ErrorCode::unsupported);
    if (r.u16(0x21) != 0x1a1a || (r.u8(0x23) != 26 && r.u8(0x23) != 27))
        fail(0x21, "invalid SPC header");
    auto result = ProgramImage::probe(data, {VGM_PLAYER_FORMAT_SPC, 30, 0, 0, 0, 1, 65536, {}}, limits);
    if (auto* d = std::get_if<Diagnostic>(&result))
        return *d;
    SpcImage s{std::get<ProgramImage>(std::move(result))};
    if (r.u8(0x23) == 26) {
        try {
            s.tags = id666(r, s.warnings);
        } catch (Diagnostic& d) {
            if (mode == Mode::strict)
                return d;
            s.warnings.push_back(std::move(d));
        }
    }
    if (data.size() > base_size) {
        if (data.size() - base_size > limits.gd3)
            fail(base_size, "SPC tag limit", ErrorCode::overflow);
        try {
            xid6(r, s);
        } catch (Diagnostic& d) {
            d.message = (mode == Mode::strict ? "xid6: " : "ignored xid6: ") + d.message;
            if (mode == Mode::strict)
                return d;
            s.warnings.push_back(std::move(d));
        }
    }
    return s;
} catch (const Diagnostic& d) {
    return d;
}
}
