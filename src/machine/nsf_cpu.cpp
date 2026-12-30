// SPDX-License-Identifier: MIT
#include "nsf_cpu.hpp"
#include "nsf.hpp"
#include <algorithm>

#ifdef VGM_ENABLE_NSF
namespace vgm {
Result<ProgramRender> start_nsf(const NsfImage& n, uint32_t song, const Limits& limits) {
    auto used = n.image.bytes().size() + n.image.ram_bytes();
    if (used > limits.memory || sizeof(nsf::NsfMachine) > limits.memory-used)
        return Diagnostic{ErrorCode::overflow,"NSF machine memory limit",{},{}};
    ProgramRender render{std::make_unique<nsf::NsfMachine>(n,uint8_t(song),limits.same_tick),
        SynchronousTrack{{ChipId::nes_apu, 0}, {sizeof(vgm_pcm_format_v1),1,96000,1,{VGM_OUTPUT_MONO}}},0,0};
    if (n.devices & 2)
        render.file_gains[{ChipId::ym2413,0}] = nsf::vrc7_gain;
    if (n.devices & 32)
        render.file_gains[{ChipId::ay8910,0}] = nsf::sunsoft_gain;
    return render;
}
}
#endif

namespace vgm::nsf {
void Cpu::load_fds_page(unsigned window, uint8_t page) {
    auto dest = std::span(ram).subspan(2048 + window*4096,4096);
    const auto body = n.image.bytes().subspan(128);
    const size_t pad = n.load & 4095;
    const size_t start = size_t(page)*4096;
    mapped[window] = start < pad + body.size();
    if (!mapped[window])
        return;
    std::ranges::fill(dest,0);
    const auto source = body.subspan(start ? start-pad : 0);
    if (!start)
        dest = dest.subspan(pad);
    std::copy_n(source.begin(),std::min(source.size(),dest.size()),dest.begin());
}

void Cpu::reset() {
#ifdef VGM_ENABLE_NSF
    apu = Apu(n.pal);
    exram.fill(0);
    factor[0] = factor[1] = 0xff;
    halt_at.reset();
    held = 0;
#endif
    last_data = ay_address = fm_address = 0;
    cpu = qe6502_setup(qe6502_model_nes);
    cpu.A = song;
    cpu.X = uint8_t(n.pal);
    cpu.P = qe6502_flag_I | qe6502_flag_UN;
    banks = n.banks;
    std::ranges::fill(ram,0);
    if (n.devices & 4) {
        if (n.banked) {
            // $76/$77 also seed the two RAM windows below $8000.
            for (unsigned i=0; i<8; ++i)
                load_fds_page(i,banks[(i+6)&7]);
        } else {
            mapped.fill(true);
            if (n.load < 0xe000) {
                const auto body = n.image.bytes().subspan(128);
                std::copy_n(body.begin(),std::min<size_t>(body.size(),0xe000-n.load),
                            ram.begin()+2048+(n.load-0x6000));
            }
        }
    }
    init = true;
    overrun = false;
    started = due = remainder = 0;
    enter(n.init);
}

void Cpu::enter(uint16_t target) {
    // Virtual JSR to the driver. RTS reads $01FF before fetching the
    // sentinel at $0200, so even its final dummy read stays in RAM.
    ram[0x1ff] = 1;
    ram[0x1fe] = 0xff;
    cpu.S = 0xfd;
    waiting = false;
    pc = target;
    bus = qe6502_goto(&cpu,target);
}

void Cpu::schedule() {
    const uint64_t numerator = uint64_t(n.period_us)*(n.pal ? 26601712u : 21477272u) + remainder;
    const uint32_t denominator = n.pal ? 16000000u : 12000000u;
    due += numerator/denominator;
    remainder = uint32_t(numerator%denominator);
}

std::optional<uint8_t> Cpu::read(uint16_t address, bool fetch) const {
    if (address < 0x2000)
        return ram[address & 0x7ff];
#ifdef VGM_ENABLE_NSF
    if (mmc5_ram(address))
        return exram[address-0x5c00];
    if ((n.devices & 8) && !fetch && (address == 0x5205 || address == 0x5206))
        return uint8_t((factor[0]*factor[1]) >> (address == 0x5205 ? 0 : 8));
#endif
    // Indexed stores probe the write-only bank selector before the actual write.
    if (!fetch && n.banked && address >= bank_begin() && address <= 0x5fff)
        return last_data;
    if ((n.devices & 4) && address >= 0x6000 && address < 0xe000) {
        if (!mapped[(address-0x6000) >> 12])
            return {};
        return ram[2048 + address-0x6000];
    }
    if (address >= 0x6000 && address < 0x8000)
        return ram[2048 + address-0x6000];
    if (address >= 0x8000) {
        auto value = n.read_rom(address,banks);
        if (!value && !fetch && !n.banked)
            return 0;
        return value;
    }
    return {};
}

#ifdef VGM_ENABLE_NSF
NsfMachine::Monitor::Monitor(Cpu& cpu, const NsfImage& image) : driver(cpu), is_pal(image.pal) {
    constexpr auto caps = VGM_VOICE_INFO_STATE | VGM_VOICE_INFO_MUTE;
    using Info = vgm_voice_info_v1;
    static constexpr Info all[]{
        {sizeof(Info),0,VGM_VOICE_PULSE,0,caps,"Pulse 1"},
        {sizeof(Info),1,VGM_VOICE_PULSE,0,caps,"Pulse 2"},
        {sizeof(Info),2,VGM_VOICE_TRIANGLE,0,caps,"Triangle"},
        {sizeof(Info),3,VGM_VOICE_NOISE,0,caps,"Noise"},
        {sizeof(Info),4,VGM_VOICE_DMC,0,caps,"DMC"},
        {sizeof(Info),5,VGM_VOICE_PULSE,1,caps,"VRC6 Pulse 1"},
        {sizeof(Info),6,VGM_VOICE_PULSE,1,caps,"VRC6 Pulse 2"},
        {sizeof(Info),7,VGM_VOICE_WAVE,1,caps,"VRC6 Saw"},
        {sizeof(Info),8,VGM_VOICE_WAVE,4,caps,"FDS Wave"},
        {sizeof(Info),9,VGM_VOICE_PULSE,8,caps,"MMC5 Pulse 1"},
        {sizeof(Info),10,VGM_VOICE_PULSE,8,caps,"MMC5 Pulse 2"},
        {sizeof(Info),11,VGM_VOICE_PCM,8,caps,"MMC5 PCM"},
        {sizeof(Info),12,VGM_VOICE_WAVE,16,caps,"N163 Wave 1"},
        {sizeof(Info),13,VGM_VOICE_WAVE,16,caps,"N163 Wave 2"},
        {sizeof(Info),14,VGM_VOICE_WAVE,16,caps,"N163 Wave 3"},
        {sizeof(Info),15,VGM_VOICE_WAVE,16,caps,"N163 Wave 4"},
        {sizeof(Info),16,VGM_VOICE_WAVE,16,caps,"N163 Wave 5"},
        {sizeof(Info),17,VGM_VOICE_WAVE,16,caps,"N163 Wave 6"},
        {sizeof(Info),18,VGM_VOICE_WAVE,16,caps,"N163 Wave 7"},
        {sizeof(Info),19,VGM_VOICE_WAVE,16,caps,"N163 Wave 8"}
    };
    for (auto& v : all)
        if (!v.group || (image.devices & v.group))
            list[size++] = v;
}

std::span<const vgm_voice_info_v1> NsfMachine::Monitor::info() const {
    return std::span(list).first(size);
}

vgm_voice_state_v1 NsfMachine::Monitor::state(uint32_t id) const {
    const auto& a = driver.apu;
    const unsigned num = is_pal ? 26601712 : 21477272, den = is_pal ? 16 : 12;
    const auto now = *cycle_time(cycles,num,den);
    const double clock = double(num)/den;
    vgm_voice_state_v1 s{};
    s.struct_size = sizeof(s);
    s.time = {now.tick,now.frac,0};
    // Renderer validates the ID. Sparse declarations leave gaps in the ID space.
    s.kind = std::ranges::find(info(),id,&vgm_voice_info_v1::voice_id)->kind;
    s.valid_fields = VGM_VOICE_KEY_ON | VGM_VOICE_ACTIVE | VGM_VOICE_LEVEL;
    if (id < 2) {
        const auto& v = id ? a.square2 : a.square1;
        s.key_on = v.enabled;
        s.level = v.volume;
        if (v.period > 7 && (v.sweepMode || v.period+(v.period >> v.sweepShift) <= 0x7ff)) {
            s.active = v.enabled && v.length > 0;
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock/(16*(v.period+1));
        }
    } else if (id == 2) {
        const auto& v = a.triangle;
        s.valid_fields = VGM_VOICE_KEY_ON | VGM_VOICE_ACTIVE;
        s.key_on = v.enabled;
        s.active = v.condition;
        if (v.period > 7) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock/(32*(v.period+1));
        }
    } else if (id == 3) {
        s.key_on = a.noise.enabled;
        s.active = a.noise.enabled && a.noise.length > 0 && a.noise.period > 0;
        s.level = a.noise.volume;
    } else if (id == 4 || id == 11) {
        s.valid_fields = VGM_VOICE_LEVEL;
        s.level = id == 4 ? a.dmc.sample : a.mmc5.dac;
    } else if (id <= 7) {
        const auto& v = a.vrc6.voice(id-5);
        s.key_on = v.enabled;
        s.active = v.enabled && !a.vrc6.halted();
        if (id == 7)
            s.valid_fields = VGM_VOICE_KEY_ON | VGM_VOICE_ACTIVE;
        else
            s.level = v.control & 15;
        if (!a.vrc6.halted() && (id == 7 || !(v.control & 128))) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock/((id == 7 ? 14 : 16)*((v.period >> a.vrc6.shift())+1));
        }
    } else if (id == 8) {
        const auto& f = a.fds;
        s.key_on = f.enabled;
        s.active = f.enabled && !f.writeEnabled && f.freq;
        s.level = std::min(f.volGain,32);
        if (s.active) {
            // The pinned unit advances its 24-bit phase by freq*64 every 16 cycles.
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock*f.freq/4194304.;
        }
    } else if (id >= 12) {
        const auto slot = id-12;
        const auto count = a.n163.count();
        const auto [frequency,length,volume] = a.n163.parameters(slot);
        s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_LEVEL;
        s.active = slot < count;
        s.level = volume;
        if (s.active && frequency) {
            s.valid_fields |= VGM_VOICE_FREQUENCY;
            s.frequency_hz = clock*frequency/(15.*count*65536*length);
        }
    } else {
        const auto& v = a.mmc5.voice(id-9);
        s.key_on = v.enabled;
        s.active = v.length > 0;
        s.level = v.volume;
        s.valid_fields |= VGM_VOICE_FREQUENCY;
        s.frequency_hz = clock/(16*(v.period+1));
    }
    return s;
}

