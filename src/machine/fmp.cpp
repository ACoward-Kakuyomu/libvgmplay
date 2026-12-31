// SPDX-License-Identifier: BSD-2-Clause
// Adapted from 98fmplayer fmdriver_fmp.c / .h, revision 4fa914e4b2b994cb3ccf92d571a20a7cdf1fe36a.
// C++ cycle scheduler, immutable streams, independent repeats, active slot tracking
// and immediate FM3 mode writes. No PPZ8, PDZF, display or file services.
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
struct Part {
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
    bool waiting{}, tie{}, slur{}, held{}, rest{true}, keyed{}, trigger{};
    std::array<uint8_t,4> tl{}, relative{};
    std::vector<uint8_t> repeats;
};

class FmpMachine final : public Machine {
    const FmpLayout layout;
    const std::vector<uint8_t> bytes, wave;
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
    void slots(Part& p, uint8_t mask) {
        const bool enable = mask != 0xff;
        if (!enable) key(p,false);
        p.mask = mask;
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
        if (kind()==FmpKind::fm) key(p,false);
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
        emit(8+p.channel,unsigned(p.amplitude*p.volume)>>8);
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
        emit(0x100,0); emit(0x100,1); emit(0x101,p.pan|2);
        emit(0x102,p.sample->start); emit(0x103,p.sample->start>>8);
        emit(0x104,p.sample->end); emit(0x105,p.sample->end>>8);
        unsigned det = uint16_t(p.detune);
        unsigned hz = p.sample->delta+delta[(p.note+12)%48]+(det>>8)+(det<<8);
        emit(0x109,hz); emit(0x10a,hz>>8); emit(0x100,0xa0);
    }
    void update(Part& p) {
        if (kind()==FmpKind::rhythm) return;
        if (p.trigger) p.keyed=true;
        if (kind()==FmpKind::fm) {
            pitch(p);
            if (p.trigger) key(p,true);
        } else if (kind()==FmpKind::ssg) envelope(p);
        else if (p.trigger && !p.held) sample(p);
        p.trigger=false;
        modulate(p);
    }
    void reset_lfo(Part& p) {
        for (auto& l : p.lfo) l.reset(true);
        if (kind()!=FmpKind::fm) return;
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
        progress = FmpProgress(layout);
        cursor = slot = source = read = count = 0;
        period = 0;
        random=0;
        rhythm_level=60;
        mixer=0x38;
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
            if (i>=11) p.mask = 0xff;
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
    Result<BusStep> dispatch(uint64_t) override {
        if (read < count) return BusStep{0,pending[read++],0};
        read = count = 0;
        if (done) return BusStep{};
        if (boot) {
            init();
            boot = false;
            cursor = order.size();
        } else if (cursor == order.size()) {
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
    std::span<const uint8_t> opna_ram() const override { return wave; }
    FmpMachine(FmpLayout f, std::span<const uint8_t> data, const Limits& limits,
               std::span<const uint8_t> ram)
        : Machine(7987200,1,{10,0,limits.same_tick}),layout(std::move(f)),
          bytes(data.begin(),data.end()),wave(ram.begin(),ram.end()),progress(layout) { reset(); }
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
                update(p);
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
        if (progress.playing(slot)) p.pos = spec.loop;
        else {
            if (!rhythm) off(p,false);
            if (ssg) emit(8+p.channel,0);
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
            uint8_t note = uint8_t((op&127)+p.transpose);
            if (!p.held || note!=p.note) {
                if (p.held && p.slur) off(p,false);
                p.note = note;
                p.held = false;
                if (fm_part) p.pitch = frequency(note);
                if (ssg) p.pitch = ssg_pitch(p,note);
                reset_lfo(p);
            }
            if (!fm_part && !ssg && !p.sample) return error("missing FMP ADPCM tone");
            p.onset = p.delay;
            if (!p.onset) start_note(p);
        }
        update(p);
        advance();
        return {};
    }
    switch (op) {
    case 0x62: tempo = byte(); timer(); break;
    case 0x63:
        if (ssg) {
            auto mask = byte();
            if (!(mask&128)) return error("unsupported FMP PPZ8 command");
            mixer = uint8_t((mixer&mask)|byte());
            auto both = 9u<<p.channel;
            if ((mixer&both)==both) return error("unsupported FMP PPZ8 channel");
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
        if (reg==7) mixer=uint8_t(v);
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
        if (fm_part) tone(p,index);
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
        if (l.shape>6) return error("unsupported FMP LFO waveform");
        if (l.shape==6) {
            l.rate=uint8_t(l.rate)*l.depth;
            if (!l.rate) return error("invalid random FMP LFO range",ErrorCode::invalid_input);
        }
        l.reset(true);
        break;
    }
    case 0x79:
        if (ssg) for (auto& v : p.env) v=byte();
        else {
            p.retrigger=false;
            p.amp.enabled=true;
            p.amp.delay=byte(); p.amp.speed=byte(); p.amp.rate=int8_t(byte()); p.amp.depth=byte();
            p.amp.reset(false);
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
            std::copy_n(bytes.begin()+layout.ssg+6*value,6,p.env.begin());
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
                                               const Limits& limits, std::span<const uint8_t> ram) {
    if (f.pdzf || (f.flags&2))
        return Diagnostic{ErrorCode::unsupported,"unsupported FMP PDZF or PPZ8",{},{}};
    size_t used = ram.size()+sizeof(FmpMachine)+data.size()+f.pvi.size();
    for (auto& line : f.comments) used += line.size();
    for (auto& part : f.parts)
        if (part.start!=0xffff) used += part.end-part.start;
    if (data.size()>limits.input || used>limits.memory)
        return Diagnostic{ErrorCode::overflow,"FMP memory limit",{},{}};
    return std::make_unique<FmpMachine>(std::move(f),data,limits,ram);
}

Result<std::unique_ptr<Machine>> start_fmp(const FmpImage& source, const Limits& limits) {
    const auto& image = source.image;
    if (image.missing())
        return Diagnostic{ErrorCode::invalid_input,"missing FMP resource: "+std::string(image.name(0)),{},{}};
    return launch(source.layout,image.bytes(),limits,
                  image.resource_count() ? image.resource(0) : std::span<const uint8_t>{});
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
    return launch(std::move(f),data,limits,std::get<std::span<const uint8_t>>(bound));
}
} // namespace vgm
