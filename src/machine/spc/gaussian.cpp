// SPDX-License-Identifier: MIT
// Independent synthesis from the Ryphecha/nocash formula, reference by Near.
// https://forums.nesdev.org/viewtopic.php?start=15&t=10586
// https://forums.nesdev.org/viewtopic.php?start=30&t=10586#p251534
#include "dsp.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vgm::spc {
namespace {
const auto gaussian=[] {
    std::array<double,512> w{};
    for (unsigned j=0;j<512;++j) {
        const double x=(511.5-j)*std::numbers::pi;
        w[j]=std::sin(x/800)/x*(0.42+0.50*std::cos(2*x/1023)+0.08*std::cos(4*x/1023));
    }
    std::array<int,512> taps{};
    // Each group also serves the phase reflected about the midpoint.
    for (unsigned i=0;i<128;++i) {
        const double scale=2048/(w[i]+w[255-i]+w[256+i]+w[511-i]);
        for (auto j : {i,255-i,256+i,511-i}) taps[j]=int(std::round(w[j]*scale));
    }
    return taps;
}();
}

int interpolate(uint8_t phase, std::array<int,4> s) {
    const int partial=((gaussian[255-phase]*s[0])>>11)+((gaussian[511-phase]*s[1])>>11)
                    + ((gaussian[256+phase]*s[2])>>11);
    return std::clamp(int16_t(partial)+((gaussian[phase]*s[3])>>11),-32768,32767)&~1;
}
}
