// SPDX-License-Identifier: BSD-2-Clause
// Adapted from 98fmplayer fmdriver_fmp.c / .h and ppz8.c / .h, revision 4fa914e4b2b994cb3ccf92d571a20a7cdf1fe36a.
// C++ cycle scheduler, immutable streams, independent repeats, active slot tracking
// and immediate FM3 mode writes. PPZ8 uses bounded PVI2 decoding, linear
// interpolation with sample-unit loop boundaries and a synchronous float queue.
// PPZ8 and extended PDZF commands share the bounded OPNA timer scheduler.
// BSD 2-Clause License
//
// Copyright (c) 2016, Takamichi Horikawa
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// * Redistributions of source code must retain the above copyright notice, this
//   list of conditions and the following disclaimer.
//
// * Redistributions in binary form must reproduce the above copyright notice,
//   this list of conditions and the following disclaimer in the documentation
//   and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#include "fmp.hpp"

namespace vgm {
Result<std::unique_ptr<Ppz8>> Ppz8::create(const PpzBank& bank, std::span<const uint8_t> wave,
                                            size_t budget, uint16_t gain) {
    const size_t count=*std::ranges::max_element(bank.boundary);
    if (!count || count/2>wave.size())
        return Diagnostic{ErrorCode::invalid_input,"missing PPZ8 waveform data",{},{}};
    if (budget<sizeof(Ppz8) || wave.size()>budget-sizeof(Ppz8) ||
        count>(budget-sizeof(Ppz8)-wave.size())/sizeof(int16_t))
        return Diagnostic{ErrorCode::overflow,"PPZ8 memory limit",{},{}};
    return std::unique_ptr<Ppz8>(new Ppz8(bank,wave,count,gain));
}

Ppz8::Ppz8(const PpzBank& index, std::span<const uint8_t> wave, size_t count, uint16_t scale)
    : StereoVoices({"1","2","3","4","5","6","7","8"}),bank(index),decoded(count),gain(scale) {
    constexpr int factor[]{57,57,57,57,77,102,128,153};
    for (size_t i=0;i<128 && bank.boundary[i+1];++i) {
        int predictor=0,step=127;
        for (size_t n=bank.boundary[i];n<bank.boundary[i+1];++n) {
            const int code=(wave[n/2] >> (n%2 ? 0 : 4))&15;
            const int delta=(2*(code&7)+1)*step/8;
            predictor=std::clamp(predictor+(code&8 ? -delta : delta),-32768,32767);
            decoded[n]=int16_t(predictor);
            step=std::clamp(step*factor[code&7]/64,127,24576);
        }
    }
}

void Ppz8::reset() {
    voices={};
    frame=queued=0;
    reset_frames();
}

Status Ppz8::start(unsigned id, uint8_t instrument, uint32_t loop, uint32_t end) {
    if (instrument>=128 || !bank.boundary[instrument+1])
        return Diagnostic{ErrorCode::unsupported,"unregistered PPZ8 waveform",{},{}};
    const auto length=bank.boundary[instrument+1]-bank.boundary[instrument];
    if (end==UINT32_MAX) end=length;
    if (loop!=UINT32_MAX && (loop>=end || end>length))
        return Diagnostic{ErrorCode::invalid_input,"invalid PPZ8 loop",{},{}};
    auto& v=voices[id];
    v.instrument=instrument;
    v.phase=0;
    v.loop=loop;
    v.end=loop==UINT32_MAX ? length : end;
    return {};
}

void Ppz8::speed(unsigned id, uint32_t value) {
    voices[id].step=uint64_t(value)*15974*2/62400;
}

vgm_voice_state_v1 Ppz8::state(uint32_t id) const {
    const auto& v=voices[id];
    const auto now=*cycle_time(frame,62400,1);
    vgm_voice_state_v1 s{};
    s.struct_size=sizeof(s);
    s.time={now.tick,now.frac,0};
    s.kind=VGM_VOICE_PCM;
    s.valid_fields=VGM_VOICE_ACTIVE|VGM_VOICE_LEVEL|VGM_VOICE_PAN;
    s.active=v.end!=0;
    s.level=v.volume;
    s.pan_mask=(v.pan && v.pan<9 ? 1u : 0u) | (v.pan>1 ? 2u : 0u);
    if (s.active) {
        s.valid_fields|=VGM_VOICE_INSTRUMENT|VGM_VOICE_POSITION;
        s.instrument=v.instrument;
        s.sample_position=v.phase>>16;
    }
    return s;
}

bool Ppz8::generate(uint64_t end) {
    if (end>frame && end-frame>ppz_capacity-queued) return false;
    while (frame<end) {
        auto* peaks=next_frame();
        if (peaks) *peaks={};
        int left=0,right=0;
        for (unsigned i=0;i<voices.size();++i) {
            auto& v=voices[i];
            if (!v.end) continue;
            if (v.volume && v.pan) {
                const auto base=bank.boundary[v.instrument];
                const auto pos=uint32_t(v.phase>>16);
                const auto next=pos+1==v.end ? v.loop : pos+1;
                const int a=decoded[base+pos], b=next==UINT32_MAX ? 0 : decoded[base+next];
                const int frac=int(v.phase&65535);
                int value=(a*(65536-frac)+b*frac)>>16;
                value>>=7-v.volume/2;
                if (!(v.volume&1)) value=(value*0xb505)>>16;
                value=(value*gain)>>15;
                const int l=(value*std::min(4,9-v.pan))>>2;
                const int r=(value*std::min(4,v.pan-1))>>2;
                if (peaks) (*peaks)[i]={l,r};
                if (!(muted&(1u<<i))) { left+=l; right+=r; }
            }
            v.phase+=v.step;
            const auto limit=uint64_t(v.end)<<16;
            if (v.phase>=limit) {
                if (v.loop==UINT32_MAX) v.end=0;
                else {
                    const auto begin=uint64_t(v.loop)<<16;
                    v.phase=begin+(v.phase-limit)%(limit-begin);
                }
            }
        }
        samples[2*queued]=left/32768.f;
        samples[2*queued+1]=right/32768.f;
        ++queued;
        ++frame;
    }
    return true;
}

size_t Ppz8::drain(std::span<float> out) {
    const size_t frames=out.size()/2;
    if (out.size()%2 || frames>ppz_capacity) return 0;
    if (frames>queued && !generate(frame+(frames-queued))) return 0;
    std::copy_n(samples.begin(),out.size(),out.begin());
    queued-=frames;
    consume(frames,queued);
    if (frames && queued) std::move(samples.begin()+out.size(),samples.begin()+out.size()+2*queued,samples.begin());
    return out.size();
}

namespace {
struct Lfo {
    uint8_t delay{}, speed{}, depth{}, shape{}, wait{}, step{}, left{};
    int rate{}, amount{}, delta{};
    bool enabled{};
    void reset(bool pitch) {
        wait=delay;
        step=pitch ? 1 : speed;
        left=pitch ? uint8_t(depth/2) : depth;
        amount=0;
        delta=rate;
        if (pitch && shape!=0) delta=int16_t(rate*depth);
        if (pitch && shape==4) { delta >>= 1; left=1; }
        if (pitch && shape==6) delta=0;
    }
    bool due() {
        if (!enabled || !delay || --wait) return false;
        wait=1;
        if (--step) return false;
        step=speed;
        return true;
    }
    int movement(uint8_t& random) {
        if (!due()) return 0;
        if (shape==6) {
            unsigned r=random;
            random=uint8_t((r>>1)|((((r>>7)^(r>>5)^(r>>4)^(r>>3)^1)&1)<<7));
            int old=delta;
            delta=rate/2-int((r*left)%unsigned(rate));
            left=uint8_t(r);
            return delta-old;
        }
        if (shape==3) {
            if (!left) return 0;
            --left;
            return rate;
        }
        int result=delta;
        if (shape==2) {
            if (left) result >>= 1;
            left=0;
            delta=-delta;
        } else if (shape==1) {
            result=rate;
            if (!--left) { left=depth; result-=delta; }
        } else if (!--left) {
            left=shape==4 ? 2 : depth;
            delta=-delta;
        }
        return result;
    }
};
uint32_t ppz_pitch(unsigned note, int64_t diff=0) {
    constexpr unsigned base[]{0x8000,0x87a6,0x8fb3,0x9838,0xa146,0xaade,
                              0xb4ff,0xbfcc,0xcb34,0xd747,0xe418,0xf1a5};
    int oct=int(note/12);
    auto speed=oct>4 ? base[note%12]<<(oct-4) : base[note%12]>>(4-oct);
    return uint32_t(speed+diff*64+(oct>5 ? diff*(1<<(oct-5)) : diff>>(5-oct)));
}

enum class Route { opna, ordinary, pdzf };
struct Part {
    Route route{};
    uint8_t voice{}, instrument{}, tone{}, balance{5};
    uint32_t loop=UINT32_MAX, end=UINT32_MAX;
    int64_t slide{}, vibrato{};
    enum { silent, attack, decay, release } stage{};
    uint8_t countdown{};
    int attenuation{};
    void loop_points(const uint8_t* data) {
        if (route!=Route::pdzf) return;
        const unsigned a=data[0]*256u+data[1], b=data[2]*256u+data[3];
        switch (lfo[2].depth) {
        case 0:
            loop=a==65535 ? UINT32_MAX : a;
            end=b==65535 ? UINT32_MAX : b;
            break;
        case 1: loop=(a<<16)|b; break;
        case 2: end=(a<<16)|b; break;
        }
    }
    unsigned laps{};
    Lfo amp, wave;
    std::array<Lfo,3> lfo{};
    uint8_t hw_count{}, hw_delay{}, hw_freq{}, sensitivity{};
    std::array<uint8_t,6> env{255,255,255,255,0,10};
    int amplitude{}, phase{}, bend_rate{};
    uint8_t target{}, bend_delay{}, bend_speed{}, bend_count{};
    bool retrigger{}, bending{};
    const FmpSample* sample{};
    unsigned left{};
    size_t pos{}, last{};
    uint8_t channel{}, mask{}, note{}, transpose{}, length{}, gate{1}, ratio{8};
    uint8_t delay{}, onset{}, volume{26}, level{26}, pan{0xc0}, carriers{};
    uint16_t pitch{}, previous{};
    int detune{};
    bool needs_bank{}, waiting{}, tie{}, slur{}, held{}, rest{true}, keyed{}, trigger{};
    std::array<uint8_t,4> tl{}, relative{};
    std::vector<uint8_t> repeats;
};

class FmpMachine final : public Machine {
    const FmpLayout layout;
    const std::vector<uint8_t> bytes, wave;
    std::unique_ptr<Ppz8> pcm;
    struct Drum {
        bool enabled{};
        uint8_t low{}, high{}, pan{}, note{};
    };
    std::array<Drum,2> groups{};
    FmpProgress progress;
    std::array<Part,14> parts;
    // File order is different from driver service order, especially on format 1.
    std::array<size_t,14> order{};
    size_t cursor{}, slot{}, source{};
    bool boot{}, begin{}, done{}, split{};
    uint8_t keys{}, algorithm{}, tempo{}, reload{}, control{};
    std::array<int,4> offsets{};
    // One command per dispatch. A full FM tone writes at most 33 registers.
    std::array<BusWrite,40> pending{};
    size_t count{}, read{};
    uint64_t period{};
    int rhythm_level{};
    uint8_t mixer{}, random{};
    const bool defer_ppz, mute_disabled_ssg;
    std::array<uint8_t,3> ssg_level{};
    unsigned muted_ssg{};
    std::array<uint8_t,6> drums{};
    bool small() const { return layout.version <= 0x29; }
    bool fm3() const { return slot == 2 || slot >= 11; }
    FmpKind kind() const { return layout.parts[slot].kind; }
    uint16_t word(size_t at) const { return uint16_t(bytes[at] | bytes[at+1]<<8); }
    Diagnostic error(const char* message, ErrorCode code = ErrorCode::unsupported) const {
        return {code,std::string(message)+" (part "+std::to_string(slot+1)+")",
                FilePosition{source,0,0},{},bytes[source]};
    }
    void emit(unsigned reg, unsigned value) {
        if (reg == 0x26) reload = uint8_t(value);
        if (reg == 0x27) control = uint8_t(value);
        pending.at(count++) = {{ChipId::ym2608,0},Variant::standard,
            {WriteKind::port,reg>>8,reg&255,value&255,8},source};
    }
    void timer() {
        emit(0x26,tempo);
        emit(0x27,split ? 0x6a : 0x2a);
    }
    void fm(const Part& p, unsigned reg, unsigned value) {
        emit(reg+(p.channel&3)+(p.channel&4 ? 256 : 0),value);
    }
    void key(Part& p, bool on) {
        p.keyed = on;
        if (fm3()) {
            if (on) keys |= uint8_t(~p.mask & 0xf0);
            else keys &= uint8_t(p.mask | 15);
            emit(0x28,keys | 2);
        } else emit(0x28,p.channel | (on ? 0xf0 : 0));
    }
    void route(Part& p) {
        if (!pcm) return;
        Route next=Route::opna;
        if (kind()==FmpKind::ssg) {
            unsigned both=9u<<p.channel;
            if ((mixer&both)==both) next=Route::ordinary;
            else if (layout.pdzf && !p.env[0] && !p.env[1]) next=Route::pdzf;
        } else if (slot>=11 && layout.pdzf && p.mask==255) next=Route::pdzf;
        if (next==p.route) return;
        if (p.route!=Route::opna) pcm->stop(p.voice);
        else if (kind()==FmpKind::ssg) emit(8+p.channel,0);
        p.stage=Part::silent;
        p.keyed=p.held=false;
        p.previous=0;
        p.amplitude=0;
        p.route=next;
    }
    void slots(Part& p, uint8_t mask) {
        const bool enable = mask != 0xff;
        if (!enable) key(p,false);
        p.mask = mask;
        route(p);
        if (enable != split) {
            split = enable;
            emit(0x27,split ? 0x6a : 0x2a);
        }
    }
    void levels(const Part& p, bool all=false) {
        for (unsigned i=0; i<4; ++i) {
            if (p.mask & (1u<<i)) continue;
            bool carrier = (p.carriers & (1u<<i)) != 0;
            if (!carrier && !all) continue;
            int base = carrier ? std::clamp(int(p.level)-8,0,127) : p.tl[i];
            int tl = std::clamp(base-int8_t(p.relative[i]),0,127);
            if (carrier && (all || (layout.version&15) >= 6)) tl = std::min(127,tl+p.tl[i]);
            fm(p,0x40+i*4,unsigned(tl));
        }
    }
    void tone(Part& p, unsigned index) {
        const size_t at = layout.fm+25*index;
        for (unsigned s=0; s<4; ++s) {
            if (!(p.mask & (1u<<s))) fm(p,0x80+4*s,15);
            p.tl[s] = bytes[at+4+s];
        }
        p.relative = {};
        for (unsigned i=0; i<24; ++i)
            if (!(p.mask & (1u<<(i%4)))) fm(p,0x30+4*i,bytes[at+i]);
        uint8_t alg = bytes[at+24];
        if (fm3()) {
            if (p.mask & 1) alg = uint8_t((alg&0x38)|algorithm);
            algorithm = alg&7;
        }
        fm(p,0xb0,alg);
        constexpr uint8_t carriers[]{8,8,8,8,12,14,14,15};
        p.carriers = carriers[alg&7];
        levels(p);
    }
    static uint16_t frequency(unsigned note) {
        constexpr unsigned table[]{618,655,694,735,779,825,874,926,981,1040,1102,1167};
        return uint16_t(table[note%12]+(note/12)*2048);
    }
    void pitch(Part& p) {
        if (p.bending || (layout.flags&4)) {
            unsigned n=p.pitch&0x7ff;
            if (n>0x4d3) p.pitch=uint16_t(p.pitch+2048-617);
            else if (n<618) {
                p.pitch=uint16_t(p.pitch-2048+617);
                if (p.pitch&0x8000) p.pitch=512;
            }
        }
        uint16_t freq = uint16_t(p.pitch+p.detune);
        if (p.previous == freq) return;
        p.previous = freq;
        if (fm3() && split) {
            constexpr unsigned high[]{0xad,0xac,0xae,0xa6}, index[]{0,2,1,3};
            for (unsigned i=0; i<4; ++i) {
                if (p.mask & (1u<<i)) continue;
                unsigned value = uint16_t(freq+offsets[index[i]]);
                emit(high[i],value>>8);
                emit(high[i]-4,value);
            }
        } else {
            fm(p,0xa4,freq>>8);
            fm(p,0xa0,freq);
        }
    }
    static uint16_t ssg_pitch(const Part& p, unsigned note) {
        constexpr int table[]{0xee8,0xe12,0xd48,0xc89,0xbd5,0xb2b,0xa8a,0x9f3,0x964,0x8dd,0x85e,0x7e6};
        return uint16_t(table[note%12]+p.detune);
    }
    void volume(Part& p, int v) {
        p.volume = uint8_t(v);
        if (kind()==FmpKind::fm) { p.level=p.volume; levels(p); }
        if (kind()==FmpKind::adpcm) emit(0x10b,p.volume);
    }
    void off(Part& p, bool gate) {
        if (p.route==Route::ordinary) {
            if (gate) pcm->volume(p.voice,0);
        } else if (p.route==Route::pdzf) {
            uint8_t release=uint8_t(p.lfo[1].delay-2);
            if (p.lfo[1].enabled && release && p.stage!=Part::silent) {
                if (p.stage!=Part::release) {
                    p.stage=Part::release;
                    p.countdown=release;
                }
            } else {
                pcm->stop(p.voice);
                p.stage=Part::silent;
            }
        } else if (kind()==FmpKind::fm) key(p,false);
        if (kind()==FmpKind::adpcm && gate) { emit(0x100,0); emit(0x100,1); }
        if (kind()==FmpKind::ssg && !p.env[5]) p.amplitude=0;
        p.keyed = p.held = p.trigger = false;
    }
    void start_note(Part& p) {
        if (layout.flags&1) {
            const auto n = uint8_t(p.left);
            unsigned shift = n<16 ? 3 : 0;
            p.gate = uint8_t(n-(uint8_t(((n<<shift)>>3)*p.ratio)>>shift));
        }
        p.trigger = true;
    }
    void envelope(Part& p) {
        int peak = 256*(p.volume-1)/p.volume;
        if (p.trigger && !p.held) {
            p.amplitude = std::min(peak,int(p.env[0]));
            p.phase = 0;
        }
        if (!p.keyed) p.amplitude = std::max(0,p.amplitude-p.env[5]);
        else {
            if (p.phase==0) {
                p.amplitude = std::min(peak,p.amplitude+p.env[1]);
                if (p.amplitude==peak) ++p.phase;
            }
            if (p.phase==1) {
                const int sustain = std::min(peak,int(p.env[3]));
                p.amplitude = std::max(sustain,p.amplitude-p.env[2]);
                if (p.amplitude==sustain) ++p.phase;
            }
            if (p.phase==2) p.amplitude = std::max(0,p.amplitude-p.env[4]);
        }
        const auto level=uint8_t(unsigned(p.amplitude*p.volume)>>8);
        ssg_level[p.channel]=level;
        emit(8+p.channel,(muted_ssg & (1u<<p.channel)) ? 0 : level);
        auto value = uint16_t(unsigned(p.pitch)>>(p.note/12));
        if (value!=p.previous) {
            emit(2u*p.channel,value);
            emit(2u*p.channel+1,value>>8);
            p.previous=value;
        }
    }
    void sample(Part& p) {
        constexpr unsigned delta[]{
            0xdb22,0xdd53,0xdfa6,0xe21c,0xe4b7,0xe777,0xea65,0xed7f,0xf0c8,0xf443,0xf7f4,0xfbdc,
            0,0x463,0x909,0xdf6,0x132d,0x1864,0x1e8a,0x24bd,0x2b4e,0x3244,0x39a3,0x4173,
            0x49ba,0x527e,0x5bc8,0x65a0,0x700d,0x7b19,0x86cc,0x9336,0xa057,0xae42,0xbd01,0xcca2,
            0xc8b4,0xc9cc,0xcaf5,0xcc30,0xcd7e,0xcedf,0xd056,0xd1e3,0xd387,0xd544,0xd71c,0xd911
        };
        emit(0x100,0); emit(0x100,1);
        if (p.sample->suppressed) return;
        emit(0x101,p.pan|2);
        emit(0x102,p.sample->start); emit(0x103,p.sample->start>>8);
        emit(0x104,p.sample->end); emit(0x105,p.sample->end>>8);
        unsigned det = uint16_t(p.detune);
        unsigned hz = p.sample->delta+delta[(p.note+12)%48]+(det>>8)+(det<<8);
        emit(0x109,hz); emit(0x10a,hz>>8); emit(0x100,0xa0);
    }
    Status update_pcm(Part& p) {
        const auto id=p.voice;
        const bool pdzf=p.route==Route::pdzf;
        auto& q=p.lfo[1];
        if (p.trigger && (!pdzf || !p.keyed)) {
            auto d=pdzf ? pcm->start(id,p.instrument,p.loop,p.end) : pcm->start(id,p.tone);
            if (d) return error(d->message.c_str(),d->code);
            p.stage=Part::attack;
            p.countdown=q.depth;
            p.attenuation=0;
        }
        if (p.trigger) {
            pcm->pan(id,pdzf ? p.balance : 5);
            p.keyed=true;
            p.slide=p.vibrato=0;
            p.trigger=false;
        }
        // Only P modulates PDZF pitch. Q controls the envelope and R the patch.
        if (pdzf) {
            p.vibrato+=p.lfo[0].movement(random);
            pcm->speed(id,ppz_pitch(p.note,p.detune+p.slide+p.vibrato));
            if (q.enabled) {
                if (p.stage==Part::attack && !p.countdown--) {
                    p.attenuation=q.rate;
                    p.stage=Part::decay;
                    p.countdown=q.speed;
                } else if ((p.stage==Part::release || (p.stage==Part::decay && q.speed))
                           && !--p.countdown) {
                    --p.attenuation;
                    p.countdown=p.stage==Part::release ? uint8_t(q.delay-2) : q.speed;
                }
                if (p.attenuation<=-15) {
                    pcm->stop(id);
                    p.stage=Part::silent;
                }
            }
        } else {
            if (!p.keyed) return {};
            unsigned octave=p.note/12;
            if (octave) {
                unsigned value=p.pitch;
                value=octave>4 ? value<<(octave-4) : value>>(4-octave);
                pcm->speed(id,value+uint32_t(p.detune*64));
            }
        }
        int level=kind()==FmpKind::ssg ? p.volume-1 : (127-p.volume)&15;
        pcm->volume(id,uint8_t(std::clamp(level+(pdzf && q.enabled ? p.attenuation : 0),0,15)));
        return {};
    }
    Status update(Part& p) {
        if (kind()==FmpKind::rhythm) return {};
        if (p.needs_bank) {
            if (p.trigger) return error("unsupported FMP PPZ8 channel");
            return {};
        }
        if (p.route!=Route::opna) return update_pcm(p);
        if (p.trigger) p.keyed=true;
        if (kind()==FmpKind::fm) {
            pitch(p);
            if (p.trigger) key(p,true);
        } else if (kind()==FmpKind::ssg) envelope(p);
        else if (p.trigger && !p.held) sample(p);
        p.trigger=false;
        modulate(p);
        return {};
    }
    void reset_lfo(Part& p) {
        for (auto& l : p.lfo) l.reset(true);
        if (kind()!=FmpKind::fm || p.route!=Route::opna) return;
        if (p.wave.enabled && (p.wave.shape&128)) {
            p.wave.reset(false);
            for (unsigned i=0; i<4; ++i)
                if (p.wave.shape&(1u<<i)) fm(p,0x40+4*i,p.tl[i]);
        }
        if (p.amp.enabled || p.volume!=p.level) {
            p.level=p.volume;
            levels(p,true);
        }
        p.amp.reset(false);
        p.hw_count=p.hw_delay;
    }
    void modulate(Part& p) {
        if (kind()==FmpKind::adpcm) return;
        for (auto& l : p.lfo) p.pitch=uint16_t(p.pitch+l.movement(random));
        if (kind()!=FmpKind::fm) return;
        if ((p.hw_freq&4) && p.hw_count && !--p.hw_count) {
            emit(0x22,p.hw_freq);
            p.pan=uint8_t((p.pan&0xc0)|p.sensitivity);
            fm(p,0xb4,p.pan);
        }
        auto& w=p.wave;
        if (w.due()) {
            w.amount=int8_t(w.amount+w.delta);
            for (unsigned i=0; i<4; ++i)
                if (w.shape&(1u<<i)) fm(p,0x40+4*i,unsigned(std::clamp(p.tl[i]+w.amount,0,127)));
            if (!--w.left) { w.left=w.depth; w.delta=-w.delta; }
        }
        auto& a=p.amp;
        if (a.due()) {
            p.level=uint8_t(std::clamp(p.level+a.delta,0,127));
            if (p.retrigger) key(p,false);
            levels(p);
            if (p.retrigger) {
                key(p,true);
                a.step=a.left;
                a.left=a.speed==a.step ? a.depth : a.speed;
            } else if (!--a.left) { a.left=a.depth; a.delta=-a.delta; }
        }
    }
    void bend(Part& p) {
        if (!p.bending || --p.bend_delay) return;
        p.bend_delay=1;
        if (--p.bend_count) return;
        p.bend_count=p.bend_speed;
        if (!p.bend_rate) return;
        const bool ssg = kind()==FmpKind::ssg;
        if (p.route==Route::pdzf) {
            const int rate=ssg ? -p.bend_rate : p.bend_rate;
            p.slide+=rate;
            auto next=ppz_pitch(p.note,p.slide);
            if (rate>0 ? next>ppz_pitch(p.target) : next<ppz_pitch(p.target)) {
                p.note=p.target;
                p.slide=0;
                p.bending=false;
            }
            return;
        }
        auto next=uint16_t(p.pitch+p.bend_rate);
        int value=next>>(ssg ? p.note/12 : 0);
        int target=ssg ? ssg_pitch(p,p.target)>>(p.target/12) : frequency(p.target);
        if (p.bend_rate>0 ? value<target : value>target) p.pitch=next;
        else {
            p.note=p.target;
            p.pitch=ssg ? ssg_pitch(p,p.note) : frequency(p.note);
            p.bending=false;
        }
    }
    Status reset() override {
        parts = {};
        groups={};
        if (pcm) pcm->reset();
        progress = FmpProgress(layout);
        cursor = slot = source = read = count = 0;
        period = 0;
        random=0;
        rhythm_level=60;
        mixer=0x38;
        muted_ssg=0;
        ssg_level={};
        drums.fill(0xdc);
        split = done = false;
        boot = begin = true;
        keys = algorithm = control = 0;
        tempo = reload = 0xca;
        offsets = {};
        order = {0,1,2,3,4,5,10,6,7,8,11,12,13,9};
        for (size_t i=0; i<parts.size(); ++i) {
            if (!progress.playing(i)) continue;
            auto& p = parts[i];
            auto& spec = layout.parts[i];
            p.pos = p.last = spec.start;
            p.length = layout.bar/4;
            p.channel = uint8_t(i>=11 ? 2 : spec.kind==FmpKind::ssg ? i-(small()?3:6) : i>=3 ? i+1 : i);
            if (i>=11) {
                p.mask=0xff;
                p.voice=uint8_t(i-8);
                if (pcm && layout.pdzf) p.route=Route::pdzf;
            } else if (spec.kind==FmpKind::ssg) p.voice=p.channel;
            if (spec.kind==FmpKind::ssg) p.volume=14;
            if (spec.kind==FmpKind::adpcm) { p.volume=128; p.gate=0; }
            // Only the count byte of each repeat is mutated, independently per stream.
            p.repeats.assign(bytes.begin()+spec.start,bytes.begin()+spec.end);
        }
        return {};
    }
    void init() {
        emit(7,0x38); emit(0x29,0x83); emit(0x10,0xbf);
        emit(0x100,0x21); emit(0x101,2); emit(0x27,0x30);
        emit(0x11,0x3c);
        for (unsigned i=0; i<6; ++i) emit(0x18+i,0xdc);
        emit(0x10b,128); emit(0x101,0xc2);
        timer();
    }
    void advance() { ++cursor; begin = true; }
    Status command(Part& p);
    Status service(Part& p);
    Result<BusStep> dispatch(uint64_t cycle) override {
        if (pcm && !pcm->advance_to(cycle))
            return error("PPZ8 queue overflow",ErrorCode::overflow);
        if (read < count) return BusStep{0,pending[read++],0};
        read = count = 0;
        if (done) return BusStep{};
        if (boot) {
            init();
            boot = false;
            cursor = order.size();
        } else if (cursor == order.size()) {
            if (measuring && std::ranges::all_of(order,[&](size_t i) {
                    return !progress.playing(i) || parts[i].laps >= 2;
                })) return BusStep{};
            if ((control & 0x0a) != 0x0a) return error("FMP Timer B stopped");
            if (std::none_of(order.begin(),order.end(),[&](size_t i) {
                    return progress.playing(i) && !parts[i].waiting;
                })) return error("FMP synchronization stalled",ErrorCode::invalid_input);
            ++cursor;
            return BusStep{period ? period : 2304u*(256u-reload),{},0};
        } else if (cursor > order.size()) {
            // Automatic reload precedes interrupt service, including tempo changes.
            period = 2304u*(256u-reload);
            cursor = source = 0;
            timer();
        } else {
            slot = order[cursor];
            auto& p = parts[slot];
            if (!progress.playing(slot) || p.waiting) advance();
            else if (auto d = service(p)) return std::move(*d);
        }
        return BusStep{0,{},1};
    }
public:
    SynchronousVoices* monitor() override { return pcm.get(); }
    size_t drain(std::span<float> out) override { return pcm ? pcm->drain(out) : 0; }
    std::span<const uint8_t> opna_ram() const override { return wave; }
    FmpMachine(FmpLayout f, std::span<const uint8_t> data, const Limits& limits,
               std::span<const uint8_t> ram, std::unique_ptr<Ppz8> device, Mode playback_mode)
        : Machine(7987200,1,{10,0,limits.same_tick}),layout(std::move(f)),
          bytes(data.begin(),data.end()),wave(ram.begin(),ram.end()),pcm(std::move(device)),progress(layout),
          defer_ppz(!small() && playback_mode==Mode::compatibility && layout.ppz.empty() && (layout.flags&2)),
          mute_disabled_ssg(small() && playback_mode==Mode::compatibility) { reset(); }
};

Status FmpMachine::service(Part& p) {
    if (begin) {
        source = p.last;
        begin = false;
        if (p.left) {
            if (kind()!=FmpKind::rhythm) {
                if (p.onset && !--p.onset) start_note(p);
                if (!p.tie && !p.rest && p.left==p.gate) off(p,true);
            }
            bend(p);
            if (--p.left) {
                if (auto d=update(p)) return d;
                advance();
                return {};
            }
            if (!p.tie) p.bending=false;
            p.held = p.tie;
            if (!p.tie && p.keyed) off(p,false);
            p.tie = false;
        }
    }
    source = p.last = p.pos;
    return command(p);
}

Status FmpMachine::command(Part& p) {
    auto byte = [&]() { return bytes[p.pos++]; };
    const auto op = byte();
    const bool rhythm = kind()==FmpKind::rhythm;
    const bool fm_part = kind()==FmpKind::fm;
    const bool ssg = kind()==FmpKind::ssg;
    const auto& spec = layout.parts[slot];
    if (op==(rhythm ? 0x93 : 0x74)) {
        done = progress.finish(slot)==FmpProgress::stopped;
        if (progress.playing(slot)) {
            if (measuring) ++p.laps;
            p.pos = spec.loop;
        }
        else {
            if (!rhythm) off(p,false);
            if (p.route!=Route::opna) pcm->stop(p.voice);
            if (ssg) {
                ssg_level[p.channel]=0;
                emit(8+p.channel,0);
            }
            advance();
        }
        return {};
    }
    if (op==(rhythm ? 0x91 : 0x64)) {
        auto& counter = p.repeats[source+1-spec.start];
        if (--counter) p.pos = source+4-word(source+2);
        else { counter = bytes[source+4]; p.pos = source+5; }
        return {};
    }
    if (op==(rhythm ? 0x92 : 0x65)) {
        const size_t dest = source+3+word(source+1);
        auto& counter = p.repeats[dest-4-spec.start];
        if (counter==1) {
            counter = bytes[dest-1];
            p.pos = dest;
        } else p.pos = source+3;
        return {};
    }
    if (rhythm) {
        if (op<128) {
            emit(0x10,op&63);
            if (pcm && layout.pdzf) for (unsigned i=0;i<6;++i) {
                const auto& g=groups[i&1];
                if (!(op&(1u<<i)) || (drums[i]&0xc0) || !g.enabled) continue;
                // Both groups share one channel. The lowest eligible drum wins.
                if (auto d=pcm->start(6,drums[i]&16 ? g.high : g.low))
                    return error(d->message.c_str(),d->code);
                pcm->pan(6,g.pan);
                pcm->speed(6,ppz_pitch(g.note));
                pcm->volume(6,drums[i]&15);
                break;
            }
            p.left = op&64 ? p.length : byte();
            if (!p.left) p.left=256;
            advance();
        } else if (op==0x90) p.length=byte();
        else if (op>=0xc0 || op==0x94 || op==0x95) {
            rhythm_level = op>=0xc0 ? op&63 : std::clamp(rhythm_level+(op==0x94 ? 1 : -1),0,63);
            emit(0x11,unsigned(rhythm_level));
        } else {
            auto& v = drums[op&7];
            if (op>=0xa0) v = uint8_t(((op&24)<<3)|(v&31));
            else {
                int vol = op<0x88 ? byte() : std::clamp((v&31)+(op<0x90 ? 1 : -1),0,31);
                v = uint8_t((v&0xc0)|(vol&31));
            }
            emit(0x18+(op&7),v);
        }
        return {};
    }
    if (op<0x62 || (op>=0x80 && op<=0xe1)) {
        p.left = op&128 ? p.length : byte();
        if (!p.left) p.left=256;
        p.rest = (op&127)==0x61;
        if (p.rest) {
            off(p,false);
            p.tie=false;
            p.onset=0;
        } else {
            // FM3 expansion parts already start with all slots masked.
            if (layout.z8x_hint && !layout.pdzf && fm_part && p.mask==0xff)
                return error("unsupported FMP Z8X note");
            uint8_t note = uint8_t((op&127)+p.transpose);
            if (!p.held || note!=p.note) {
                if (p.held && p.slur) off(p,false);
                p.note = note;
                p.held = false;
                if (fm_part) p.pitch = frequency(note);
                if (ssg) p.pitch = p.route==Route::ordinary
                    ? uint16_t(ppz_pitch(48+note%12)+uint32_t(p.detune)) : ssg_pitch(p,note);
                reset_lfo(p);
            }
            if (!fm_part && !ssg && !p.sample) return error("missing FMP ADPCM tone");
            p.onset = p.delay;
            if (!p.onset) start_note(p);
        }
        if (auto d=update(p)) return d;
        advance();
        return {};
    }
    switch (op) {
    case 0x62: tempo = byte(); timer(); break;
    case 0x63:
        if (ssg) {
            auto mask = byte();
            if (!(mask&128)) {
                if (!measuring || layout.ppz.empty()) return error("unsupported FMP PPZ8 command");
                p.pos+=3; // Validated PPZ8 parameters have no timing effect.
                break;
            }
            mixer = uint8_t((mixer&mask)|byte());
            auto both = 9u<<p.channel;
            if (defer_ppz) {
                // An unused SSG part can disable both sources without requesting a sample.
                const bool need=(mixer&both)==both;
                if (need!=p.needs_bank) {
                    if (need) emit(8+p.channel,0);
                    p.keyed=p.held=false;
                    p.previous=0;
                    p.amplitude=0;
                    p.needs_bank=need;
                }
            } else if (!small() && (mixer&both)==both && !pcm && (!measuring || layout.ppz.empty()))
                return error("unsupported FMP PPZ8 channel");
            if (mute_disabled_ssg) {
                // Format 1 has no PPZ8 bank. Keep the envelope running behind the mixer.
                const unsigned disabled=mixer & (mixer>>3) & 7u;
                for (unsigned ch=0; ch<3; ++ch) {
                    const unsigned bit=1u<<ch;
                    if ((disabled^muted_ssg)&bit)
                        emit(8+ch,(disabled&bit) ? 0 : ssg_level[ch]);
                }
                muted_ssg=disabled;
            }
            route(p);
            emit(7,mixer);
        } else volume(p,byte());
        break;
    case 0x66: case 0x7a: p.tie = true; p.slur = op==0x7a; break;
    case 0x67:
        if (layout.flags&1) p.ratio = byte();
        else p.gate = byte();
        break;
    case 0x69: {
        constexpr uint8_t table[]{64,59,56,52,48,42,40,37,34,32,29,26,24,21,18,16};
        const auto v = byte();
        if (fm_part) volume(p,v<16 ? table[v] : 127);
        if (ssg) volume(p,std::min(16,v+1));
        break;
    }
    case 0x6a: case 0x6b: case 0x73: {
        int delta = op==0x73 ? int8_t(byte()) : (op==0x6a ? -1 : 1)*(ssg ? 1 : 3);
        if (ssg && op==0x73) {
            if (delta>=0) emit(6,unsigned(delta));
        } else volume(p,std::clamp(p.volume+(fm_part ? -delta : delta),ssg ? 1 : 0,
                                   fm_part ? 127 : ssg ? 16 : 255));
        break;
    }
    case 0x6c: p.delay = byte(); break;
    case 0x6d: p.detune = int8_t(byte()); break;
    case 0x6e: {
        unsigned reg = byte();
        if (fm_part && p.channel>=4) reg |= 256;
        unsigned v = byte();
        if (reg>=0x2d && reg<=0x2f) return error("unsupported FMP clock divider");
        if (reg==0x27) {
            if ((v&0x8f)!=0x0a) return error("unsupported FMP timer control");
            split = (v&64)!=0;
        }
        if (reg==7) {
            mixer=uint8_t(v);
            muted_ssg=0; // Direct mixer writes supersede the 63h command.
        }
        if (reg>=8 && reg<=10) ssg_level[reg-8]=uint8_t(v);
        emit(reg,v);
        break;
    }
    case 0x6f: {
        unsigned mask = byte();
        constexpr size_t low[]{0,1,2,6,7,8}, high[]{3,4,5,10,9};
        for (unsigned i=0; i<(mask&128 ? 5u : 6u); ++i) {
            if (!(mask&(1u<<i))) continue;
            if (mask&128) {
                if (!small()) parts[high[i]].waiting=false;
            } else parts[small() ? i : low[i]].waiting=false;
        }
        break;
    }
    case 0x70: p.waiting=true; advance(); break;
    case 0x71: {
        unsigned index = byte();
        if (fm_part) {
            if (p.route==Route::opna) tone(p,index);
        }
        else if (!ssg) p.sample = &layout.samples[index];
        break;
    }
    case 0x72: p.length = byte(); break;
    case 0x75: {
        auto value = byte();
        if (value&128) {
            bool enable = (value&64)!=0;
            for (unsigned i=0; i<3; ++i) if (value&(32u>>i)) p.lfo[i].enabled=enable;
            if (value&2) p.wave.enabled=enable;
            if (value&1) p.retrigger=enable;
            if (value&5) p.amp.enabled=enable;
            if (!enable) {
                p.vibrato=0;
                p.pitch=ssg ? ssg_pitch(p,p.note) : frequency(p.note);
                p.previous=0;
            }
            break;
        }
        split = (value&64)!=0;
        if (split && (value&32)) for (auto& delta : offsets) delta = int8_t(byte());
        emit(0x27,split ? 0x6a : 0x2a);
        break;
    }
    case 0x68:
        if (kind()==FmpKind::adpcm) { byte(); break; }
        p.bending=true;
        p.target=uint8_t(byte()+p.transpose);
        if (p.target>96) p.target=0;
        p.bend_delay=byte();
        p.bend_speed=p.bend_count=byte();
        p.bend_rate=int8_t(byte())*(ssg ? -1 : 1);
        break;
    case 0x76: case 0x77: case 0x78: {
        auto& l=p.lfo[op-0x76];
        l.enabled=true;
        l.delay=byte(); l.speed=byte(); l.rate=int8_t(byte()); l.depth=byte(); l.shape=byte();
        if (layout.pdzf && op==0x78 && (p.route!=Route::pdzf || !l.depth)) {
            p.instrument=l.speed;
            if (p.route!=Route::pdzf || l.delay==2) p.balance=uint8_t(5+std::clamp(l.rate,-4,4));
            else if (l.delay>2 && l.delay<12) p.balance=uint8_t(l.delay-2);
        }
        if (l.shape>6) return error("unsupported FMP LFO waveform");
        if (l.shape==6) {
            l.rate=uint8_t(l.rate)*l.depth;
            if (!l.rate) return error("invalid random FMP LFO range",ErrorCode::invalid_input);
        }
        l.reset(true);
        break;
    }
    case 0x79:
        if (ssg) {
            for (auto& v : p.env) v=byte();
            route(p);
            p.loop_points(p.env.data()+2);
        }
        else {
            p.retrigger=false;
            p.amp.enabled=true;
            p.amp.delay=byte(); p.amp.speed=byte(); p.amp.rate=int8_t(byte()); p.amp.depth=byte();
            p.amp.reset(false);
            p.loop_points(bytes.data()+p.pos-4);
        }
        break;
    case 0x7b: {
        auto delta = byte();
        p.transpose = delta ? uint8_t(p.transpose+delta) : 0;
        break;
    }
    case 0x7c: {
        auto value = byte();
        if (ssg) {
            p.tone=value;
            std::copy_n(bytes.begin()+layout.ssg+6*value,6,p.env.begin());
            route(p);
            p.loop_points(p.env.data()+2);
            break;
        }
        if (!fm_part) { p.pan=value&0xc0; emit(0x101,p.pan|2); break; }
        if (value&1) {
            auto delay=byte(), mode=byte();
            if (!(mode&128)) {
                p.hw_delay=delay;
                p.hw_freq=mode|8;
                p.sensitivity=byte();
            } else if (mode&32) p.hw_delay=delay;
            else {
                p.hw_freq=uint8_t((p.hw_freq&0xf7)|((mode&127)>>3));
                emit(0x22,p.hw_freq);
                if (!(mode&0x78)) { p.pan &= 0xc0; fm(p,0xb4,p.pan); }
            }
            break;
        }
        if (value&2) {
            auto& w=p.wave;
            w.enabled=true;
            w.delay=byte(); w.speed=byte(); w.rate=int8_t(byte()); w.depth=byte(); w.shape=byte();
            w.reset(false);
            if (layout.pdzf && slot>=12)
                groups[slot-12]={true,w.delay,w.speed,uint8_t(5+std::clamp(w.rate,-4,4)),w.depth};
            break;
        }
        if (value&4) slots(p,byte());
        else {
            p.pan = uint8_t((p.pan&63)|value);
            if (fm3()) for (auto i : {2,11,12,13})
                parts[i].pan=uint8_t((parts[i].pan&63)|value);
            fm(p,0xb4,p.pan);
        }
        break;
    }
    case 0x7d: byte(); break; // sync data for external monitors only
    case 0x7e: {
        auto loops=byte();
        if (!loops) p.detune=int16_t(p.detune+int8_t(byte()));
        break;
    }
    case 0x7f: {
        auto index=byte(), delay=byte();
        if (index<3) p.lfo[index].delay=delay;
        else if (index==3) p.amp.delay=delay;
        break;
    }
    case 0xe2: case 0xe3: {
        auto v=byte(), mask=byte();
        for (unsigned i=0; i<4; ++i)
            if (mask&(1u<<i)) p.relative[i]=op==0xe2 ? v :
                uint8_t(std::clamp(p.relative[i]+int8_t(v),0,127));
        levels(p,true);
        break;
    }
    default: return error("unsupported FMP command");
    }
    return {};
}
} // namespace

static Result<std::unique_ptr<Machine>> launch(FmpLayout f, std::span<const uint8_t> data,
                                               const Limits& limits, std::span<const uint8_t> ram, Mode mode,
                                               bool scan=false, const FmpImage* score=nullptr) {
    if ((!f.ppz.empty() && !scan && !score) || (f.ppz.empty() && f.pdzf) ||
        (f.z8x_hint && !f.pdzf && mode==Mode::strict))
        return Diagnostic{ErrorCode::unsupported,"unsupported FMP PDZF or PPZ8",{},{}};
    size_t used = ram.size()+sizeof(FmpMachine)+data.size()+f.pvi.size()+f.ppz.size();
    for (auto& line : f.comments) used += line.size();
    for (auto& part : f.parts)
        if (part.start!=0xffff) used += part.end-part.start;
    if (data.size()>limits.input || used>limits.memory)
        return Diagnostic{ErrorCode::overflow,"FMP memory limit",{},{}};
    std::unique_ptr<Ppz8> pcm;
    if (score && score->ppz_index && !scan) {
        auto created=Ppz8::create(score->ppz_bank,score->image.resource(*score->ppz_index),
                                  limits.memory-used,32768);
        if (auto d=std::get_if<Diagnostic>(&created)) return std::move(*d);
        pcm=std::get<std::unique_ptr<Ppz8>>(std::move(created));
    }
    return std::make_unique<FmpMachine>(std::move(f),data,limits,ram,std::move(pcm),mode);
}

Result<std::unique_ptr<Machine>> start_fmp(const FmpImage& source, const Limits& limits, bool scan) {
    const auto& image = source.image;
    if (!scan) for (size_t i=0; i<image.resource_count(); ++i)
        if (!image.supplied(i))
            return Diagnostic{ErrorCode::invalid_input,"missing FMP resource: "+std::string(image.name(i)),{},{}};
    // A shared PPZ8 bank may need bytes beyond the validated OPNA address range.
    std::span<const uint8_t> ram;
    if (!scan && source.opna_index) {
        const auto wave=image.resource(*source.opna_index);
        ram=wave.first(std::min(wave.size(),fmp_opna_ram_size));
    }
    return launch(source.layout,image.bytes(),limits,ram,source.mode,scan,&source);
}

Result<std::unique_ptr<Machine>> start_fmp(std::span<const uint8_t> data, const Limits& limits,
                                           std::span<const uint8_t> pvi) {
    auto result = inspect_fmp(data);
    if (auto* d = std::get_if<Diagnostic>(&result)) return std::move(*d);
    auto& f = std::get<FmpLayout>(result);
    if (pvi.size()>limits.input)
        return Diagnostic{ErrorCode::overflow,"FMP input limit",{},{}};
    auto bound = bind_pvi(f,data,pvi);
    if (auto* d = std::get_if<Diagnostic>(&bound)) return std::move(*d);
    return launch(std::move(f),data,limits,std::get<std::span<const uint8_t>>(bound),Mode::strict);
}
} // namespace vgm
