// SPDX-License-Identifier: MIT
#include <vgm/time_base.hpp>

#include <limits>

namespace vgm {

std::optional<Time> add_time(Time left, Time right) noexcept {
    const auto fraction = std::uint64_t{left.frac} + right.frac;
    const auto carry = fraction >> 32;
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    if (right.tick > max - left.tick || carry > max - left.tick - right.tick) {
        return std::nullopt;
    }
    return Time{left.tick + right.tick + carry, static_cast<std::uint32_t>(fraction)};
}

std::optional<std::uint64_t> frames_at(Time time, std::uint32_t rate) noexcept {
    if (rate == 0) {
        return std::nullopt;
    }
    // Divide the whole seconds first. The remaining whole ticks and the high
    // word of frac * rate fit in uint64_t. The low word cannot affect the floor.
    const auto base = ticks_per_second();
    const auto seconds = time.tick / base;
    const auto tail = ((time.tick % base) * rate + ((std::uint64_t{time.frac} * rate) >> 32)) / base;
    if (seconds > (std::numeric_limits<std::uint64_t>::max() - tail) / rate) {
        return std::nullopt;
    }
    return seconds * rate + tail;
}

std::optional<std::uint64_t> advance_ratio(
    std::uint64_t units, std::uint32_t numerator, std::uint32_t denominator,
    std::uint32_t& remainder) noexcept {
    if (denominator == 0 || remainder >= denominator) {
        return std::nullopt;
    }
    const auto whole = units / denominator;
    const auto tail = (units % denominator) * numerator + remainder;
    const auto extra = tail / denominator;
    if (numerator != 0 && whole > (std::numeric_limits<std::uint64_t>::max() - extra) / numerator) {
        return std::nullopt;
    }
    remainder = static_cast<std::uint32_t>(tail % denominator);
    return whole * numerator + extra;
}

}
