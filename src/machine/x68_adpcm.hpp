// SPDX-License-Identifier: MIT
#pragma once
#include "machine.hpp"

namespace vgm {
// The native decoder consumes the current byte on its low nibble. Project
// deadlines onto its frame grid, including free-running phase during rests.
struct X68Adpcm {
    static constexpr uint64_t master = 8000000, native = 176400;
    static constexpr uint64_t period = native*6144; // LCM of master cycles per nibble
    static constexpr unsigned cycles[]{2048,1536,1024,768,512};
    unsigned rate{4};
    uint64_t increment{master*6}, phase{period}; // initial 4 MHz / 512
    uint64_t frame{}, origin{}, remainder{};
    size_t source{};
    std::span<const uint8_t> data;
    size_t sent{};

    void start(uint64_t cycle, size_t pos, std::span<const uint8_t> sample) {
        origin = cycle;
        source = pos;
        data = sample;
        sent = 1;
        auto tail = cycle%master*native;
        remainder = tail%master;
        auto now = cycle/master*native + tail/master;
        if (now > frame) {
            // Each frame consumes whole steps before adding its increment.
            phase = (phase%period + (now-frame-1)%period*increment)%period + increment;
            frame = now;
        }
        increment = master*(6144/cycles[rate]);
    }
    static BusWrite pan_write(unsigned pan, size_t pos) {
        return {{ChipId::okim6258,0},{},{WriteKind::reg,0,2,pan==0 || pan==3 ? pan^3 : pan,8},pos};
    }
    void key_on(std::span<BusWrite,5> out, unsigned pan) const {
        constexpr auto chip = ChipId::okim6258;
        constexpr unsigned divider[]{0,1,2,1,2};
        unsigned hz = rate < 3 ? 4000000 : 8000000;
        out[0] = {{chip,0},Variant::standard,{WriteKind::clock,0,0,hz,32},source};
        auto reg = [&](unsigned i, unsigned address, unsigned value) {
            out[i] = {{chip,0},Variant::standard,{WriteKind::reg,0,address,value,8},source};
        };
        reg(1,12,divider[rate]);
        out[2]=pan_write(pan,source);
        reg(3,0,2);
        reg(4,1,data.front());
    }
    uint64_t schedule(uint64_t cycle, uint64_t& remaining) const {
        auto wait=data.empty() ? remaining : std::min(remaining,delay(cycle));
        remaining-=wait;
        return wait;
    }
    BusStep transfer(uint64_t cycle, uint64_t& remaining) {
        RegisterWrite w{WriteKind::reg,0,0,1,8};
        if (sent==data.size()) data={};
        else w={WriteKind::reg,0,1,data[sent++],8};
        return BusStep{schedule(cycle,remaining),BusWrite{{ChipId::okim6258,0},{},w,source},0};
    }
    uint64_t delay(uint64_t cycle) const {
        // Supply during the preceding high nibble. Stop at the next low
        // boundary instead, preserving the last high for its full interval.
        uint64_t step = uint64_t(sent)*2 - (sent < data.size() ? 1 : 0);
        auto frames = ((step+1)*period-phase+increment-1)/increment;
        auto offset = (frames-1)/native*master + (((frames-1)%native+1)*master-remainder+native-1)/native;
        return offset-(cycle-origin);
    }
};
}
