// SPDX-License-Identifier: MIT
#include "zmd.hpp"
#include "decoder.hpp"
#include <algorithm>

namespace vgm {
namespace {
unsigned word(ByteReader r, size_t p) {
    auto b = r.bytes(p,2);
    return (unsigned(b[0])<<8) | b[1];
}
unsigned tempo(ByteReader r, size_t p) {
    auto value = word(r,p);
    if (value < 20 || value > 300) fail(p,"invalid ZMD tempo");
    return value;
}

void scan(ZmdImage& m, ZmdTrack& t, ByteReader r, size_t p, size_t& left, size_t& free) {
    auto& list = t.commands;
    // Link unmatched repeats through their temporary target until the matching C2.
    size_t repeat = 0, depth = 0, loop = 0;
    auto device = [&](unsigned channel, size_t at) {
        if (channel == 8) m.pcm = true;
        if (channel > 31) fail(at,"invalid ZMD channel");
        if (channel > 8 && !m.unsupported)
            m.unsupported = Diagnostic{ErrorCode::unsupported,channel > 24 ? "ZMD PCM8" : "ZMD MIDI",
                                       FilePosition{at,0,0},{}};
    };
    device(t.channel == 0x8008 ? 8 : t.channel,p);
    for (;;) {
        const auto at = p;
        charge(left,1,p);
        const auto op = r.u8(p++);
        if (list.size() == list.capacity()) {
            auto n = list.empty() ? 1 : list.size()*2;
            if (n > free/sizeof(ZmdCommand)) fail(at,"ZMD command storage",ErrorCode::overflow);
            free -= (n-list.capacity())*sizeof(ZmdCommand);
            list.reserve(n);
        }
        list.push_back({at,0,op});
        auto& cmd = list.back();
        if (op <= 0x80) {
            auto a = r.bytes(p,2);
            if (!a[0] || a[0] == 255 || !a[1]) fail(at,"invalid ZMD step or gate");
            p += 2;
            continue;
        }
        switch (op) {
        case 0x83: case 0xb0: case 0xb1: case 0xb2: case 0xb3: break;
        case 0x91: tempo(r,p); p += 2; break;
        case 0xe6: cmd.depth = int16_t(word(r,p)); p += 2; break;
        case 0x98: r.bytes(p,2); p += 2; break;
        case 0xd1: case 0xd6: case 0xe8: r.bytes(p,4); p += 4; break;
        case 0xe0:
            r.bytes(p,11);
            if (r.u8(p)>127 || !word(r,p+1) || word(r,p+1)>32767 || !word(r,p+3))
                fail(at,"invalid ZMD portamento");
            p += 11;
            break;
        case 0xa0: {
            auto id = r.u8(p++);
            if (!id || id > 200) fail(at,"invalid ZMD instrument");
            break;
        }
        case 0xa3: device(r.u8(p++),at); break;
        case 0xaf:
            if (r.u8(p++) >= m.tracks.size()) fail(at,"invalid ZMD sync destination");
            break;
        case 0xaa: case 0xab: case 0xb6: {
            auto v = r.u8(p++);
            if (v>127 || (!v && op!=0xb6)) fail(at,"invalid ZMD volume");
            break;
        }
        case 0xa9: case 0xc7: r.u8(p++); break;
        case 0xc0: {
            if (repeat) fail(at,"ZMD loop inside repeat",ErrorCode::unsupported);
            auto action = r.u8(p++);
            if (action == 9 && !loop) loop = list.size();
            else if (action == 10 && loop) {
                cmd.target = loop;
                loop = 0;
            } else fail(at,"unsupported ZMD control",ErrorCode::unsupported);
            break;
        }
        case 0xc1:
            if (r.u8(p++) != 0xcf || !r.u8(p++)) fail(at,"invalid ZMD repeat");
            cmd.target = repeat;
            repeat = list.size();
            t.depth = std::max(t.depth,++depth);
            break;
        case 0xc4: {
            auto forward = word(r,p);
            p += 2;
            if (!repeat || !forward || forward >= r.data.size()-p)
                fail(at,"invalid ZMD repeat exit");
            cmd.target = repeat-1;
            break;
        }
        case 0xc2: {
            auto back = word(r,p);
            p += 2;
            if (!repeat || p-list[repeat-1].offset-1 != back) fail(at,"invalid ZMD repeat target");
            cmd.target = repeat;
            auto& start = list[repeat-1];
            repeat = start.target;
            start.target = list.size();
            --depth;
            break;
        }
        case 0xff:
            if (repeat || loop) fail(at,"unclosed ZMD repeat");
            for (auto& c : list) {
                if (c.op != 0xc4) continue;
                c.target = list[c.target].target;
                if (list[c.target].offset != c.offset+3+word(r,c.offset+1))
                    fail(c.offset,"invalid ZMD repeat exit");
            }
            return;
        default: fail(at,"unsupported ZMD opcode",ErrorCode::unsupported);
        }
    }
}
}

Result<ZmdImage> probe_zmd2(std::span<const uint8_t> data, const Limits& limits) try {
    if (data.size() > std::min({limits.input,limits.decoded,limits.memory}))
        fail(0,"ZMD input limit",ErrorCode::overflow);
    ByteReader r{data};
    constexpr uint8_t magic[]{16,'Z','m','u','S','i','C',32};
    if (!std::ranges::equal(r.bytes(0,8),magic)) fail(0,"invalid ZMD2 header");
    size_t p = 8, left = limits.commands, free = limits.memory-data.size();
    charge(free,sizeof(ZmdImage),0);
    std::string bank;
    std::array<size_t,201> voices{};
    unsigned initial = 120;
    for (;;) {
        charge(left,1,p);
        auto op = r.u8(p++);
        if (op == 255) break;
        if (op == 0x7e) continue;
        if (op == 0x7f || op == 0x63) {
            auto start = p;
            while (r.u8(p)) ++p;
            if (p-start > limits.gd3 || p-start > free/6) fail(start,"ZMD text limit",ErrorCode::overflow);
            if (op == 0x63) {
                std::string_view raw(reinterpret_cast<const char*>(data.data()+start),p-start);
                if (!bank.empty() || raw.empty() || !decode_text(raw,false,bank))
                    fail(start,"invalid ZPD name");
                charge(free,bank.size()*2,start);
            }
            ++p;
        } else if (op == 4 || op == 0x1b) {
            auto id = r.u8(p++);
            if (!id || id > 200) fail(p-1,"invalid ZMD instrument");
            voices[id] = p;
            r.bytes(p,55);
            p += 55;
        } else if (op == 5) {
            initial = tempo(r,p);
            p += 2;
        } else fail(p-1,"unsupported ZMD common command",ErrorCode::unsupported);
    }
    if ((p&1) && r.u8(p++) != 255) fail(p-1,"invalid ZMD alignment");
    auto count = word(r,p);
    if (!count || count > 80) fail(p,"invalid ZMD track count");
    p += 2;
    r.bytes(p,count*6);
    charge(free,count*sizeof(ZmdTrack),p);
    ProgramSpec spec{11,0x20,0,0,0,1,0,{},sizeof(ZmdImage)};
    if (!bank.empty()) spec.resources.push_back(bank);
    auto image = ProgramImage::probe(data,spec,limits);
    if (auto d = std::get_if<Diagnostic>(&image)) return *d;
    ZmdImage m{std::get<ProgramImage>(std::move(image)),initial,voices};
    m.tracks.resize(count);
    std::array<size_t,80> starts{};
    for (unsigned i=0; i<count; ++i) {
        auto pos = p+i*6;
        size_t delta = (word(r,pos)<<16) | word(r,pos+2);
        if (delta < (count-i)*6-4 || delta >= data.size()-pos-4) fail(pos,"invalid ZMD track offset");
        starts[i] = pos+4+delta;
        m.tracks[i].channel = uint16_t(word(r,pos+4));
    }
    for (unsigned i=0; i<count; ++i) {
        auto end = data.size();
        for (auto start : starts) if (start > starts[i]) end = std::min(end,start);
        scan(m,m.tracks[i],ByteReader{data.first(end)},starts[i],left,free);
    }
    return m;
} catch (const Diagnostic& d) { return d; }
}
