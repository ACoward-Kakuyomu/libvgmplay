// SPDX-License-Identifier: MIT
#include "machine.hpp"
#include "cpu.hpp"
#include "dsp.hpp"
#include <vgm/player.h>
#include <algorithm>

namespace vgm {
namespace {
class SpcMachine final : public Machine {
public:
    SpcMachine(const SpcImage& source, size_t same_tick)
        : Machine(1024000,1,{VGM_PLAYER_FORMAT_SPC,0,same_tick,false}),
          image(source), cpu(image.restore()), dsp(cpu.state) {}

    size_t drain(std::span<float> out) override {
        if (out.size()>count) return 0;
        std::copy_n(pending.begin(),out.size(),out.begin());
        count-=out.size();
        if (count && !out.empty()) std::move(pending.begin()+out.size(),pending.begin()+out.size()+count,pending.begin());
        return out.size();
    }

private:
    const SpcImage& image;
    spc::Cpu cpu;
    spc::Dsp dsp;
    // Up to 256 ticks and one frame completed just beyond the exact horizon.
    std::array<float,2*((256*32000+44099)/44100+1)> pending{};
    size_t count{};

    Status reset() override {
        cpu=spc::Cpu(image.restore());
        dsp=spc::Dsp(cpu.state);
        count=0;
        return {};
    }
    Result<BusStep> dispatch(uint64_t) override {
        const bool instruction=cpu.boundary() && !cpu.stopped;
        cpu.tick();
        if (cpu.error) return *cpu.error;
        if (cpu.dsp_write) dsp.written(cpu.state,cpu.dsp_address());
        if (cpu.sample_due()) {
            if (count==pending.size())
                return Diagnostic{ErrorCode::overflow,"SPC PCM queue limit",{},{}};
            for (auto sample : dsp.sample(cpu.state)) pending[count++]=sample/32768.f;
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
