// SPDX-License-Identifier: MIT
#include "zmd.hpp"
#include "x68_adpcm.hpp"
#include "../format/zpd.hpp"

namespace vgm {
namespace {
struct Part {
    unsigned laps{};
    size_t pos{}, voice{};
    std::vector<unsigned> repeats;
    unsigned ch{}, pan{3}, af{}, mask{}, attenuation{}, step{}, gate{};
    bool held{}, waiting{}, ended{}, mod{};
    int base{}, transpose{}, depth{};
    unsigned speed{6}, delay{}, age{}, bend_delay{}, correction{};
    int increment{}, direction{}, last{-1};

    int pitch() const {
        int64_t value = base + int64_t(transpose) + 5; // 4 MHz KC adjustment
        if (age > bend_delay) {
            auto ticks = int64_t(age-bend_delay);
            value += ticks*increment + direction*(ticks*correction/256);
        }
        if (mod && age > delay) {
            // One quadrant per speed interval, signed E6 depth in KF units.
            int width = int(speed);
            int phase = int((age-delay)%(4*speed));
            int ramp = phase <= width ? phase : phase <= 3*width ? 2*width-phase : phase-4*width;
            value += int64_t(depth)*ramp/width;
        }
        return int(std::clamp<int64_t>(value,0,6143));
    }
};

class ZmdMachine final : public Machine {
    const ZmdImage& m;
    std::span<const uint8_t> data;
    std::vector<Part> parts;
    size_t current{}, source{};
    ZmdBank bank;
    X68Adpcm pcm;
    uint64_t remaining{};
    unsigned tempo{};
    bool entering{};
    std::array<BusWrite,32> queue{};
    unsigned head{}, count{};