void NsfMachine::Monitor::mute(uint32_t id, bool value) {
    auto& mask = driver.apu.mute;
    const auto bit = 1u << id;
    mask = value ? mask | bit : mask & ~bit;
}

float NsfMachine::Monitor::peak(uint32_t id, unsigned) const {
    return maximum[id];
}

size_t NsfMachine::drain(std::span<float> out) {
    if (out.size() > count)
        return 0;
    std::copy_n(pending.begin(),out.size(),out.begin());
    // The CPU may have completed a frame just beyond the requested horizon.
    // Count only delivered frames, including any pending when monitoring began.
    if (voices.enabled)
        for (size_t i=0; i<out.size(); ++i)
            for (size_t j=0; j<voices.maximum.size(); ++j)
                voices.maximum[j] = std::max(voices.maximum[j],inputs[i][j]);
    count -= out.size();
    if (count && !out.empty()) {
        std::move(pending.begin()+out.size(),pending.begin()+out.size()+count,pending.begin());
        std::move(inputs.begin()+out.size(),inputs.begin()+out.size()+count,inputs.begin());
    }
    return out.size();
}
#endif

Result<BusStep> NsfMachine::dispatch(uint64_t cycle) {
    const bool warned = driver.overrun;
    auto error = driver.cycle(cycle);
    pc = driver.pc;
    if (error)
        return std::move(*error);
#ifdef VGM_ENABLE_NSF
    voices.cycles = cycle+1;
    if (driver.apu.ready) {
        if (count == pending.size())
            return Diagnostic{ErrorCode::overflow,"NSF PCM window overflow",{},{}};
        const auto& a = driver.apu;
        auto& frame = inputs[count];
        for (size_t i=0; i<a.levels.size(); ++i)
            frame[i] = a.levels[i] / (i == 2 ? 256.f : i == 4 ? 127.f*16 : 15.f*16);
        std::ranges::copy(a.expansion,frame.begin()+a.levels.size());
        pending[count++] = float(driver.apu.left);
    }
#endif
    if (!warned && driver.overrun)
        pending_warning = Diagnostic{ErrorCode::overflow,"NSF PLAY overran its period, skipped calls",{},{}};
    BusStep step{1,driver.forwarded,uint32_t(driver.fetched),uint32_t(driver.sound_io)};
    step.returned = driver.idle();
    return step;
}

