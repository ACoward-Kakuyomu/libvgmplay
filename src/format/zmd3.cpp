// SPDX-License-Identifier: MIT
#include "zmd3.hpp"
#include "decoder.hpp"
#include <algorithm>

namespace vgm {
namespace {
struct Reader : ByteReader {
    unsigned word(size_t p) const {
        auto b=bytes(p,2);
        return (unsigned(b[0])<<8)|b[1];
    }
    uint32_t wide(size_t p) const {
        return (uint32_t(word(p))<<16)|word(p+2);
    }
    size_t ref(size_t p) const {
        auto d=wide(p);
        if (!d) return 0;
        if (d>=data.size()-p-4) fail(p,"invalid ZMD3 offset");
        return p+4+d;
    }
};

void controls(Reader r, size_t p, std::vector<Zmd3Track>& tracks, size_t& budget) {
    while (r.u8(p)!=255) {
        charge(budget,1,p);
        auto op=r.word(p);
        if (op!=0 && op!=4 && op!=8) fail(p,"unsupported ZMD3 control",ErrorCode::unsupported);
        p+=2;
        bool all=r.word(p)==65535;
        if (all) {
            charge(budget,tracks.size(),p);
            for (auto& t:tracks) t.active=op!=4;
        }
        while (r.word(p)!=65535) {
            charge(budget,1,p);
            auto n=r.word(p);
            if (n>=tracks.size()) fail(p,"invalid ZMD3 control track");
            tracks[n].active=op!=4;
            p+=2;
        }
        p+=2;
    }
}

void scan(Reader r, Zmd3Track& t, size_t& left, size_t& free) {
    size_t p=t.start;
    for (;;) {
        charge(left,1,p);
        Zmd3Op c{};
        c.offset=p;
        c.op=r.u8(p++);
        auto length=[&] {
            unsigned n=r.u8(p++);
            return n<128 ? n : (n<<8)|r.u8(p++);
        };
        if (c.op<=0x81) {
            c.step=length()&32767;
            if (c.op!=0x81) {
                auto gate=length();
                c.tie=gate==32768;
                if (gate>32768 && gate<32896) fail(c.offset,"invalid ZMD3 gate");
                c.gate=gate&32767;
            }
            if (c.op<128) c.value=r.u8(p++);
        } else switch (c.op) {
        case 0xa6:
            c.value=r.u8(p++);
            if (c.value>6) fail(c.offset,"invalid ZMD3 frequency");
            break;
        case 0xc7: case 0xc3:
            c.value=r.word(p);
            if (c.op==0xc7 && c.value>32767) fail(p,"invalid ZMD3 tone");
            p+=2;
            break;
        case 0xa0: case 0x90: case 0x93:
            c.value=r.u8(p++);
            if (c.value>(c.op==0xa0 ? 128u : 127u))
                fail(c.offset,"unsupported ZMD3 level or pan",ErrorCode::unsupported);
            break;
        case 0xd5:
            c.value=r.word(p);
            c.destination=r.wide(p+2);
            p+=6;
            break;
        case 0xf9: case 0xff: break;
        default: fail(c.offset,"unsupported ZMD3 command",ErrorCode::unsupported);
        }
        auto& list=t.code;
        if (list.size()==list.capacity()) {
            size_t n=list.empty() ? 1 : list.size()*2;
            if (n>free/sizeof(c)) fail(p,"ZMD3 command limit",ErrorCode::overflow);
            free-=(n-list.capacity())*sizeof(c);
            list.reserve(n);
        }
        list.push_back(c);
        if (c.op==255) return;
    }
}

// A valid call must reach F9 before another call or track end. Mark each
// returnable interval once, so repeated calls do not rescan long patterns.
void resolve(std::vector<Zmd3Track>& tracks, size_t pattern) {
    for (auto& t:tracks) {
        bool returns=false;
        for (auto it=t.code.rbegin(); it!=t.code.rend(); ++it) {
            if (it->op==0xf9) returns=true;
            if (it->op==0xd5) returns=false;
            it->returns=returns;
        }
    }
    for (auto& t:tracks) {
        for (auto& c:t.code) {
            if (c.op==0xf9 && t.active) fail(c.offset,"unmatched ZMD3 return");
            if (c.op!=0xd5) continue;
            if (c.value==65535) c.value=unsigned(pattern);
            if (c.value>=tracks.size()) fail(c.offset,"missing ZMD3 target");
            const auto& target=tracks[c.value];
            if (c.destination>=target.code.back().offset-target.start)
                fail(c.offset,"ZMD3 target outside track");
            c.destination+=target.start;
            auto it=std::ranges::lower_bound(target.code,c.destination,{},&Zmd3Op::offset);
            if (it->offset!=c.destination) fail(c.offset,"ZMD3 target inside operand");
            if (!it->returns) fail(c.offset,"nested or unterminated ZMD3 call");
            c.index=size_t(it-target.code.begin());
        }
    }
}
}

Result<Zmd3Image> probe_zmd3(std::span<const uint8_t> data, const Limits& limits) try {
    if (data.size()>std::min({limits.input,limits.decoded,limits.memory}))
        fail(0,"ZMD3 input limit",ErrorCode::overflow);
    Reader r{{data}};
    constexpr uint8_t magic[]{26,'Z','m','u','S','i','C',48};
    r.bytes(0,80);
    if (!std::ranges::equal(r.bytes(0,8),magic) || r.wide(20)!=data.size())
        fail(0,"invalid ZMD3 header");
    size_t free=limits.memory-data.size(), left=limits.commands;
    charge(free,sizeof(Zmd3Image),0);
    auto table=r.ref(12);
    if (!table) fail(12,"missing ZMD3 tracks");
    auto count=r.word(table)+1;
    r.bytes(table+2,count*16);
    struct Section { size_t pos; bool stream; };
    charge(free,count*sizeof(Zmd3Track)+(2*count+8)*sizeof(Section),table);
    std::vector<Zmd3Track> tracks(count);
    unsigned clock=r.word(54), tempo=r.word(56);
    std::map<unsigned,size_t> tones;
    std::vector<Section> sections;
    sections.reserve(2*count+8);
    for (unsigned field : {8,12,16,24,32,36})
        if (auto pos=r.ref(field)) sections.push_back({pos,false});
    sections.push_back({data.size(),false});
    auto control=r.ref(16);
    auto pattern=size_t(count);
    for (unsigned i=0;i<count;++i) {
        size_t p=table+2+i*16;
        auto& t=tracks[i];
        t.disabled=(r.u8(p)&128)!=0;
        t.no_off=(r.u8(p+1)&128)!=0;
        t.divisor=r.u8(p+2)+1u;
        t.type=r.word(p+4);
        t.channel=r.word(p+6);
        if (t.type==0x7fff) {
            if (pattern!=count) fail(p,"duplicate ZMD3 pattern track");
            pattern=i;
        }
        t.active=!control;
        t.start=r.ref(p+8);
        if (!t.start) fail(p+8,"missing ZMD3 stream");
        sections.push_back({t.start,true});
        if (auto extra=r.ref(p+12)) sections.push_back({extra,false});
    }
    std::ranges::sort(sections,{},&Section::pos);
    if (sections.front().pos<80) fail(0,"ZMD3 section overlaps header");
    for (size_t i=1;i<sections.size();++i) {
        const auto& a=sections[i-1];
        const auto& b=sections[i];
        if (a.pos==b.pos && !(a.stream && b.stream)) fail(a.pos,"overlapping ZMD3 sections");
    }
    auto section=[&](size_t p) {
        auto end=std::ranges::upper_bound(sections,p,{},&Section::pos);
        return Reader{{data.first(end->pos)}};
    };
    section(table).bytes(table+2,count*16);
    std::string name;
    int type=-1;
    size_t start=0, size=0;
    if (auto p=r.ref(8)) {
        auto part=section(p);
        while (part.u8(p)!=255) {
            charge(left,1,p);
            auto op=part.u8(p++);
            if (!op && !part.u8(p)) ++p;
            else if (op==8 || op==12) {
                (op==8 ? tempo : clock)=part.word(p);
                p+=2;
            } else if (op==0x18) {
                auto id=part.word(p);
                if (id>32767 || part.u8(p+2)) fail(p,"invalid ZMD3 instrument");
                part.bytes(p+3,46);
                charge(free,64,p);
                tones[id]=p+3;
                p+=49;
            } else if (op==0x28) {
                if (start || !name.empty()) fail(p,"duplicate ZMD3 bank");
                if (part.u8(p)<32) {
                    type=part.u8(p++);
                    if (type>2) fail(p-1,"unknown ZMD3 bank type",ErrorCode::unsupported);
                    part.bytes(p,4);
                    start=r.ref(p);
                    p+=4;
                    if (!start || std::ranges::binary_search(sections,start,{},&Section::pos))
                        fail(p-4,"invalid ZMD3 bank offset");
                    size=section(start).data.size()-start;
                    sections.insert(std::ranges::lower_bound(sections,start,{},&Section::pos),{start,false});
                    part=section(r.ref(8));
                    section(table).bytes(table+2,count*16);
                } else {
                    auto begin=p;
                    while (part.u8(p)) ++p;
                    if (p-begin>limits.gd3 || p-begin>free/6) fail(begin,"ZMD3 name limit",ErrorCode::overflow);
                    std::string_view raw(reinterpret_cast<const char*>(data.data()+begin),p-begin);
                    if (!decode_text(raw,false,name) || name.empty()) fail(begin,"invalid ZMD3 bank name");
                    charge(free,name.size()*2,begin);
                    ++p;
                }
            } else fail(p-1,"unsupported ZMD3 common command",ErrorCode::unsupported);
        }
    }
    ProgramSpec spec{11,0x30,0,0,0,1,0,{},sizeof(Zmd3Image)};
    if (!name.empty()) spec.resources.push_back(name);
    auto image=ProgramImage::probe(data,spec,limits);
    if (auto d=std::get_if<Diagnostic>(&image)) return *d;
    Zmd3Image m{std::get<ProgramImage>(std::move(image)),clock,tempo,std::move(tones),
                std::move(tracks),type,start,size};
    if (control) controls(section(control),control,m.tracks,left);
    for (unsigned i=0;i<count;++i) {
        if (auto extra=r.ref(table+2+i*16+12)) {
            auto part=section(extra);
            part.bytes(extra,16);
            part.bytes(extra+16,part.wide(extra+12));
        }
        auto& t=m.tracks[i];
        t.active=t.active && !t.disabled && i!=pattern;
        scan(section(t.start),t,left,free);
    }
    resolve(m.tracks,pattern);
    return m;
} catch (const Diagnostic& d) { return d; }
}
