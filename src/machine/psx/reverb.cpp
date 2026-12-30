// SPDX-License-Identifier: MIT
// Register semantics and observed RAM access order: PSX-SPX, SPU Reverb Registers
// and Reverb Computation Order. Independent Kaiser-windowed halfband design.
#include "machine.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vgm::psx {
namespace {
double i0(double x) {
    double term = 1, sum = 1;
    for (int k = 1; k <= 36; ++k) {
        term *= x * x / (4 * k * k);
        sum += term;
    }
    return sum;
}
int16_t sat(int64_t v) { return int16_t(std::clamp<int64_t>(v, -32768, 32767)); }
int64_t mul(int64_t a, int64_t b) { return a * b >> 15; }
}
const std::array<int16_t, 39>& halfband() {
    static const auto taps = [] {
        std::array<int16_t, 39> h{};
        h[19] = 16384;
        for (int d = 1; d <= 19; d += 2) {
            double x = d / 20.0;
            double window = i0(15 * std::sqrt(1 - x * x)) / i0(15);
            double sinc = (d % 4 == 1 ? 1.0 : -1.0) / (std::numbers::pi * d);
            h[19 - d] = h[19 + d] = int16_t(std::lround(32768 * sinc * window));
        }
        return h;
    }();
    return taps;
}
Stereo Reverb::process(Bus& bus, std::span<const uint16_t, 32> r, Stereo input) {
    // Finish both sides before upsampling. On even frames pair holds the last
    // result, then the two decimated inputs. On odd frames only right is pending.
    up[head] = right ? Stereo{} : pair;
    down[head] = input;
    auto filter = [&](const auto& ring, int shift) {
        std::array<int64_t, 2> sum{};
        unsigned index = head;
        for (int16_t h : halfband()) {
            for (unsigned c = 0; c < 2; ++c)
                sum[c] += int64_t(h) * ring[index][c];
            index = index == 0 ? 38 : index - 1;
        }
        return Stereo{sat(sum[0] >> shift), sat(sum[1] >> shift)};
    };
    if (!right)
        pair = filter(down, 15);
    Stereo wet = filter(up, 14);
    head = (head + 1) % 39;

    const unsigned side = right ? 1 : 0;
    auto gain = [&](unsigned n) { return int64_t(int16_t(r[n])); };
    auto address = [&](unsigned n, unsigned subtract = 0) {
        constexpr unsigned mask = 0x3ffff;
        unsigned pos = cursor + ((4u * r[n] - subtract) & mask);
        if (pos > mask)
            pos += base;
        return pos & mask;
    };
    auto read = [&](unsigned n, unsigned subtract = 0) {
        return int64_t(int16_t(bus.sound_word(address(n, subtract))));
    };
    auto store = [&](unsigned n, int16_t value) {
        // With writes disabled the same slot is still a RAM read for IRQ purposes.
        if (bus.control & 128)
            bus.store_sound(address(n), uint16_t(value));
        else
            bus.sound_word(address(n));
    };
    const int64_t in = mul(pair[side], gain(30 + side));
    auto reflection = [&](int64_t delayed, int64_t previous) {
        auto v = previous + mul(in + mul(delayed, gain(7)) - previous, gain(2));
        return sat(gain(2) == -32768 ? -v : v);
    };
    // Preserve all 14 slots, including aliases between reflection and comb taps.
    auto same = read(16 + side);
    auto oldSame = read(10 + side, 1);
    auto cross = read(25 - side);
    store(10 + side, reflection(same, oldSame));
    auto oldCross = read(18 + side, 1);
    int64_t comb = read(12 + side) * gain(3);
    store(18 + side, reflection(cross, oldCross));
    comb += read(14 + side) * gain(4);
    comb += read(20 + side) * gain(5);
    comb += read(22 + side) * gain(6);
    auto a = read(26 + side, 4u * r[0]);
    auto b = read(28 + side, 4u * r[1]);
    auto allpass = [&](unsigned dest, int64_t signal, int64_t delay, int64_t g) {
        auto saved = sat(signal - mul(delay, g));
        store(dest, saved);
        return sat(delay + mul(saved, g));
    };
    auto first = allpass(26 + side, comb >> 15, a, gain(8));
    pair[side] = allpass(28 + side, first, b, gain(9));
    if (right && ++cursor == 0x40000)
        cursor = base;
    right = !right;
    return wet;
}
}