#ifdef VGM_ENABLE_NSF
std::optional<uint8_t> Cpu::bus_read(uint16_t a, bool fetch) {
    if (!fetch) {
        if ((a >= 0x4000 && a <= 0x4013) || a == 0x4015) {
            sound_io = true;
            return a == 0x4015 ? apu.status() : last_data;
        }
        if ((n.devices & 0x10) && a == 0x4800) {
            sound_io = true;
            return apu.n163.read();
        }
        if ((n.devices & 4) && ((a >= 0x4040 && a <= 0x407f) || a == 0x4090 || a == 0x4092)) {
            sound_io = true;
            const auto& f = apu.fds;
            if (!f.io)
                return last_data;
            const int level = a == 0x4090 ? f.volGain : a == 0x4092 ? f.sweepGain :
                              f.writeEnabled ? f.wave[a & 63] : f.curWave;
            return uint8_t((last_data & 0xc0) | (level & 63));
        }
        if ((n.devices & 8) && ((a >= 0x5000 && a <= 0x5007) ||
                                a == 0x5010 || a == 0x5011 || a == 0x5015)) {
            sound_io = true;
            if (a == 0x5010)
                return apu.mmc5.acknowledge();
            return a == 0x5015 ? apu.mmc5.status() : last_data;
        }
    }
    auto value = read(a,fetch);
    if ((n.devices & 8) && value)
        apu.mmc5.observe(a,*value);
    return value;
}

