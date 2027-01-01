// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>

#include <vgm/time_base.hpp>

namespace vgm {

enum class ChipId : std::uint16_t {
    sn76489 = 0x00, ym2413, ym2612, ym2151, sega_pcm, rf5c68, ym2203, ym2608,
    ym2610, ym3812, ym3526, y8950, ymf262, ymf278b, ymf271, ymz280b,
    rf5c164, pwm, ay8910, game_boy, nes_apu, multi_pcm, upd7759, okim6258,
    okim6295, scc, k054539, huc6280, c140, k053260, pokey, qsound, scsp,
    wonderswan, vsu, saa1099, es5503, es5505, x1_010, c352, ga20 = 0x28,
    mikey = 0x29, k007232, k005289, msm5205, msm5232, bsmt2000, ics2115,
    s_dsp = 0x100, spu, pcm8, ppz8
};

struct ChipKey {
    ChipId id;
    std::uint8_t instance;
    auto operator<=>(const ChipKey&) const = default;
};

// Variant values are scoped to the chip ID. Zero selects its standard variant.
enum class Variant : std::uint32_t { standard = 0, alternate = 1, second_alternate = 2 };

struct CoreId {
    std::string value;
    bool operator==(const CoreId&) const = default;
};

struct ChipRequirement {
    ChipKey chip;
    Variant variant;
    std::uint64_t clock_hz;
    std::uint64_t required_caps;
};

struct FilePosition {
    std::uint64_t offset;
    std::uint64_t tick;
    std::uint64_t order;
};

enum class WriteKind : std::uint32_t { reg = 1, port, mmio, stereo, bank, clock };
enum class MemoryRegion : std::uint32_t { rom = 1, ram, wavetable };

struct RegisterWrite {
    WriteKind kind;
    std::uint32_t port;
    std::uint32_t address;
    std::uint32_t value;
    std::uint8_t width_bits;
};

struct MemoryWrite {
    MemoryRegion region;
    std::uint32_t region_id;
    std::uint64_t image_size;
    std::uint64_t address;
    // Borrowed input, bank or scratch storage. Consume before the next scheduler call.
    std::span<const std::byte> bytes;
};

struct TypedOperation {
    Time time;
    FilePosition source;
    ChipKey chip;
    Variant variant;
    std::variant<RegisterWrite, MemoryWrite> payload;
};

enum class ErrorCode : std::uint32_t { invalid_input, unsupported, overflow, core_failure };

struct Diagnostic {
    ErrorCode code;
    std::string message;
    std::optional<FilePosition> source;
    std::optional<ChipKey> chip;
    std::optional<std::uint8_t> opcode{};
};

using Status = std::optional<Diagnostic>; // Empty on success.
template<class T> using Result = std::variant<T, Diagnostic>;

}
