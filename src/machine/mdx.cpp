// SPDX-License-Identifier: MIT
#include "mdx.hpp"
#include "x68_adpcm.hpp"
#include "stereo_voices.hpp"
#include "../../cores/oki_adpcm.hpp"
#include "../format/mdx.hpp"

namespace vgm {
namespace {
// Evaluate the waveform at a driver tick. Keep fractional units until register output.
struct Lfo {
    unsigned shape{}, period{};
    int depth{};
    uint64_t age{};
    bool enabled{};

    int pitch() const {
        if (!enabled || !age) return 0;
        int scale;
        if (shape == 1) {
            scale = ((age-1)/period)%2 ? -1 : 1;
        } else {
            // A zero 16-bit countdown expires after 65536 ticks, including period 1 / 2.
            const unsigned half = period < 2 ? 65536 : period/2;
            if (age < half) scale = int(age);
            else {
                auto distance = age-half;
                int ramp = int(distance%period);
                if (shape == 2) scale = (distance/period)%2 ? int(half)-int(period)+ramp : int(half)-ramp;
                else scale = ((distance/period)%2 ? int(half)-int(period) : -int(half))+ramp;
            }
        }
        return int16_t((int64_t(scale)*depth)>>8);
    }
    int level() const {
        if (!enabled) return 0;
        int width = shape == 1 ? 1 : int(period);
        int start = std::max(0,-int(int16_t(int64_t(width)*depth)));
        int ramp = shape == 1 ? 0 : int(age%period);
        if (shape && (age/period)%2) ramp = width-ramp;
        return uint16_t(start+int64_t(ramp)*depth)>>8;
    }
};

struct Part {
    size_t pos{}, instrument{};
    struct Repeat { size_t body; unsigned remaining; };
    std::vector<Repeat> stack;
    bool stopped{}, waiting{}, signal{}, keyed{}, tie{}, sync{};
    unsigned ticks{}, gate{}, delay{}, rate{4};
    uint8_t q{8}, onset{}, pan{3}, sensitivity{}, note{};
    int detune{};
    Lfo amplitude, vibrato;
    unsigned lfo_delay{}, hold{};
    uint32_t slide{};
    int slide_step{}, next_slide{};
    int applied_level{};
    MdxVolume volume;

