#pragma once

#include <cstdint>
#include <compare>
#include <optional>

namespace vgm {
[[nodiscard]] std::uint32_t ticks_per_second() noexcept;

struct Time {
    std::uint64_t tick{};
    std::uint32_t frac{};
    auto operator<=>(const Time&) const = default;
};

[[nodiscard]] std::optional<Time> add_time(Time left, Time right) noexcept;
[[nodiscard]] std::optional<std::uint64_t> frames_at(Time time, std::uint32_t rate) noexcept;

// Advance by units * numerator / denominator. Keep the phase unchanged on failure.
[[nodiscard]] std::optional<std::uint64_t> advance_ratio(
    std::uint64_t units, std::uint32_t numerator, std::uint32_t denominator,
    std::uint32_t& remainder) noexcept;
}