Status Cpu::transfer() {
    // The final cycle is a get. The pending CPU request is unchanged
    // through halt, dummy, optional alignment and get.
    if (--held) {
        if (!waiting && !n.pal) {
            if (bus.address == 0x4015) {
                sound_io = true;
                last_data = apu.status();
            } else if ((n.devices & 0x10) && bus.address == 0x4800) {
                sound_io = true;
                last_data = apu.n163.read();
            } else if (n.devices & 8)
                last_data = bus_read(bus.address,qe6502_is_fetch(bus) != 0).value_or(last_data);
        }
        return {};
    }
    auto& d = apu.dmc;
    const auto data = bus_read(d.address,false);
    if (!data)
        return Diagnostic{ErrorCode::unsupported,"unmapped NSF DMC read at "+std::to_string(d.address),{},{}};
    last_data = *data;
    d.supply(*data);
    halt_at.reset();
    return {};
}
#endif

Status Cpu::cycle(uint64_t now) {
    fetched = sound_io = false;
    forwarded.reset();
#ifdef VGM_ENABLE_NSF
    if (bool(qe6502_is_irq_asserted(&cpu)) != apu.irq())
        qe6502_irq_assert(&cpu,uint8_t(apu.irq()));
    if (!held && halt_at && now >= *halt_at &&
        (waiting || (!qe6502_is_write(bus) && (!n.pal || qe6502_is_fetch(bus)))))
        held = 3 + unsigned(now & 1);
    if (auto error = held ? transfer() : execute(now))
        return error;
    // A request created on the CPU bus is a load. One created by the
    // output unit consuming its buffer is a reload on the next put.
    const auto& d = apu.dmc;
    if (!d.request())
        halt_at.reset();
    else if (!halt_at)
        halt_at = now + 4 - (now & 1);
    apu.tick(n.devices);
    if (d.request() && !halt_at)
        halt_at = now + 1 + (now & 1);
    return {};
#else
    return execute(now);
#endif
}

