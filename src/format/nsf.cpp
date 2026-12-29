// SPDX-License-Identifier: MIT
#include "nsf.hpp"
#include "decoder.hpp"
#include <vgm/player.h>
#include <algorithm>

namespace vgm {
std::optional<uint8_t> NsfImage::read_rom(uint16_t address, const Banks& map) const {
    const auto body = image.bytes().subspan(128);
    if (!banked) {
        if (address < load || size_t(address-load) >= body.size())
            return {};
        return body[address-load];
    }
    if (address < ((devices & 4) ? 0x6000 : 0x8000))
        return {};
    const size_t offset = load & 4095;
    const size_t page = size_t(map[(address >> 12) & 7]) << 12;
    if (page >= body.size() + offset)
        return {};
    const size_t pos = page + (address & 4095);
    if (pos < offset || pos-offset >= body.size())
        return 0;
    return body[pos-offset];
}

Result<NsfImage> probe_nsf(std::span<const uint8_t> data, const Limits& limits) try {
    ByteReader r{data};
    if (r.u32(0) != 0x4d53454e || r.u8(4) != 26)
        fail(0,"invalid NSF signature");
    if (r.u8(5) != 1)
        fail(5,"unsupported NSF version",ErrorCode::unsupported);
    r.bytes(0,128);
    if (data.size() == 128)
        fail(128,"empty NSF program");
    const auto count = r.u8(6), first = r.u8(7);
    if (!count)
        fail(6,"empty NSF song range");
    if (!first || first > count)
        fail(7,"invalid NSF starting song");
    const auto region = r.u8(122), devices = r.u8(123);
    if (region & 0xfc)
        fail(122,"unknown NSF region flags",ErrorCode::unsupported);
    if (devices & 0xc0)
        fail(123,"unknown NSF expansion",ErrorCode::unsupported);
    if (r.u32(124))
        fail(124,"reserved NSF header bytes",ErrorCode::unsupported);
    const bool pal = (region & 1) != 0;
    auto period = r.u16(pal ? 120 : 110);
    if (!period)
        period = pal ? 19997 : 16639;
    const auto load = r.u16(8), init = r.u16(10), play = r.u16(12);
    if (load < ((devices & 4) ? 0x6000 : 0x8000))
        fail(8,"invalid NSF load address");
    NsfImage::Banks banks{};
    std::ranges::copy(r.bytes(112,8),banks.begin());
    const bool banked = banks != NsfImage::Banks{};
    const size_t capacity = banked ? 0x100000-(load & 4095) : 0x10000-load;
    if (data.size()-128 > capacity)
        fail(128+capacity,"NSF program exceeds address space");
    ProgramSpec spec{VGM_PLAYER_FORMAT_NSF,1,0,count-1u,first-1u,count,(devices & 4) ? 34816u : 10240u,{}};
    auto result = ProgramImage::probe(data,spec,limits);
    if (auto* d = std::get_if<Diagnostic>(&result))
        return *d;
    NsfImage n{std::get<ProgramImage>(std::move(result)),load,init,play,period,pal,banked,banks,devices};
    if (!n.read_rom(init,banks))
        fail(10,"unmapped NSF INIT");
    for (size_t i=0; i<n.text.size(); ++i) {
        const auto field = r.bytes(14+32*i,32);
        std::string_view s{reinterpret_cast<const char*>(field.data()),32};
        s = s.substr(0,s.find('\0'));
        if (!decode_text(s,valid_utf8(s),n.text[i]))
            fail(14+32*i,"invalid NSF text encoding");
    }
    return n;
} catch (const Diagnostic& error) {
    return error;
}
}
