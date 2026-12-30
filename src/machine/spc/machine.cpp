// SPDX-License-Identifier: MIT
#include "machine.hpp"
#include "cpu.hpp"
#include "../stereo_voices.hpp"
#include "dsp.hpp"
#include <vgm/player.h>
#include <algorithm>

namespace vgm {
namespace {
constexpr size_t capacity = (256*32000+44099)/44100+1;
class SpcMachine final : public Machine, public StereoVoices<8,capacity> {
public:
    SpcMachine(const SpcImage& source, size_t same_tick)
        : Machine(1024000,1,{VGM_PLAYER_FORMAT_SPC,0,same_tick,false}),
          StereoVoices({"S-DSP 1","S-DSP 2","S-DSP 3","S-DSP 4","S-DSP 5","S-DSP 6","S-DSP 7","S-DSP 8"}),
          image(source), cpu(image.restore()), dsp(cpu.state) {}

    SynchronousVoices* monitor() override { return this; }
    vgm_voice_state_v1 state(uint32_t id) const override {
        const auto now = *cycle_time(cpu.cycles,1024000,1);
        const auto v = dsp.status(id);
        const auto& r = cpu.state.dsp;
        const unsigned base = id*16;
        vgm_voice_state_v1 s{};
        s.struct_size = sizeof(s);
        s.time = {now.tick,now.frac,0};
        s.valid_fields = VGM_VOICE_KEY_ON | VGM_VOICE_ACTIVE | VGM_VOICE_LEVEL |
                         VGM_VOICE_PAN | VGM_VOICE_INSTRUMENT;
        s.kind = (r[0x3d] & (1u<<id)) ? VGM_VOICE_NOISE : VGM_VOICE_PCM;
        s.key_on = v.keyed;
        s.active = v.active;
        s.level = v.gain >> 4;
        s.pan_mask = (r[base] ? 1u : 0u) | (r[base+1] ? 2u : 0u);
        s.instrument = r[base+4];
        return s;
    }
    vgm_status pcm_state(uint32_t id, vgm_pcm_voice_state_v1& out) override {
        if (id >= dsp.sources.size()) return VGM_INVALID_ARGUMENT;
        auto& source = dsp.sources[id];
        auto& range = source.range;
        out = {};
        out.struct_size = sizeof(out);
        out.voice_id = id;
        out.voice = state(id);
        out.format = VGM_PLAYER_PCM_SPC_BRR;
        out.trigger = range.trigger;
        out.material = range.material;
        if (!range.trigger || source.pending || out.voice.kind == VGM_VOICE_NOISE)
            return VGM_OK;
        const auto& s = cpu.state;
        if (!id || !(s.dsp[0x2d] & (1u << id))) {
            const unsigned pitch = s.dsp[id*16+2] + ((s.dsp[id*16+3] & 63) << 8);
            out.speed = 32000. * pitch / 4096.;
            out.valid_fields = VGM_PCM_SPEED;
        }
        out.length = range.inspect<9,16>(s.writes,[&](unsigned pos){ return s.ram[pos]; });
        out.material = range.material;
        if (out.length) {
            out.end = out.length;
            out.valid_fields |= VGM_PCM_START | VGM_PCM_END | VGM_PCM_RANGE | VGM_PCM_COMPLETE;
        }
        return VGM_OK;
    }
    vgm_status copy_samples(uint32_t id, uint64_t offset, std::span<int16_t> dst) override {
        vgm_pcm_voice_state_v1 current{};
        auto rc = pcm_state(id,current);
        if (rc != VGM_OK) return rc;
        if (!current.length) return VGM_UNSUPPORTED;
        if (offset > current.length || dst.size() > current.length-offset) return VGM_INVALID_ARGUMENT;
        const auto& source = dsp.sources[id];
        const auto& ram = cpu.state.ram;
        int16_t last = source.last, previous = source.previous;
        for (unsigned i=0; i<offset+dst.size(); ++i) {
            const auto pos = source.range.address + i/16*9;
            const auto byte = ram[pos+1+(i%16)/2];
            auto value = spc::brr_sample(ram[pos],i%2 ? byte&15 : byte>>4,last,previous);
            previous = last;
            last = value;
            if (i>=offset) dst[i-offset] = value;
        }
        return VGM_OK;
    }
    size_t drain(std::span<float> out) override {
        if (out.size()>count) return 0;
        std::copy_n(pending.begin(),out.size(),out.begin());
        count-=out.size();
        consume(out.size()/2,count/2);
        if (count && !out.empty()) std::move(pending.begin()+out.size(),pending.begin()+out.size()+count,pending.begin());
        return out.size();
    }

private:
    const SpcImage& image;
    spc::Cpu cpu;
    spc::Dsp dsp;
    // Up to 256 ticks and one frame completed just beyond the exact horizon.
    std::array<float,2*capacity> pending{};
    size_t count{};

    Status reset() override {
        cpu=spc::Cpu(image.restore());
        dsp=spc::Dsp(cpu.state);
        count=0;
        reset_frames();
        return {};
    }
    Result<BusStep> dispatch(uint64_t) override {
        const bool instruction=cpu.boundary() && !cpu.stopped;
        if (instruction) pc=cpu.state.pc;
        cpu.tick();
        if (cpu.error) return *cpu.error;
        if (cpu.dsp_write) dsp.written(cpu.state,cpu.dsp_address());
        if (cpu.sample_due()) {
            if (count==pending.size())
                return Diagnostic{ErrorCode::overflow,"SPC PCM queue limit",{},{}};
            for (auto sample : dsp.sample(cpu.state,muted,next_frame())) pending[count++]=sample/32768.f;
        }
        return BusStep{1,{},instruction,cpu.dsp_write};
    }
};
}

Result<ProgramRender> start_spc(const SpcImage& s, const Limits& limits) {
    const auto used=s.image.bytes().size()+s.image.ram_bytes();
    if (used>limits.memory || sizeof(SpcMachine)>limits.memory-used)
        return Diagnostic{ErrorCode::overflow,"SPC machine memory limit",{},{}};
    return ProgramRender{std::make_unique<SpcMachine>(s,limits.same_tick),
        SynchronousTrack{{ChipId(VGM_PLAYER_S_DSP),0},
            {sizeof(vgm_pcm_format_v1),2,32000,1,{VGM_OUTPUT_LEFT,VGM_OUTPUT_RIGHT}}},0,0};
}
}
