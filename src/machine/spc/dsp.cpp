// SPDX-License-Identifier: MIT
// Adapted from LakeSnes snes/dsp.c, 9db90b86e46a377609305e298dd92d71cd1d4c8a.
// Copyright (c) 2021-2023 angelo_wf and contributors. See third_party/lakesnes/LICENSE.txt.
// Shared SPC snapshot, corrected counter wrap, independent interpolation,
// no emulator framework, video resampling or imported coefficient table.
#include "dsp.hpp"
#include <algorithm>

namespace vgm::spc {
namespace {
int saturate(int v) { return std::clamp(v,-32768,32767); }
uint16_t word(const SpcState& s, unsigned pos) {
    return uint16_t(s.ram[uint16_t(pos)] | (s.ram[uint16_t(pos+1)]<<8));
}
}

bool RateCounter::due(unsigned rate) const {
    constexpr unsigned periods[]{
        0,2048,1536,1280,1024,768,640,512,384,320,256,192,160,128,96,80,
        64,48,40,32,24,20,16,12,10,8,6,5,4,3,2,1
    };
    constexpr unsigned offsets[]{536,0,1040};
    return rate && (value+offsets[rate%3])%periods[rate]==0;
}

int16_t brr_sample(uint8_t header, unsigned nibble, int16_t last, int16_t previous) {
    const int shift=header>>4;
    const int signed_value=int(nibble^8)-8;
    int v=shift<=12 ? (signed_value*(1<<shift))>>1 : (signed_value<0 ? -2048 : 0);
    const int a=last>>1, b=previous>>1;
    switch ((header>>2)&3) {
    case 1: v+=a+(-a>>4); break;
    case 2: v+=2*a+((-3*a)>>5)-b+(b>>4); break;
    case 3: v+=2*a+((-13*a)>>6)-b+((3*b)>>4); break;
    }
    return int16_t(saturate(v)*2);
}

Dsp::Dsp(const SpcState& s) : pending(uint8_t(s.dsp[0x4c]&~s.dsp[0x5c])) {}

void Dsp::written(SpcState& s, uint8_t address) {
    if (address==0x4c) pending=s.dsp[address];
    if (address==0x7c) s.dsp[address]=0;
}

void Dsp::Voice::envelope(const RateCounter& clock, uint8_t a, uint8_t b, uint8_t g) {
    int next=gain;
    unsigned rate=31;
    const bool adsr=a&128;
    if (mode==Mode::release) next-=8;
    else if (adsr) {
        if (mode==Mode::attack) {
            rate=2*(a&15)+1;
            next+=rate==31 ? 1024 : 32;
        } else {
            rate=mode==Mode::decay ? 16+2*((a>>4)&7) : b&31;
            next-=((next-1)>>8)+1;
        }
    } else if (!(g&128)) next=g*16;
    else {
        rate=g&31;
        switch ((g>>5)&3) {
        case 0: next-=32; break;
        case 1: next-=((next-1)>>8)+1; break;
        case 2: next+=32; break;
        case 3: next+=hidden<0x600 ? 32 : 8; break;
        }
    }
    if (mode==Mode::decay && (next>>8)==((adsr ? b : g)>>5)) mode=Mode::sustain;
    hidden=uint16_t(next);
    if (mode==Mode::attack && (next<0 || next>2047)) mode=Mode::decay;
    if (clock.due(rate)) gain=std::clamp(next,0,2047);
}

int Dsp::voice(SpcState& s, unsigned index, int previous) {
    auto& v=voices[index];
    auto& source=sources[index];
    auto& r=s.dsp;
    const unsigned base=index*16, mask=1u<<index;
    // No BRR pointer exists for voices not keyed on since restoration.
    if (!v.started) {
        if (even && (pending&mask)) {
            v.started=true;
            v.delay=5;
            ++source.range.trigger; // Invalidate the previous ticket before the directory fetch.
            source.pending=true;
            v.mode=Mode::attack;
        }
        r[base+8]=r[base+9]=0;
        return 0;
    }
    int pitch=r[base+2]+((r[base+3]&63)<<8);
    if (index && (r[0x2d]&mask)) pitch+=((previous>>5)*pitch)>>10;
    const unsigned entry=r[0x5d]*256u+4u*r[base+4];
    uint8_t header=s.ram[v.block];
    if (v.delay) {
        if (v.delay==5) {
            v.block=word(s,entry);
            v.offset=1;
            v.cursor=0;
            source.range.capture(v.block,s.writes.generation);
            source.pending=false;
            source.last=v.history[11];
            source.previous=v.history[10];
            header=0;
            r[0x7c]&=uint8_t(~mask);
        }
        v.gain=0;
        --v.delay;
        v.phase=v.delay>0 && v.delay<4 ? 0x4000 : 0;
        pitch=0;
    }
    const unsigned pos=v.cursor+unsigned(v.phase>>12);
    const auto& h=v.history;
    const int raw=(r[0x3d]&mask) ? int16_t(noise*2) :
        interpolate(uint8_t(v.phase>>4),{h[pos%12],h[(pos+1)%12],h[(pos+2)%12],h[(pos+3)%12]});
    const int out=((raw*v.gain)>>11)&~1;
    if ((r[0x6c]&128) || (header&3)==1) {
        v.mode=Mode::release;
        v.gain=0;
    }
    if (even) {
        if (r[0x5c]&mask) v.mode=Mode::release;
        if (pending&mask) {
            v.delay=5;
            ++source.range.trigger; // Invalidate the previous ticket before the directory fetch.
            source.pending=true;
            v.mode=Mode::attack;
        }
    }
    if (!v.delay) v.envelope(counter,r[base+5],r[base+6],r[base+7]);

    if (v.phase>=0x4000) {
        for (unsigned i=0;i<4;++i) {
            const unsigned j=v.cursor+i;
            const uint8_t byte=s.ram[uint16_t(v.block+v.offset+i/2)];
            v.history[j]=brr_sample(header,i%2 ? byte&15 : byte>>4,h[(j+11)%12],h[(j+10)%12]);
        }
        v.cursor=(v.cursor+4)%12;
        v.offset+=2;
        if (v.offset==9) {
            if (header&1) {
                v.block=word(s,entry+2);
                r[0x7c]|=uint8_t(mask);
            } else v.block=uint16_t(v.block+9);
            v.offset=1;
        }
    }
    v.phase=std::min(0x7fff,(v.phase&0x3fff)+pitch);
    r[base+8]=uint8_t(v.gain>>4);
    r[base+9]=uint8_t(out>>8);
    return out;
}

std::array<int16_t,2> Dsp::sample(SpcState& s, uint32_t muted, Dry* contributions) {
    const auto& r=s.dsp;
    std::array<int,2> main{}, send{};
    int previous=0;
    for (unsigned i=0;i<8;++i) {
        previous=voice(s,i,previous);
        for (unsigned side=0;side<2;++side) {
            const int level=(muted & (1u<<i)) ? 0 : (previous*int8_t(r[i*16+side]))>>7;
            if (contributions) (*contributions)[i][side]=level;
            main[side]=saturate(main[side]+level);
            if (r[0x4d]&(1u<<i)) send[side]=saturate(send[side]+level);
        }
    }
    std::array<int16_t,2> result{};
    for (unsigned side=0;side<2;++side) {
        const unsigned address=r[0x6d]*256u+echo_offset+side*2;
        auto& taps=fir[side];
        taps[fir_index]=int16_t(word(s,address))>>1;
        int sum=0;
        for (unsigned i=0;i<8;++i) {
            sum+=(taps[(fir_index+i+1)%8]*int8_t(r[15+16*i]))>>6;
            if (i==6) sum=int16_t(sum);
        }
        sum=saturate(sum)&~1;
        const int dry=(main[side]*int8_t(r[0x0c+side*16]))>>7;
        const int wet=(sum*int8_t(r[0x2c+side*16]))>>7;
        if (!(r[0x6c]&64)) result[side]=int16_t(saturate(dry+wet));
        if (!(r[0x6c]&32)) {
            const int feedback=int16_t((sum*int8_t(r[0x0d]))>>7);
            const int value=saturate(send[side]+feedback)&~1;
            s.store(uint16_t(address),uint8_t(value));
            s.store(uint16_t(address+1),uint8_t(value>>8));
        }
    }
    fir_index=(fir_index+1)%8;
    if (!echo_offset) echo_length=std::max(4,2048*(r[0x7d]&15));
    echo_offset+=4;
    if (echo_offset>=echo_length) echo_offset=0;
    counter.advance();
    if (counter.due(r[0x6c]&31))
        noise=(noise>>1)|(((noise^(noise>>1))&1)<<14);
    if (even) pending=0;
    even=!even;
    return result;
}
}