    int pitch_offset() const {
        return int16_t(slide>>8) + (hold ? 0 : vibrato.pitch());
    }
    int level_offset() const { return hold ? 0 : amplitude.level(); }
};

constexpr size_t pcm_capacity = (256*62500+44099)/44100+1;
class Pcm8 final : public StereoVoices<8,pcm_capacity> {
    struct Voice {
        OkiAdpcm decoder{-2,0};
        std::span<const uint8_t> data;
        uint64_t index{};
        unsigned period{}, remaining{}, pan{}, note{};
        int gain16{};
        bool keyed{};
    };
    std::array<Voice,8> voices{};
    std::array<float,pcm_capacity*2> samples{};
    size_t count{};
    uint64_t frame{};

public:
    Pcm8() : StereoVoices({"P","Q","R","S","T","U","V","W"}) {}
    void reset() {
        voices = {};
        count = frame = 0;
        reset_frames();
    }
    void start(unsigned id, const Part& p, std::span<const uint8_t> data, int fade) {
        voices[id] = {{-2,0},data,0,X68Adpcm::cycles[p.rate]/128,0,p.pan,p.note,p.volume.pcm8_gain16(fade),true};
    }
    void stop(unsigned id) { voices[id] = {}; }
    uint32_t peak_path() const override { return VGM_PEAK_DIRECT; }
    vgm_voice_state_v1 state(uint32_t id) const override {
        const auto& v=voices[id];
        auto now=*cycle_time(frame,62500,1);
        vgm_voice_state_v1 s{};
        s.struct_size=sizeof(s);
        s.time={now.tick,now.frac,0};
        s.kind=VGM_VOICE_PCM;
        s.valid_fields=VGM_VOICE_ACTIVE|VGM_VOICE_KEY_ON;
        s.key_on=v.keyed;
        s.active=!v.data.empty();
        if (v.keyed) {
            s.valid_fields|=VGM_VOICE_PAN|VGM_VOICE_INSTRUMENT;
            s.pan_mask=v.pan;
            s.instrument=v.note;
        }
        return s;
    }
    // Complete the old interval before a command can replace a voice.
    bool advance_to(uint64_t end) {
        if (end>frame && end-frame>(samples.size()-count)/2) return false;
        while (frame<end) {
            auto* peaks=next_frame();
            if (peaks) *peaks={};
            int left=0,right=0;
            for (unsigned i=0;i<8;++i) {
                auto& v=voices[i];
                if (v.data.empty()) continue;
                if (!v.remaining) {
                    auto byte=v.data[size_t(v.index/2)];
                    v.decoder.decode((byte>>((v.index&1)*4))&15,2048);
                    ++v.index;
                    v.remaining=v.period;
                }
                // The gain numerator also converts 12-bit samples to 16-bit peak units.
                int value=v.decoder.signal*v.gain16;
                int l=v.pan&1 ? value : 0, r=v.pan&2 ? value : 0;
                if (peaks) (*peaks)[i]={l,r};
                if (!(muted&(1u<<i))) { left+=l; right+=r; }
                if (!--v.remaining && v.index==uint64_t(v.data.size())*2) v.data={};
            }
            samples[count++]=left/32768.f;
            samples[count++]=right/32768.f;
            ++frame;
        }
        return true;
    }
    size_t drain(std::span<float> out) {
        if (out.size()>count && !advance_to(frame+(out.size()-count)/2)) return 0;
        if (out.size()>count) return 0;
        std::copy_n(samples.begin(),out.size(),out.begin());
        count-=out.size();
        consume(out.size()/2,count/2);
        if (count && !out.empty()) std::move(samples.begin()+out.size(),samples.begin()+out.size()+count,samples.begin());
        return out.size();
    }
};

class MdxMachine final : public Machine {
    const MdxImage& m;
    std::array<Part,16> storage{};
    std::span<Part> parts;
    std::unique_ptr<Pcm8> mixer;
    unsigned current{};
    bool entering{true};
    uint8_t tempo{200}, control{};
    X68Adpcm pcm;
    uint64_t driver_delay{};
    unsigned fade_interval{}, fade_left{};
    int fade{};
    // One command at a time. FD emits one channel register and 24 operator registers.
    std::array<BusWrite,25> pending{};
    unsigned read{}, count{};
    size_t source{};
    size_t repeat_budget;

