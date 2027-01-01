// SPDX-License-Identifier: MIT
#include "zmd3.hpp"
#include "x68_adpcm.hpp"
#include "../format/zpd.hpp"

namespace vgm {
namespace {
// 4 MHz OPM Timer B, one interrupt per master-clock step.
unsigned period(unsigned clock, unsigned tempo) {
    auto units=uint64_t(clock)*tempo*1024;
    if (!units || clock>32767) return 0;
    auto ticks=(960000000+units-1)/units;
    return ticks<=256 ? unsigned(ticks)*1024 : 0;
}

struct Part {
    size_t track{}, pos{}, resume{}, voice{};
    unsigned wait{}, gate{}, skip{}, volume{106}, pan{3}, mask{}, af{};
    unsigned note{};
    bool done{}, keyed{}, tied{};
};

class Zmd3Machine final : public Machine {
    const Zmd3Image& m;
    std::vector<Part> parts;
    X68Adpcm pcm;
    ZmdBank bank;
    std::span<const uint8_t> samples;
    uint64_t remaining{};
    size_t current{}, source{};
    unsigned interval{}, head{}, count{};
    bool entering{};
    std::array<BusWrite,26> pending{};

    void emit(unsigned reg, unsigned value) {
        pending[count++]={{ChipId::ym2151,0},Variant::standard,{WriteKind::reg,0,reg,value,8},source};
    }
    void levels(const Part& p, unsigned ch, unsigned volume) {
        auto v=m.image.bytes().subspan(p.voice,30);
        unsigned alg=p.af&7;
        for (unsigned i=0;i<4;++i) {
            if (i==3 || alg==7 || (i==2 && alg>=4) || (i==1 && alg>=5))
                emit(0x60+8*i+ch,std::min(127u,(v[10+i]&127u)+127-volume));
        }
    }
    Status reset() override {
        interval=period(m.clock,m.tempo);
        head=count=current=0;
        pcm={};
        remaining=0;
        entering=true;
        for (size_t i=0;i<parts.size();++i) {
            parts[i]={};
            parts[i].track=i;
            parts[i].done=!m.tracks[i].active;
        }
        return {};
    }
    Result<BusStep> dispatch(uint64_t cycle) override {
        if (head<count) return BusStep{0,pending[head++],0};
        count=head=0;
        if (remaining) return pcm.transfer(cycle,remaining);
        if (current==parts.size()) {
            if (std::ranges::all_of(parts, &Part::done)) return BusStep{};
            current=0;
            remaining=interval*2;
            return BusStep{pcm.schedule(cycle,remaining),{},0};
        }
        auto& p=parts[current];
        auto& owner=m.tracks[current];
        unsigned ch=owner.channel;
        auto advance=[&] { ++current; entering=true; };
        auto off=[&] {
            if (owner.type==1) {
                if (!pcm.data.empty()) pending[count++]={{ChipId::okim6258,0},{},{WriteKind::reg,0,0,1,8},source};
                pcm.data={};
            } else if (p.keyed && !owner.no_off) emit(8,ch);
            p.keyed=p.tied=false;
            p.gate=0;
        };
        BusStep next{0,{}};
        if (p.done) {
            advance();
            return next;
        }
        if (entering) {
            if (p.skip) {
                --p.skip;
                advance();
                return next;
            }
            p.skip=owner.divisor-1;
            entering=false;
            if (p.gate && !--p.gate) off();
            if (p.wait && --p.wait) advance();
            if (count || entering) return next;
        }
        auto& c=m.tracks[p.track].code[p.pos++];
        source=c.offset;
        auto error=[&](const char* what) {
            return Diagnostic{ErrorCode::unsupported,what,FilePosition{source,0,0},{},uint8_t(c.op)};
        };
        if (c.op<=0x81) {
            if (c.op==0x80) off();
            if (c.op<128) {
                auto volume=c.value<128 ? c.value : c.value==128 ? p.volume :
                    unsigned(std::clamp(int(p.volume)+int(c.value)-192,0,127));
                if (owner.type==1) {
                    auto sample=bank.find(c.op);
                    if (!measuring && sample==bank.end()) return error("missing ZMD3 ADPCM sample");
                    if (!p.tied || p.note!=c.op) off();
                    // The single hardware channel has a velocity threshold, no gain DAC.
                    if (!measuring && !p.keyed && volume>=91) {
                        auto s=sample->second;
                        pcm.start(cycle,source,samples.subspan(s.offset,s.length));
                        pcm.key_on(std::span(pending).subspan(count).first<5>(),p.pan);
                        count+=5;
                        p.keyed=true;
                    }
                    p.note=c.op;
                } else {
                    if (!p.voice) return error("ZMD3 missing FM instrument");
                    if (!p.tied) off();
                    levels(p,ch,volume);
                    unsigned pitch=unsigned(std::clamp((int(c.op)-15)*64+5,0,6143));
                    emit(0x30+ch,(pitch%64)*4);
                    unsigned key=pitch/64;
                    emit(0x28+ch,key+key/3);
                    if (!p.keyed) emit(8,ch|p.mask);
                    p.keyed=true;
                }
                p.tied=c.tie;
                p.gate=c.gate;
                if (!p.tied && !p.gate) off();
            }
            p.wait=c.step;
            if (p.wait) advance();
            return next;
        }
        switch (c.op) {
        case 0x90: case 0x93:
            p.volume=c.value;
            if (p.voice) levels(p,ch,p.volume);
            break;
        case 0xa6:
            if (owner.type!=1 || c.value>4) return error("unsupported ZMD3 frequency");
            pcm.rate=c.value;
            break;
        case 0xa0:
            if (owner.type==1) {
                p.pan=c.value==128 ? 0 : c.value<=31 ? 1 : c.value<=95 ? 3 : 2;
                if (!pcm.data.empty()) pending[count++]=pcm.pan_write(p.pan,source);
                break;
            }
            p.pan=c.value==128 ? 0 : c.value==64 ? 3 : c.value<64 ? 1 : 2;
            if (p.voice) emit(0x20+ch,(p.pan<<6)|p.af);
            break;
        case 0xc3:
            interval=period(m.clock,c.value);
            if (!interval) return error("unsupported ZMD3 Timer B tempo");
            break;
        case 0xc7: {
            if (owner.type==1) return error("unsupported ZMD3 ADPCM tone change");
            auto it=m.tones.find(c.value);
            if (it==m.tones.end()) return error("unknown ZMD3 tone");
            p.voice=it->second;
            auto v=m.image.bytes().subspan(p.voice,30);
            if (v[5]) return error("ZMD3 hardware LFO");
            p.mask=v[3]&120;
            p.pan=v[4]>>6;
            p.af=v[4]&63;
            emit(0x20+ch,v[4]);
            emit(0x38+ch,0);
            for (unsigned i=0;i<24;++i) emit(0x40+8*i+ch,v[6+i]);
            break;
        }
        case 0xd5:
            p.resume=p.pos;
            p.track=c.value;
            p.pos=c.index;
            break;
        case 0xf9:
            p.pos=p.resume;
            p.track=current;
            break;
        case 0xff:
            off();
            p.done=true;
            advance();
            break;
        default: return error("unsupported ZMD3 FM command");
        }
        return next;
    }
public:
    Zmd3Machine(const Zmd3Image& image, const Limits& limits, ZmdBank index,
                std::span<const uint8_t> bytes)
        : Machine(8000000,1,{image.image.format,0,limits.same_tick}),m(image),parts(image.tracks.size()),
          bank(std::move(index)),samples(bytes) {
        reset();
    }
};
}

Result<std::unique_ptr<Machine>> start_zmd3(const Zmd3Image& m, const Limits& limits, bool scan) {
    if (!period(m.clock,m.tempo))
        return Diagnostic{ErrorCode::unsupported,"unsupported ZMD3 Timer B timing",{},{}};
    bool active=false, pcm=false;
    size_t used=sizeof(Zmd3Machine)+sizeof(Zmd3Image)+m.image.bytes().size()+
        m.tracks.size()*sizeof(Part)+m.tracks.capacity()*sizeof(Zmd3Track)+64*m.tones.size();
    for (auto& t:m.tracks) {
        used+=t.code.capacity()*sizeof(Zmd3Op);
        if (!t.active) continue;
        if (t.type==1) {
            if (pcm || t.channel || t.no_off)
                return Diagnostic{ErrorCode::unsupported,"ZMD3 multiple or extended PCM",{},{}};
            pcm=true;
        } else if (t.type || t.channel>=8)
            return Diagnostic{ErrorCode::unsupported,"unsupported ZMD3 device or channel",{},{}};
        active=true;
    }
    if (!active) return Diagnostic{ErrorCode::unsupported,"no active ZMD3 track",{},{}};
    ZmdBank bank;
    std::span<const uint8_t> bytes;
    if (pcm && !scan) {
        if (m.bank_start) bytes=m.image.bytes().subspan(m.bank_start,m.bank_size);
        else {
            if (!m.image.resource_count() || m.image.missing())
                return Diagnostic{ErrorCode::invalid_input,"missing ZMD3 ADPCM bank",{},{}};
            bytes=m.image.resource(0);
            used+=bytes.size();
        }
        auto result=read_zpd(bytes,m.bank_type);
        if (auto d=std::get_if<Diagnostic>(&result)) return *d;
        bank=std::get<ZmdBank>(std::move(result));
        used+=64*bank.size();
    }
    if (used>limits.memory) return Diagnostic{ErrorCode::overflow,"ZMD3 memory limit",{},{}};
    return std::make_unique<Zmd3Machine>(m,limits,std::move(bank),bytes);
}
}
