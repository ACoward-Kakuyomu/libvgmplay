// SPDX-License-Identifier: MIT
#pragma once
#include "machine.hpp"
#include <algorithm>
#include <cstdint>

namespace vgm {
struct MdxImage;
Result<std::unique_ptr<Machine>> start_mdx(const MdxImage&, uint32_t song, const Limits&, bool scan = false);

class MdxVolume {
    int value = 8;
    bool direct = false;
public:
    bool set(uint8_t raw) {
        if (raw > 15 && raw < 128) return false;
        direct = raw >= 128;
        value = raw & 127;
        return true;
    }
    void change(bool louder) {
        value = std::clamp(value + (louder == direct ? -1 : 1),0,direct ? 127 : 15);
    }
    int attenuation() const {
        return direct ? value : ((15-value)*29 + 5)/10;
    }
    int pcm8_gain16(int fade=0) const {
        // Convert stepped volume before applying the shared MDX attenuation.
        const int d=(direct ? value : (128-8*value)/3)+fade;
        if (d>=43) return 0;
        const int step=15-std::max(0,3*d-1)/8;
        // Three steps double the gain. Step 8 is unity (16/16).
        const int n=step+1;
        return ((4+n%3) << (n/3))/2;
    }
    uint8_t total_level(uint8_t base) const {
        return uint8_t(std::min(127,base + attenuation()));
    }
    static bool carrier(unsigned algorithm, unsigned slot) {
        // YM2151 register order: modulator 1, modulator 2, carrier 1, carrier 2.
        return slot == 3 || algorithm == 7 || (slot == 2 && algorithm >= 4) ||
               (slot == 1 && algorithm >= 5);
    }
};
}