    void emit(unsigned addr, unsigned value, ChipId chip = ChipId::ym2151) {
        pending[count++] = {{chip,0},Variant::standard,{WriteKind::reg,0,addr,value,8},source};
        if (addr == 0x1b) control = uint8_t(value);
    }
    BusStep take() {
        return BusStep{0,pending[read++],0};
    }
    void off(Part& p) {
        if (current >= 8) {
            if (mixer) mixer->stop(current-8);
            else if (!pcm.data.empty()) emit(0,1,ChipId::okim6258);
            pcm.data = {};
        } else if (p.keyed) emit(8,current);
        p.keyed = false;
        p.gate = p.delay = 0;
    }
    void frequency(const Part& p) {
        int pitch = std::clamp(int(p.note)*64 + 5 + p.detune + p.pitch_offset(),0,6143);
        // YM2151 skips every fourth KC; KF occupies the upper six bits.
        unsigned key = unsigned(pitch)/64;
        emit(0x30+current,unsigned(pitch%64)*4);
        emit(0x28+current,key + key/3);
    }
    void on(Part& p, uint64_t cycle) {
        if (current >= 8) {
            if (p.keyed) return;
            p.keyed = true;
            auto s = m.sample[p.note];
            auto data = m.image.resource(0).subspan(s.offset,s.length);
            if (mixer) {
                mixer->start(current-8,p,data,fade);
                return;
            }
            pcm.start(cycle,source,data);
            pcm.key_on(std::span(pending).subspan(count).first<5>(),fade >= 11 ? 0 : p.pan);
            count+=5;
            return;
        }
        if (!p.keyed && p.lfo_delay) {
            p.hold = p.lfo_delay-1;
            p.amplitude.age = p.vibrato.age = 0;
        }
        frequency(p);
        if (p.applied_level != p.level_offset()+fade) program(p,true);
        if (!p.keyed) {
            if (p.sync) {
                emit(1,2);
                emit(1,0);
            }
            emit(8,current | ((m.image.bytes()[p.instrument+2]&15u)<<3));
            p.keyed = true;
        }
    }
    void program(Part& p, bool levels_only) {
        auto data = m.image.bytes();
        p.applied_level = p.level_offset()+fade;
        unsigned alg = data[p.instrument+1]&7;
        if (!levels_only)
            emit(0x20+current,(p.pan<<6) | (data[p.instrument+1]&63));
        for (unsigned j=0; j<24; ++j) {
            bool carrier = j>=4 && j<8 && MdxVolume::carrier(alg,j-4);
            if (levels_only && !carrier) continue;
            auto value = data[p.instrument+3+j];
            emit(0x40+8*j+current,carrier ? std::min(127,p.volume.total_level(value)+p.applied_level) : value);
        }
    }
    Status reset() override {
        for (size_t i=0; i<parts.size(); ++i) {
            parts[i] = {};
            parts[i].pos = m.start[i];
        }
        if (mixer) mixer->reset();
        tempo = 200;
        control = 0;
        current = read = count = 0;
        pcm = {};
        driver_delay = 0;
        fade_left = fade_interval = 0;
        fade = 0;
        entering = true;
        return {};
    }
    void advance_part() {
        ++current;
        entering = true;
    }
    BusStep schedule(uint64_t cycle) {
        auto delay = driver_delay;
        if (!pcm.data.empty()) delay = std::min(delay,pcm.delay(cycle));
        driver_delay -= delay;
        return BusStep{delay,{},0};
    }
    Result<BusStep> dispatch(uint64_t cycle) override {
        if (mixer && !mixer->advance_to(cycle/128))
            return Diagnostic{ErrorCode::overflow,"PCM8 queue limit",{},{}};
        if (read < count) return take();
        read = count = 0;
        BusStep next{0,{}};
        if (driver_delay) {
            source = pcm.source;
            if (pcm.sent == pcm.data.size()) {
                emit(0,1,ChipId::okim6258);
                pcm.data = {};
            } else emit(1,pcm.data[pcm.sent++],ChipId::okim6258);
            auto step = take();
            step.delay = schedule(cycle).delay;
            return step;
        }
        if (current == parts.size()) {
            current = 0;
            if (std::ranges::all_of(parts, &Part::stopped)) next.delay.reset();
            else if (std::ranges::all_of(parts,[](const Part& p) {
                return p.stopped || (p.waiting && !p.signal && !p.gate && !p.delay);
            })) return Diagnostic{ErrorCode::invalid_input,"MDX synchronization stalled",{},{}};
            else {
                driver_delay = 2048u*(256-tempo);
                return schedule(cycle);
            }
            return next;
        }
        auto& p = parts[current];
        // Count once per driver tick, even after part A has finished.
        if (current == 0 && entering && fade_left && !--fade_left) {
            fade_left = fade_interval;
            fade = fade == 62 ? 127 : fade+1;
        }
        if (p.stopped) {
            advance_part();
            return next;
        }
        source = p.pos;
        if (fade == 127) {
            if (current < 8 && p.instrument) program(p,true);
            off(p);
            p.stopped = true;
            advance_part();
            return next;
        }
        if (entering) {
            entering = false;
            int previous = p.pitch_offset();
            if (p.hold) --p.hold;
            else if (!p.delay || !p.lfo_delay) {
                if (p.vibrato.enabled) ++p.vibrato.age;
                if (p.amplitude.enabled) ++p.amplitude.age;
            }
            if (p.keyed && !p.delay) p.slide += uint32_t(p.slide_step);
            if (p.gate && !--p.gate) off(p);
            if (p.delay && !--p.delay) on(p,cycle);
            else if (current < 8 && p.keyed && (p.ticks > 1 || p.waiting)) {
                if (p.pitch_offset() != previous) frequency(p);
                if (p.applied_level != p.level_offset()+fade) program(p,true);
            }
            if (p.waiting && !p.signal) advance_part();
            else if (p.waiting) p.waiting = p.signal = false;
            else if (p.ticks && --p.ticks) advance_part();
            return next;
        }
        auto bytes = m.image.bytes();
        auto byte = [&] { return bytes[p.pos++]; };
        auto word = [&] {
            unsigned hi = byte();
            return (hi<<8) | byte();
        };
        auto op = byte();
        auto error = [&](const char* what, ErrorCode code=ErrorCode::unsupported) {
            return Diagnostic{code,std::string("MDX part ")+"ABCDEFGHPQRSTUVW"[current]+" "+what,
                              FilePosition{source,0,0},{},op};
        };
        if (op < 0x80) {
            off(p);
            p.next_slide = 0;
            p.ticks = op+1u;
            advance_part();
        } else if (op < 0xe0) {
            if (current < 8 && !p.instrument) return error("note without instrument");
            p.note = uint8_t(op-0x80);
            p.slide = 0;
            p.slide_step = p.next_slide;
            p.next_slide = 0;
            unsigned n = byte();
            p.ticks = n+1;
            p.gate = p.tie ? 0 : (p.q < 128 ? 1+n*p.q/8 : std::max(1,int(p.ticks)+int(int8_t(p.q))));
            p.tie = false;
            p.delay = p.onset;
            if (p.delay >= p.ticks) {
                off(p);
                advance_part();
                return next;
            }
            if (!p.delay) on(p,cycle);
            advance_part();
        } else switch (op) {
        case 0xe8: break; // Leading declaration validated by the parser.
        case 0xff: tempo = byte(); break;
        case 0xfe: {
            auto reg = byte();
            auto value = byte();
            if (reg == 0x14) return error("direct timer control");
            emit(reg,value);
            if (reg == 0x12) tempo = value;
            break;
        }
        case 0xfd:
            if (current >= 8) {
                ++p.pos; // Only bank zero passed validation.
                break;
            }
            p.instrument = m.voice[byte()];
            program(p,false);
            break;
        case 0xfc:
            p.pan = byte() & 3;
            if (current < 8)
                emit(0x20+current,(p.pan<<6) | (p.instrument ? bytes[p.instrument+1]&63 : 0));
            break;
        case 0xfb: case 0xfa: case 0xf9:
            if (op == 0xfb) {
                if (!p.volume.set(byte())) return error("invalid volume",ErrorCode::invalid_input);
            } else p.volume.change(op == 0xf9);
            if (p.instrument) program(p,true);
            break;
        case 0xf8: p.q = byte(); break;
        case 0xf7: p.tie = true; break;
        case 0xf6: {
            unsigned n = byte();
            ++p.pos; // Original driver's scratch byte is immutable here.
            if (p.stack.size() >= repeat_budget) return error("repeat limit",ErrorCode::overflow);
            p.stack.push_back({p.pos,n ? n : 256});
            break;
        }
        case 0xf5:
            if (p.stack.empty()) return error("repeat entry missing",ErrorCode::invalid_input);
            if (--p.stack.back().remaining) p.pos = p.stack.back().body;
            else {
                p.stack.pop_back();
                p.pos += 2;
            }
            break;
        case 0xf4: {
            if (p.stack.empty()) return error("repeat entry missing",ErrorCode::invalid_input);
            auto delta = word();
            if (p.stack.back().remaining == 1) {
                p.pos += delta+2;
                p.stack.pop_back();
            }
            break;
        }
        case 0xf3: p.detune = int16_t(word()); break;
        case 0xf2: p.next_slide = int16_t(word()); break;
        case 0xf1:
            if (m.loop[current]) p.pos = m.loop[current];
            else {
                off(p);
                p.stopped = true;
                advance_part();
            }
            break;
        case 0xf0: p.onset = byte(); break;
        case 0xef: {
            auto to = byte();
            if (to >= parts.size()) return error("invalid sync destination",ErrorCode::invalid_input);
            parts[to].signal = true;
            break;
        }
        case 0xee:
            if (p.signal) p.signal = false;
            else {
                p.waiting = true;
                advance_part();
            }
            break;
        case 0xed:
            if (current >= 8) {
                auto& rate = mixer ? p.rate : pcm.rate;
                rate = byte();
                if (rate > 4) return error("unsupported ADPCM rate");
            } else emit(0x0f,byte());
            break;
        case 0xeb: case 0xec: {
            if (current >= 8) return error("software LFO on PCM part");
            auto& lfo = op == 0xeb ? p.amplitude : p.vibrato;
            unsigned mode = byte();
            if (mode < 128) {
                if (mode > 2) return error("unsupported software LFO waveform");
                lfo.shape = mode;
                lfo.period = word();
                if (!lfo.period) lfo.period = 65536;
                lfo.depth = int16_t(word());
            }
            lfo.enabled = mode != 0x80 && lfo.period;
            lfo.age = 0;
            if (op == 0xeb && p.instrument && p.applied_level != p.level_offset()+fade)
                program(p,true);
            break;
        }
        case 0xe7:
            ++p.pos; // Only subcommand 01 is accepted by the parser.
            fade_left = fade_interval = byte()/2u+2;
            break;
        case 0xe9:
            p.lfo_delay = byte();
            if (!p.lfo_delay) p.hold = 0;
            break;
        case 0xea: {
            if (current >= 8) return error("OPM LFO on PCM part");
            auto mode = byte();
            if (mode < 128) {
                p.sync = (mode & 64) != 0;
                emit(0x1b,(control & 0xc0) | (mode & 3));
                emit(0x18,byte());
                emit(0x19,byte());
                emit(0x19,byte());
                p.sensitivity = byte();
            }
            emit(0x38+current,mode == 0x80 ? 0 : p.sensitivity);
            break;
        }
        default: return error("unsupported modulation or extension");
        }
        return next;
    }
public:
    SynchronousVoices* monitor() override { return mixer.get(); }
    size_t drain(std::span<float> out) override { return mixer ? mixer->drain(out) : 0; }
    MdxMachine(const MdxImage& image, const Limits& limits, size_t budget)
        : Machine(8000000,1,{image.image.format,0,limits.same_tick}),m(image),
          parts(storage.data(),image.pcm8 ? 16 : 9),
          mixer(image.pcm8 ? std::make_unique<Pcm8>() : nullptr),repeat_budget(budget) {
        reset();
    }
};
}

Result<std::unique_ptr<Machine>> start_mdx(const MdxImage& m, uint32_t song, const Limits& limits) {
    if (m.unsupported) return *m.unsupported;
    if (song) return Diagnostic{ErrorCode::invalid_input,"invalid MDX song",{},{}};
    if (m.image.missing())
        return Diagnostic{ErrorCode::invalid_input,"missing PDX: " + std::string(m.image.name(0)),{},{}};
    auto used = sizeof(MdxImage)+sizeof(MdxMachine)+m.image.bytes().size()+m.title.size();
    if (m.image.resource_count()) used += m.image.resource(0).size()+m.image.name(0).size();
    if (m.pcm8) used+=sizeof(Pcm8);
    if (used > limits.memory) return Diagnostic{ErrorCode::overflow,"MDX memory limit",{},{}};
    return std::make_unique<MdxMachine>(m,limits,(limits.memory-used)/(m.pcm8 ? 16 : 9)/sizeof(Part::Repeat));
}
}