Status Cpu::execute(uint64_t now) {
    if (waiting) {
        if (now < due)
            return {};
        started = now;
        schedule();
        enter(n.play);
    }
    if (!init && now-started >= (n.pal ? 1662607u : 1789773u))
        return Diagnostic{ErrorCode::overflow,"NSF PLAY time limit",{},{}};
    const auto a = bus.address;
    auto data = bus.bus;
    if (qe6502_is_write(bus)) {
        if (a < 0x2000)
            ram[a & 0x7ff] = data;
        else if (!(n.devices & 4) && a >= 0x6000 && a < 0x8000)
            ram[2048 + a-0x6000] = data;
#ifdef VGM_ENABLE_NSF
        else if ((a >= 0x4000 && a <= 0x4013) || a == 0x4015 || a == 0x4017) {
            sound_io = true;
            apu.write(a,data);
        } else if ((n.devices & 4) && (a == 0x4023 || (a >= 0x4040 && a <= 0x408a))) {
            sound_io = true;
            apu.fds.write(a,data);
        } else if ((n.devices & 8) && a == 0x5115) {
            // Cartridge PRG selection must not replace the NSF bank mapping.
        } else if (mmc5_ram(a)) {
            exram[a-0x5c00] = data;
        } else if ((n.devices & 8) && (a == 0x5205 || a == 0x5206)) {
            factor[a-0x5205] = data;
        } else if ((n.devices & 8) && apu.mmc5.write(a,data)) {
            sound_io = true;
        } else if ((n.devices & 0x10) && a == 0xf800) {
            sound_io = true;
            apu.n163.select(data);
        } else if ((n.devices & 0x10) && a == 0x4800) {
            sound_io = true;
            apu.n163.write(data);
        } else if ((n.devices & 1) && apu.vrc6.write(a,data))
            sound_io = true;
#endif
        else if ((n.devices & 0x20) && a == 0xc000) {
            sound_io = true;
            ay_address = data;
        } else if ((n.devices & 0x20) && a == 0xe000) {
            // The entire selector matters. Do not alias $18 to volume register 8.
            if (ay_address < 16)
                forwarded = BusWrite{{ChipId::ay8910,0},Variant(VGM_VARIANT_YM2149),
                                     {WriteKind::reg,0,ay_address,data,8},{}};
            else
                sound_io = true;
        } else if ((n.devices & 2) && a == 0x9010) {
            sound_io = true;
            fm_address = data;
        } else if ((n.devices & 2) && a == 0x9030) {
            forwarded = BusWrite{{ChipId::ym2413,0},Variant(VGM_VARIANT_VRC7),
                                 {WriteKind::reg,0,fm_address,data,8},{}};
        } else if ((n.devices & 4) && a >= 0x6000 && a < 0xe000) {
            if (!mapped[(a-0x6000) >> 12])
                return Diagnostic{ErrorCode::unsupported,"unmapped NSF FDS write at "+std::to_string(a),{},{}};
            ram[2048 + a-0x6000] = data;
        } else if ((n.devices & 4) && n.banked && a >= 0x5ff6 && a <= 0x5ffd)
            load_fds_page(a-0x5ff6,data);
        else if (n.banked && a >= 0x5ff8 && a <= 0x5fff)
            banks[a-0x5ff8] = data;
        else
            return Diagnostic{ErrorCode::unsupported,"unsupported NSF write at "+std::to_string(a),{},{}};
    } else {
        fetched = qe6502_is_fetch(bus) != 0;
        if (fetched)
            pc = a;
#ifdef VGM_ENABLE_NSF
        auto value = bus_read(a,fetched);
#else
        auto value = read(a,fetched);
#endif
        if (!value)
            return Diagnostic{ErrorCode::unsupported,
                (fetched ? "unmapped NSF fetch at " : "unmapped NSF read at ")+std::to_string(a),{},{}};
        data = *value;
        if (fetched)
            opcode = data;
    }
    last_data = data;
    bus = qe6502_tick(&cpu,data);
    if (qe6502_is_jammed(bus))
        return Diagnostic{ErrorCode::unsupported,"NSF JAM",{},{},opcode};
    if (qe6502_is_fetch(bus) && opcode == 0x60 && cpu.S == 0xff && bus.address == 0x200) {
        waiting = true;
        if (init) {
            init = false;
            due = now+1;
            schedule();
        }
        while (due < now+1) {
            overrun = true;
            schedule();
        }
    }
    return {};
}
}