    void emit(unsigned address, unsigned value) {
        queue[count++]={{ChipId::ym2151,0},Variant::standard,{WriteKind::reg,0,address,value,8},source};
    }
    void off(Part& p) {
        if (p.ch==8) {
            if (!pcm.data.empty()) queue[count++]={{ChipId::okim6258,0},{},{WriteKind::reg,0,0,1,8},source};
            pcm.data={};
        } else if (p.held) emit(8,p.ch);
        p.held=false;
        p.gate=0;
    }
    void pitch(Part& p) {
        int value=p.pitch();
        if (value==p.last) return;
        p.last=value;
        unsigned key=unsigned(value)/64;
        emit(0x30+p.ch,unsigned(value%64)*4);
        emit(0x28+p.ch,key+key/3);
    }
    void program(Part& p, bool levels) {
        auto v=data.subspan(p.voice,55);
        bool old=data[p.voice-2]==4;
        if (!levels) {
            p.mask=v[old ? 1 : 46]&15;
            p.af=old ? v[0]&63 : (v[44]&7)|((v[45]&7)<<3);
            emit(0x20+p.ch,(p.pan<<6)|p.af);
            unsigned sensitivity=old ? 7 : 53;
            emit(0x38+p.ch,((v[sensitivity]&7)<<4)|(v[sensitivity+1]&3));
        }
        for (unsigned i=0; i<4; ++i) {
            auto op=v.subspan((old ? 11 : 0)+11*i,11);
            unsigned slot=(i%2)*2+i/2;
            unsigned addr=slot*8+p.ch;
            unsigned algorithm=p.af&7;
            bool carrier=i==3 || algorithm==7 || (i==1 && algorithm>=4) || (i==2 && algorithm>=5);
            if (levels && !carrier) continue;
            emit(0x60+addr,std::min(127u,(op[5]&127u)+(carrier ? p.attenuation : 0u)));
            if (levels) continue;
            emit(0x40+addr,((op[8]&7)<<4)|(op[7]&15));
            emit(0x80+addr,((op[6]&3)<<6)|(op[0]&31));
            emit(0xa0+addr,((op[10]&1)<<7)|(op[1]&31));
            emit(0xc0+addr,((op[9]&3)<<6)|(op[2]&31));
            emit(0xe0+addr,((op[4]&15)<<4)|(op[3]&15));
        }
    }
    Status reset() override {
        current=head=count=0;
        entering=true;
        pcm={};
        remaining=0;
        tempo=m.tempo;
        for (size_t i=0; i<parts.size(); ++i) {
            parts[i]=Part{};
            parts[i].ch=m.tracks[i].channel&255;
            parts[i].repeats.reserve(m.tracks[i].depth);
        }
        return {};
    }
    Result<BusStep> dispatch(uint64_t cycle) override {
        if (head<count) return BusStep{0,queue[head++],0};
        head=count=0;
        if (remaining) return pcm.transfer(cycle,remaining);
        if (current==parts.size()) {
            if (measuring && std::ranges::all_of(parts,[](const Part& p) {
                return p.ended || p.laps>=2;
            })) return BusStep{};
            bool active=false, waiting=false;
            for (auto& part:parts) {
                waiting |= part.waiting;
                active |= !part.ended && !part.waiting;
            }
            if (!active) {
                if (waiting) return Diagnostic{ErrorCode::invalid_input,"ZMD sync deadlock",{},{}};
                return BusStep{};
            }
            current=0;
            // 192 steps/whole note. Round the interrupt period up to Timer B units.
            unsigned divisor=1024*48*tempo;
            remaining=2048*((240000000u+divisor-1)/divisor);
            return BusStep{pcm.schedule(cycle,remaining),{},0};
        }
        auto& p=parts[current];
        auto& list=m.tracks[current].commands;
        auto advance=[&] { ++current; entering=true; };
        BusStep next{0,{}};
        if (p.ended || p.waiting) {
            advance();
            return next;
        }
        if (entering) {
            entering=false;
            if (p.step) {
                source=list[p.pos-1].offset;
                ++p.age;
                if (p.gate && !--p.gate) off(p);
                if (--p.step) {
                    if (p.held && p.ch!=8) pitch(p);
                    advance();
                }
                return next;
            }
        }
        auto& cmd=list[p.pos++];
        source=cmd.offset;
        auto a=data.subspan(source+1);
        auto word=[&](size_t k){return (unsigned(a[k])<<8)|a[k+1];};
        auto unsupported=[&](const char* reason) {
            return Diagnostic{ErrorCode::unsupported,reason,FilePosition{source,0,0},{},cmd.op};
        };
        if (cmd.op<=0x80 || cmd.op==0xe0) {
            bool slide=cmd.op==0xe0;
            p.step=slide ? word(1) : a[0];
            unsigned gate=slide ? word(3) : a[1];
            if (cmd.op==0x80) off(p);
            else if (p.ch==8) {
                if (p.gate || p.base!=cmd.op) off(p);
                if (!measuring && !p.held) {
                    auto sample=bank.at(cmd.op);
                    pcm.start(cycle,source,m.image.resource(0).subspan(sample.offset,sample.length));
                    pcm.key_on(std::span(queue).subspan(count).first<5>(),p.pan);
                    count+=5;
                }
                p.base=cmd.op;
                p.held=true;
                p.gate=gate==255 ? 0 : gate;
            }
            else {
                if (!p.voice) return unsupported("ZMD note without FM instrument");
                if (p.gate) off(p);
                p.gate=(slide ? gate>=32768 : gate==255) ? 0 : gate;
                p.base=(int(slide ? a[0] : cmd.op)-15)*64;
                p.age=0;
                p.bend_delay=slide ? word(5) : 0;
                p.increment=slide ? int16_t(word(7)) : 0;
                p.correction=slide ? a[9] : 0;
                p.direction=slide ? int8_t(a[10]) : 0;
                pitch(p);
                if (!p.held) emit(8,p.ch|(p.mask<<3));
                p.held=true;
            }
            advance();
            return next;
        }
        switch (cmd.op) {
        case 0x83: p.waiting=true; advance(); break;
        case 0xaf: parts[a[0]].waiting=false; break;
        case 0x91: tempo=word(0); break;
        case 0xa9:
            if (p.ch!=8) return unsupported("ZMD frequency on FM");
            pcm.rate=a[0];
            break;
        case 0xa0:
            p.voice=m.voices[a[0]];
            if (!p.voice) return unsupported("missing ZMD FM instrument");
            if (data[p.voice+(data[p.voice-2]==4 ? 7 : 53)] || data[p.voice+(data[p.voice-2]==4 ? 8 : 54)])
                return unsupported("ZMD hardware LFO");
            p.pan=data[p.voice+(data[p.voice-2]==4 ? 9 : 47)]&3;
            program(p,false);
            break;
        case 0xaa: case 0xab: case 0xb6:
            if (cmd.op==0xb6) p.attenuation=a[0];
            else if (cmd.op==0xaa) p.attenuation-=std::min(p.attenuation,unsigned(a[0]));
            else p.attenuation=std::min(127u,p.attenuation+a[0]);
            if (p.voice) program(p,true);
            break;
        case 0xb0: case 0xb1: case 0xb2: case 0xb3:
            p.pan=cmd.op-0xb0;
            if (p.ch==8 && !pcm.data.empty()) queue[count++]=pcm.pan_write(p.pan,source);
            if (p.voice) emit(0x20+p.ch,(p.pan<<6)|p.af);
            break;
        case 0x98:
            if ((a[0]!=2 && a[0]!=255) || a[1]!=255) return unsupported("unsupported ZMD modulation shape");
            break;
        case 0xc7:
            if (a[0]>1) return unsupported("unsupported ZMD modulation switch");
            p.mod=a[0]!=0;
            break;
        case 0xd1: p.transpose=int16_t(word(0)); break;
        case 0xd6:
            if (word(2)) return unsupported("ZMD amplitude modulation speed");
            if (word(0)) p.speed=word(0);
            break;
        case 0xe6: p.depth=cmd.depth; break;
        case 0xe8:
            if (word(2)!=65535) return unsupported("ZMD amplitude modulation delay");
            if (word(0)!=65535) p.delay=word(0);
            break;
        case 0xc0:
            if (cmd.target) {
                if (measuring) ++p.laps;
                p.pos=cmd.target;
            }
            break;
        case 0xc1: p.repeats.push_back(a[1]); break;
        case 0xc2:
            if (--p.repeats.back()) p.pos=cmd.target;
            else p.repeats.pop_back();
            break;
        case 0xc4:
            if (p.repeats.back()==1) {
                p.repeats.pop_back();
                p.pos=cmd.target;
            }
            break;
        case 0xff: off(p); p.ended=true; advance(); break;
        default: return unsupported("unsupported ZMD FM command");
        }
        return next;
    }
public:
    ZmdMachine(const ZmdImage& image, const Limits& limits, ZmdBank samples)
        : Machine(8000000,1,{image.image.format,0,limits.same_tick}),
          m(image),data(image.image.bytes()),parts(image.tracks.size()),bank(std::move(samples)) { reset(); }
};
}

Result<std::unique_ptr<Machine>> start_zmd2(const ZmdImage& m, const Limits& limits, bool scan) {
    if (m.unsupported) return *m.unsupported;
    ZmdBank bank;
    if (m.pcm) {
        if (!scan) {
            if (!m.image.resource_count() || m.image.missing())
                return Diagnostic{ErrorCode::invalid_input,"missing ZMD ADPCM bank",{},{}};
            auto result=read_zpd(m.image.resource(0));
            if (auto d=std::get_if<Diagnostic>(&result)) return *d;
            bank=std::get<ZmdBank>(std::move(result));
        }
        bool assigned=false;
        for (const auto& t:m.tracks) {
            if ((t.channel&255)!=8) continue;
            if (assigned) return Diagnostic{ErrorCode::unsupported,"ZMD multiple PCM tracks",{},{}};
            assigned=true;
            for (const auto& c:t.commands) {
                if (!scan && c.op<128 && !bank.contains(c.op))
                    return Diagnostic{ErrorCode::invalid_input,"missing ZPD sample",FilePosition{c.offset,0,0},{}};
                if (c.op<=0x80 || c.op==0x83 || c.op==0x91 || c.op==0xaf ||
                    (c.op>=0xb0 && c.op<=0xb3) || c.op==0xc0 || c.op==0xc1 ||
                    c.op==0xc2 || c.op==0xc4 || c.op==0xff ||
                    (c.op==0xa9 && m.image.bytes()[c.offset+1]<=4)) continue;
                return Diagnostic{ErrorCode::unsupported,"unsupported ZMD ADPCM command",FilePosition{c.offset,0,0},{}};
            }
        }
    }
    auto used=sizeof(ZmdMachine)+sizeof(ZmdImage)+m.image.bytes().size()+
              m.tracks.size()*sizeof(Part)+m.tracks.capacity()*sizeof(ZmdTrack);
    for (const auto& t:m.tracks) used+=t.commands.capacity()*sizeof(ZmdCommand)+t.depth*sizeof(unsigned);
    if (!scan && m.pcm) used+=m.image.resource(0).size()+64*bank.size();
    if (used>limits.memory) return Diagnostic{ErrorCode::overflow,"ZMD machine memory limit",{},{}};
    return std::make_unique<ZmdMachine>(m,limits,std::move(bank));
}
}
