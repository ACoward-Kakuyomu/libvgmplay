// SPDX-License-Identifier: MIT
#include "kss.hpp"
#include "decoder.hpp"
#include <vgm/player.h>
#include <cmath>

namespace vgm {
namespace {
void read_info(ByteReader r, size_t end, KssImage& k, size_t budget) try {
    auto offset = r.u32(16);
    if (!offset || offset == r.data.size() - k.body) {
        if (end != r.data.size())
            k.warnings.push_back({ErrorCode::invalid_input, "ignoring trailing KSS data", FilePosition{end,0,0}, {}});
        return;
    }
    if (offset < end - k.body || offset > r.data.size() - k.body)
        fail(16, "invalid KSSX INFO offset");
    const auto start = k.body + offset;
    r.bytes(start,16);
    if (r.u32(start) != 0x4f464e49)
        fail(start, "missing KSSX INFO signature");
    const auto count = r.u16(start+8);
    if (count > 256)
        fail(start+8, "too many KSSX INFO entries");
    size_t at = start + 16;
    for (unsigned i = 0; i < count; ++i) {
        r.bytes(at,10);
        auto id = r.u8(at);
        if (id < k.image.first || id > k.image.last || k.songs.contains(id))
            fail(at, "invalid or duplicate KSSX song");
        auto& song = k.songs[id];
        song.type = r.u8(at+1);
        if (auto t = r.u32(at+2); t != UINT32_MAX)
            song.duration = t;
        if (auto t = r.u32(at+6); t != UINT32_MAX)
            song.fade = t;
        at += 10;
        auto rest = r.data.subspan(at);
        std::string_view text(reinterpret_cast<const char*>(rest.data()), rest.size());
        auto n = text.find('\0');
        if (n == text.npos || n > 4096 + 3)
            fail(at, "unterminated or oversized KSSX title");
        text = text.substr(0,n);
        bool utf8 = text.starts_with("\xef\xbb\xbf");
        if (utf8)
            text.remove_prefix(3);
        if (!decode_text(text,utf8,song.title) || song.title.size() > 4096)
            fail(at, "invalid or oversized KSSX title");
        if (song.title.size() > budget - k.title_bytes)
            fail(at, "KSSX title limit", ErrorCode::overflow);
        k.title_bytes += song.title.size();
        at += n+1;
    }
    if (start != end || at != r.data.size())
        k.warnings.push_back({ErrorCode::invalid_input, "uninterpreted data around KSSX INFO",
                              FilePosition{start != end ? end : at,0,0}, {}});
} catch (Diagnostic& d) {
    k.songs.clear();
    k.title_bytes = 0;
    d.message = "ignored KSSX INFO: " + d.message;
    k.warnings.push_back(std::move(d));
}
} // namespace

Result<KssImage> probe_kss(std::span<const uint8_t> bytes, Mode mode, const Limits& limits) try {
    ByteReader r{bytes};
    const auto magic = r.u32(0);
    const bool extended = magic == 0x5853534b; // KSSX
    if (!extended && magic != 0x4343534b) // KSCC
        fail(0, "invalid KSS signature");
    const auto load = r.u16(4), length = r.u16(6), init = r.u16(8), play = r.u16(10);
    const auto first = r.u8(12), mapper = r.u8(13), extra = r.u8(14), flags = r.u8(15);
    if (load + length > 65536)
        fail(6, "KSS load crosses end of RAM");
    const auto banks = uint8_t(mapper & 127);
    const bool small = (mapper & 128) != 0;
    if (first + banks > 256)
        fail(13, "KSS bank number overflow");
    if (extra && (!extended || extra != 16))
        fail(14, "invalid KSS extension size");
    const size_t body = 16 + extra;
    r.bytes(16, extra);
    ProgramSpec spec{VGM_PLAYER_FORMAT_KSS, 0, 0, 255, 0, {}, 65536, {}};
    std::map<ChipKey, double> gains;
    if (extra) {
        if (r.u32(20))
            fail(20, "nonzero KSSX reserved field");
        spec.initial = spec.first = r.u16(24);
        spec.last = r.u16(26);
        if (spec.first > spec.last)
            fail(24, "reversed KSSX song range");
        if (spec.last > 255)
            fail(26, "KSSX song exceeds accumulator", ErrorCode::unsupported);
        spec.count = spec.last - spec.first + 1;
        gains[{ChipId::ay8910, 0}] = std::exp2(static_cast<int8_t>(r.u8(28)) / 16.);
        gains[{ChipId::ym2413, 0}] = std::exp2(static_cast<int8_t>(r.u8(30)) / 16.);
        gains[{ChipId::scc, 0}] = std::exp2(static_cast<int8_t>(r.u8(29)) / 16.);
    }
    const size_t block = small ? 8192 : 16384;
    const size_t bank_bytes = banks * block;
    if (bank_bytes > limits.banks)
        fail(13, "KSS bank limit", ErrorCode::overflow);
    const size_t end = body + length + bank_bytes;
    if (bytes.size() < end) {
        const auto missing = end - bytes.size();
        if (extended || mode == Mode::strict || (banks && missing >= block))
            fail(bytes.size(), "truncated KSS data");
        // One validity byte for each absent RAM byte. Bank ROM stays immutable.
        if (!banks)
            spec.ram += missing;
    }
    if (flags & 2)
        fail(15, "unsupported KSS SEGA mode", ErrorCode::unsupported);
    if (flags & ~(extended ? 0x45 : 0x05))
        fail(15, "unsupported KSS device flags", ErrorCode::unsupported);

    auto image = ProgramImage::probe(bytes, spec, limits);
    if (auto* d = std::get_if<Diagnostic>(&image))
        return *d;
    KssImage k{std::get<ProgramImage>(std::move(image)), load, length, init, play, first, banks,
               small, bool(flags & 4), bool(flags & 1), flags & 64 ? 50u : 60u, std::move(gains), body, {}};
    if (extra) {
        // ProgramImage::probe has already reserved the guest RAM and the input.
        read_info(r,end,k,std::min(limits.gd3, limits.memory - spec.ram - bytes.size()));
    } else if (bytes.size() != end) {
        bool short_file = bytes.size() < end;
        k.warnings.push_back({ErrorCode::invalid_input,
            short_file ? "missing KSS tail; reads of unsupplied bytes will fail" : "ignoring trailing KSS data",
            FilePosition{short_file ? bytes.size() : end, 0, 0}, {}});
    }
    return k;
} catch (const Diagnostic& error) {
    return error;
}
}
