// license:BSD-3-Clause
// copyright-holders:R. Belmont, Karl Stenerud
/* ======================================================================== */
/* =============================== COPYRIGHT ============================== */
/* ======================================================================== */
/*

  Sony/Nintendo SPC700 CPU Emulator

  The SPC700 is 6502-based at heart but contains a lot of the extended
  opcodes of the Mitsubishi 770 and 7700 series 65xxx-based MCUs,  plus
  a few special twists borrowed from the 68000.

  It was designed by Sony's Ken Kutaragi, later the "father of the PlayStation".

  Original emulation by Anthony Kruize and Lee Hammerton.
  Substantially revised by R. Belmont.

  Thanks to Anonymous, TRAC, Brad Martin, anomie, Blargg, and everyone
  else on ZSNES Technical for probing the darker corners of the SNES
  with test programs so we have a chance at getting things accurate.

*/
/* ======================================================================== */
// Adapted from MAME 0.289 spc700.cpp. Retain instruction semantics and
// division algorithm, replace the device framework with resumable bus cycles.
#include "cpu.hpp"
#include <utility>

namespace vgm::spc {
namespace {
constexpr unsigned N=128, V=64, P=32, B=16, H=8, I=4, Z=2, C=1;
constexpr uint8_t clocks[256] = {
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,6,8,
    2,8,4,5,4,5,5,6,5,5,6,5,2,2,4,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,5,4,
    2,8,4,5,4,5,5,6,5,5,6,5,2,2,3,8,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,6,6,
    2,8,4,5,4,5,5,6,5,5,4,5,2,2,4,3,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,5,5,
    2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,2,4,5,
    2,8,4,5,4,5,5,6,5,5,5,5,2,2,12,5,
    3,8,4,5,3,4,3,6,2,6,4,4,5,2,4,4,
    2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,4,
    3,8,4,5,4,5,4,7,2,5,6,4,5,2,4,9,
    2,8,4,5,5,6,6,7,4,5,5,5,2,2,6,3,
    2,8,4,5,3,4,3,6,2,4,5,3,4,3,4,3,
    2,8,4,5,4,5,5,6,3,4,5,4,2,2,4,3,
};
}

Cpu::Cpu(SpcState snapshot) : state(std::move(snapshot)), control(state.ram[0xf1]), select(state.ram[0xf2]) {
    for (unsigned i=0;i<4;++i) input[i]=state.ram[0xf4+i];
    for (unsigned i=0;i<3;++i) {
        timers[i].target=state.ram[0xfa+i];
        timers[i].value=state.ram[0xfd+i]&15;
    }
}

uint8_t Cpu::read(uint16_t addr, bool discard) {
    if (addr>=0xffc0 && (control&128)) {
        if (!discard)
            error=Diagnostic{ErrorCode::unsupported,"SPC700 IPL read at "+std::to_string(addr)+
                " PC "+std::to_string(start),{},{}};
        return 0;
    }
    if (addr<0xf0 || addr>=0x100) return state.ram[addr];
    if (addr==0xf2) return select;
    if (addr==0xf3) return state.dsp[select&127];
    if (addr>=0xf4 && addr<=0xf7) return input[addr-0xf4];
    if (addr==0xf8 || addr==0xf9) return state.ram[addr];
    if (addr>=0xfd) return std::exchange(timers[addr-0xfd].value,0);
    return 0;
}

void Cpu::write(uint16_t addr, uint8_t value) {
    state.store(addr,value);
    if (addr<0xf0 || addr>=0x100) return;
    if (addr==0xf0 && value!=0x0a)
        error=Diagnostic{ErrorCode::unsupported,"SPC700 TEST setting "+std::to_string(value)+
            " PC "+std::to_string(start),{},{}};
    if (addr==0xf1) {
        for (unsigned i=0;i<3;++i)
            if ((value & ~control) & (1<<i)) timers[i].counter=timers[i].value=0;
        if (value&16) input[0]=input[1]=0;
        if (value&32) input[2]=input[3]=0;
        control=value;
    }
    if (addr==0xf2) select=value;
    if (addr==0xf3 && select<128) {
        state.dsp[select]=value;
        dsp_write=true;
    }
    if (addr>=0xf4 && addr<=0xf7) output[addr-0xf4]=value;
    if (addr>=0xfa && addr<=0xfc) timers[addr-0xfa].target=value;
}

uint8_t Cpu::fetch() {
    ++bytes;
    return read(state.pc++);
}
uint16_t Cpu::dp(unsigned offset) const {
    return uint16_t(((state.psw&P)<<3) | (offset&255));
}
void Cpu::tick() {
    if (error) return;
    dsp_write=false;
    if (!stopped) {
        if (++phase==1) {
            start=state.pc;
            bytes=0;
            op=fetch();
            length=clocks[op];
        } else execute();
        if (error) return;
        if (phase==length) phase=0;
    }
    ++cycles;
    if (cycles%16==0) {
        for (unsigned i=cycles%128 ? 2 : 0;i<3;++i) {
            auto& t=timers[i];
            if ((control & (1<<i)) && ++t.counter==t.target) {
                t.counter=0;
                t.value=(t.value+1)&15;
            }
        }
    }
}

void Cpu::flag(unsigned mask, bool set) {
    state.psw=uint8_t(set ? state.psw|mask : state.psw&~mask);
}
uint8_t Cpu::nz(uint8_t value) {
    flag(N,value&128);
    flag(Z,!value);
    return value;
}

uint8_t Cpu::alu(unsigned kind, uint8_t lhs, uint8_t rhs) {
    switch (kind) {
    case 0: return nz(lhs|rhs);
    case 1: return nz(lhs&rhs);
    case 2: return nz(lhs^rhs);
    case 3:
        flag(C,lhs>=rhs);
        nz(uint8_t(lhs-rhs));
        return lhs;
    case 4: case 5: {
        if (kind==5) rhs^=255;
        const unsigned carry=state.psw&C;
        const unsigned sum=lhs+rhs+carry;
        flag(H,(lhs&15)+(rhs&15)+carry>15);
        flag(V,~(lhs^rhs)&(lhs^sum)&128);
        flag(C,sum>255);
        return nz(uint8_t(sum));
    }
    default: return nz(rhs);
    }
}

uint8_t Cpu::modify(uint8_t v) {
    const unsigned kind=op>>5;
    if (kind>=4) return nz(uint8_t(v+(kind==4 ? -1 : 1)));
    const unsigned carry=(kind&1) ? state.psw&C : 0;
    flag(C,v&(kind<2 ? 128 : 1));
    return nz(uint8_t(kind<2 ? (v<<1)|carry : (v>>1)|(carry<<7)));
}

// The accumulator families share addressing modes, including MOV stores.
void Cpu::arithmetic() {
    auto& s=state;
    const unsigned kind=op>>5, mode=op&31;
    if (phase==2 && (mode==6 || mode==25)) read(s.pc,true);
    if (mode==8) {
        s.a=alu(kind,s.a,fetch());
        return;
    }
    if (mode==9 || mode==24 || mode==25) {
        if (mode==9) {
            if (phase==2) address=dp(fetch());
            if (phase==3) data=read(address);
            if (phase==4) address=dp(fetch());
        } else if (mode==24) {
            if (phase==2) data=fetch();
            if (phase==3) address=dp(fetch());
        } else if (phase==3) {
            data=read(dp(s.y));
            address=dp(s.x);
        }
        if (phase==length-1) data=alu(kind,read(address),data);
        if (phase==length && kind!=3) write(address,data);
        return;
    }
    if (phase==2) {
        if (mode==6) address=dp(s.x);
        else {
            const auto d=fetch();
            if (mode==4 || mode==20) address=dp(d+(mode==20 ? s.x : 0));
            else if (mode==7 || mode==23) pointer=dp(d+(mode==7 ? s.x : 0));
            else address=d;
        }
    }
    if (mode==7 || mode==23) {
        const unsigned first=mode==7 ? 4 : 3;
        if (phase==first) address=read(pointer);
        if (phase==first+1)
            address=uint16_t(address+(read(dp(pointer+1))<<8)+(mode==23 ? s.y : 0));
    } else if (phase==3 && (mode==5 || mode==21 || mode==22)) {
        address=uint16_t(address+(fetch()<<8)+(mode==5 ? 0 : mode==21 ? s.x : s.y));
    }
    if (kind==6) {
        if (phase==length-1) read(address,true);
        if (phase==length) write(address,s.a);
    } else if (phase==length) s.a=alu(kind,s.a,read(address));
}

void Cpu::word() {
    auto& s=state;
    if (phase==2) address=dp(fetch());
    if (phase==3) low=read(address,op==0xda);
    const auto next=dp(address+1);
    if (op==0xda) {
        if (phase==4) write(address,s.a);
        if (phase==5) write(next,s.y);
        return;
    }
    if (op==0x1a || op==0x3a) {
        if (phase==4) write(address,uint8_t(low+(op==0x1a ? -1 : 1)));
        if (phase==5) data=read(next);
        if (phase==6) {
            const auto result=uint16_t((data<<8)+low+(op==0x1a ? -1 : 1));
            write(next,uint8_t(result>>8));
            flag(N,result&0x8000);
            flag(Z,!result);
        }
        return;
    }
    if (phase!=length) return;
    const unsigned rhs=low+(read(next)<<8), lhs=s.a+(s.y<<8);
    const bool add=op==0x7a;
    unsigned result=rhs;
    if (op!=0xba) {
        result=add ? lhs+rhs : lhs-rhs;
        flag(C,add ? result>65535 : lhs>=rhs);
        if (op!=0x5a) {
            flag(H,add ? (lhs&4095)+(rhs&4095)>4095 : (lhs&4095)>=(rhs&4095));
            flag(V,(add ? ~(lhs^rhs) : lhs^rhs)&(lhs^result)&0x8000);
        }
    }
    flag(N,result&0x8000);
    flag(Z,!uint16_t(result));
    if (op!=0x5a) {
        s.a=uint8_t(result);
        s.y=uint8_t(result>>8);
    }
}

void Cpu::branch(bool taken) {
    const int offset=int8_t(fetch());
    if (taken) {
        state.pc=uint16_t(state.pc+offset);
        length+=2;
    }
}

void Cpu::control_flow() {
    auto& s=state;
    if (phase==2 && op!=0x1f && op!=0x3f && op!=0x4f && op!=0x5f) read(s.pc,true);
    const auto push=[&](uint8_t v){write(uint16_t(0x100+s.sp--),v);};
    const auto pull=[&](){return read(uint16_t(0x100+(++s.sp)));};
    if ((op&15)==1 || op==0x0f) {
        const bool brk=op==0x0f;
        if (phase==(brk ? 3u : 4u)) push(uint8_t(s.pc>>8));
        if (phase==(brk ? 4u : 5u)) push(uint8_t(s.pc));
        if (brk && phase==5) {
            push(s.psw);
            flag(B,true);
            flag(I,false);
        }
        const auto vector = uint16_t(brk ? 0xffde : 0xffde - 2 * (op >> 4));
        if (phase==7) low=read(vector);
        if (phase==8) s.pc=uint16_t(low+(read(vector+1)<<8));
        return;
    }
    if (op==0x6f || op==0x7f) {
        if (op==0x7f && phase==4) s.psw=pull();
        if (phase==length-1) low=pull();
        if (phase==length) s.pc=uint16_t(low+(pull()<<8));
        return;
    }
    if ((op&0x9f)==0x0d || (op&0x9f)==0x8e) {
        auto& reg=op&64 ? (op&32 ? s.y : s.x) : (op&32 ? s.a : s.psw);
        if (!(op&128) && phase==3) push(reg);
        if ((op&128) && phase==4) reg=pull();
        return;
    }
    if (phase==2) address=fetch();
    if (phase==3) address|=op==0x4f ? 0xff00 : uint16_t(fetch()<<8);
    if (op==0x1f) {
        if (phase==5) low=read(uint16_t(address+s.x));
        if (phase==6) s.pc=uint16_t(low+(read(uint16_t(address+s.x+1))<<8));
    } else {
        if (op!=0x5f) {
            if (phase==(op==0x4f ? 4u : 5u)) push(uint8_t(s.pc>>8));
            if (phase==(op==0x4f ? 5u : 6u)) push(uint8_t(s.pc));
        }
        if (phase==length) s.pc=address;
    }
}

void Cpu::memory() {
    auto& s=state;
    if ((op&31)==10) {
        if (phase==2) address=fetch();
        if (phase==3) {
            const auto high=fetch();
            address|=uint16_t((high&31)<<8);
            low=uint8_t(1<<(high>>5));
        }
        if (phase==4) data=read(address);
        if (phase!=length) return;
        const bool bit=(data&low)!=0, carry=(s.psw&C)!=0;
        switch (op>>5) {
        case 0: flag(C,carry||bit); break;
        case 1: flag(C,carry||!bit); break;
        case 2: flag(C,carry&&bit); break;
        case 3: flag(C,carry&&!bit); break;
        case 4: flag(C,carry!=bit); break;
        case 5: flag(C,bit); break;
        case 6: write(address,uint8_t(carry ? data|low : data&~low)); break;
        case 7: write(address,data^low); break;
        }
        return;
    }
    if (op==0xfa || op==0x8f) {
        if (phase==2) data=fetch();
        if (op==0xfa && phase==3) data=read(dp(data));
        if (phase==(op==0xfa ? 4u : 3u)) address=dp(fetch());
        if (op==0x8f && phase==4) read(address,true);
        if (phase==5) write(address,data);
        return;
    }
    if (op==0xaf || op==0xbf) {
        if (phase==2) read(s.pc,true);
        if (phase==3 && op==0xbf) s.a=nz(read(dp(s.x)));
        if (phase==4) {
            if (op==0xaf) write(dp(s.x),s.a);
            ++s.x;
        }
        return;
    }
    if (op==0x0e || op==0x4e) {
        if (phase==2) address=fetch();
        if (phase==3) address|=uint16_t(fetch()<<8);
        if (phase==4) data=read(address);
        if (phase==5) nz(uint8_t(s.a-read(address)));
        if (phase==6) write(address,uint8_t(op==0x0e ? data|s.a : data&~s.a));
        return;
    }
    if (phase==2) {
        const auto d=fetch();
        switch (op) {
        case 0x0c: case 0x2c: case 0x4c: case 0x6c: case 0x8c: case 0xac:
        case 0x1e: case 0x5e: case 0xc9: case 0xcc: case 0xe9: case 0xec:
            address=d;
            return;
        case 0xd9: case 0xf9: address=dp(d+s.y); return;
        default: address=dp(d+((op&31)==27 ? s.x : 0)); return;
        }
    }
    if (phase==3 && ((op&31)==12 || op==0x1e || op==0x5e || op==0xc9 || op==0xe9))
        address|=uint16_t(fetch()<<8);
    if ((op&15)==2 || (op<0xc0 && ((op&15)==11 || (op&31)==12))) {
        if (phase==length-1) data=read(address);
        if (phase==length) {
            if ((op&15)==2) {
                const int mask=1<<(op>>5);
                write(address,uint8_t(op&16 ? data&~mask : data|mask));
            } else write(address,modify(data));
        }
        return;
    }
    auto& reg=(op==0x1e || op==0x3e || (op>=0xc0 && (op&15)<=9)) ? s.x : s.y;
    if (op<0xc0) {
        if (phase==length) alu(3,reg,read(address));
    } else if (op<0xe0) {
        if (phase==length-1) read(address,true);
        if (phase==length) write(address,reg);
    } else if (phase==length) reg=nz(read(address));
}

void Cpu::implied() {
    if (phase==2) read(state.pc,true);
    if (phase!=length) return;
    auto& s=state;
    switch (op) {
    case 0x00: break;
    case 0x20: flag(P,false); break;
    case 0x40: flag(P,true); break;
    case 0x60: flag(C,false); break;
    case 0x80: flag(C,true); break;
    case 0xa0: flag(I,true); break;
    case 0xc0: flag(I,false); break;
    case 0xe0: flag(V|H,false); break;
    case 0xed: s.psw^=C; break;
    case 0x1d: s.x=nz(uint8_t(s.x-1)); break;
    case 0x3d: s.x=nz(uint8_t(s.x+1)); break;
    case 0x5d: s.x=nz(s.a); break;
    case 0x7d: s.a=nz(s.x); break;
    case 0x9d: s.x=nz(s.sp); break;
    case 0xbd: s.sp=s.x; break;
    case 0xdc: s.y=nz(uint8_t(s.y-1)); break;
    case 0xfc: s.y=nz(uint8_t(s.y+1)); break;
    case 0xdd: s.a=nz(s.y); break;
    case 0xfd: s.y=nz(s.a); break;
    case 0x9f: s.a=nz(uint8_t((s.a<<4)|(s.a>>4))); break;
    case 0x9e: {
        unsigned acc=(s.y<<8)|s.a, divisor=s.x<<9;
        flag(H,(s.y&15)>=(s.x&15));
        for (int i=0;i<9;++i) {
            acc=((acc<<1)&0x1ffff)|(acc>>16);
            if (acc>=divisor) acc^=1;
            if (acc&1) acc=(acc-divisor)&0x1ffff;
        }
        flag(V,acc&256);
        s.y=uint8_t(acc>>9);
        s.a=nz(uint8_t(acc));
        break;
    }
    case 0xcf: {
        const unsigned product=s.y*s.a;
        s.a=uint8_t(product);
        s.y=nz(uint8_t(product>>8));
        break;
    }
    case 0xbe: case 0xdf: {
        const bool add=op==0xdf;
        const bool adjust=(s.a&15)>9 || bool(s.psw&H)==add;
        if (s.a>0x99 || bool(s.psw&C)==add) {
            s.a=uint8_t(s.a+(add ? 96 : -96));
            flag(C,add);
        }
        s.a=nz(uint8_t(s.a+(adjust ? (add ? 6 : -6) : 0)));
        break;
    }
    case 0xef: case 0xff: stopped=true; break;
    default: s.a=modify(s.a); break;
    }
}

void Cpu::execute() {
    auto& s=state;
    const auto column=op&15;
    if ((op&31)==16) {
        constexpr unsigned flags[]={N,V,C,Z};
        if (phase==2) branch(bool(s.psw&flags[op>>6])==bool(op&32));
    } else if (op==0x2f) {
        if (phase==2) {
            const int offset=int8_t(fetch());
            s.pc=uint16_t(s.pc+offset);
        }
    } else if (op==0xfe) {
        if (phase==2) read(s.pc,true);
        if (phase==4) branch(--s.y!=0);
    } else if (column==3 || op==0x2e || op==0x6e || op==0xde) {
        const unsigned operand=op==0xde ? 4 : 3;
        if (phase==2) address=dp(fetch()+(op==0xde ? s.x : 0));
        if (phase==operand) data=read(address);
        if (op==0x6e && phase==4) write(address,--data);
        if (phase==operand+2) {
            if (column==3) branch(bool(data&(1<<(op>>5)))!=bool(op&16));
            else branch(op==0x6e ? data!=0 : data!=s.a);
        }
    } else if (column==1 || (column==15 && op<=0x7f) ||
               (op&0x9f)==0x0d || (op&0x9f)==0x8e) control_flow();
    else if (column==0 || (op&31)==28 || (op&31)==29 ||
             op==0x9e || op==0x9f || op==0xbe || op==0xcf || op==0xdf ||
             op==0xed || op==0xef || op==0xff) implied();
    else if (op==0x8d || op==0xcd) (op==0x8d ? s.y : s.x)=nz(fetch());
    else if (op==0xad || op==0xc8) alu(3,op==0xad ? s.y : s.x,fetch());
    else if ((op&31)==26 && op!=0xfa) word();
    else if ((column>=4 && column<=7) || (op<0xc0 && (column==8 || column==9)) || op==0xe8)
        arithmetic();
    else memory();
}
}
