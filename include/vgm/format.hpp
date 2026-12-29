// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/types.hpp>
#include <array>
#include <vector>

namespace vgm {
struct Limits {
    size_t input = 256u << 20, decoded = 256u << 20, gd3 = 1u << 20, banks = 256u << 20, memory = size_t{2} << 30;
    size_t commands = 16000000, same_tick = 1000000;
    uint64_t stream_writes = 1ull << 30;
};
enum class Mode { strict, compatibility };

struct Volume {
    ChipKey chip;
    bool paired, relative;
    uint16_t value;
    size_t offset{};
};
struct Metadata {
    uint32_t version{}, declared_ticks{}, declared_loop{}, rate{}, sega_interface{};
    uint16_t feedback{};
    uint8_t shift{}, sn_flags{}, ay_type{}, ay_flags{}, ym2203_flags{}, ym2608_flags{}, oki_flags{},
        k054539_flags{}, c140_type{}, es5503_channels{}, es5506_channels{}, c352_divider{};
    uint8_t volume_modifier{}, loop_base{}, loop_modifier{};
    std::array<uint32_t, 48> clocks{};
    std::array<std::string, 11> gd3;
    std::vector<Volume> volumes;
    uint8_t msm5205_flags{};
};
struct Write {
    ChipKey chip;
    Variant variant;
    RegisterWrite reg;
};
struct Compression {
    uint8_t method, bits, packed_bits, subtype;
    uint16_t parameter; // Bias, DPCM initial value or table entry count.
};
struct Block {
    uint8_t type, instance;
    size_t offset, length;
    uint32_t image_size{}, address{}, expanded{};
    std::optional<ChipKey> chip{};
    std::optional<Compression> compression{};
    Variant variant{};
    uint8_t region_id{};
    bool high_bytes{};
};
struct Transfer {
    uint8_t type;
    uint32_t from, to, length;
    std::optional<ChipKey> chip;
    Variant variant{};
};
struct Stream {
    uint8_t id{}, bank{}, step{}, base{}, port{}, reg{}, mode{};
    WriteKind kind{WriteKind::reg};
    uint8_t width_bits{8};
    uint32_t frequency{}, start{}, length{}, block{};
    std::optional<ChipKey> chip;
    Variant variant{};
};
struct Command {
    FilePosition source;
    uint8_t opcode;
    uint32_t wait{}; // VGM ticks or S98 SYNC units.
    std::variant<std::monostate, Write, Block, Transfer, Stream> payload{};
};
struct S98Info {
    std::optional<uint64_t> advance(uint32_t count, uint32_t& phase) const;
    uint32_t version{};
    uint32_t numerator{}, denominator{};
    uint64_t quotient{};
    uint32_t remainder{}, end_fraction{}, loop_fraction{};
    uint64_t loop_whole{};
    size_t tag{};
    std::array<uint8_t, 96> pan{}; // Chip ID * 2 + instance
};
struct Song {
    Mode mode{Mode::strict};
    Metadata metadata;
    std::vector<uint8_t> bytes;
    std::vector<ChipRequirement> chips;
    std::vector<Command> commands;
    std::vector<Diagnostic> warnings;
    std::optional<size_t> loop;
    uint64_t ticks{}, loop_ticks{};
    size_t same_tick_limit{};
    uint64_t stream_write_limit{};
    size_t rom_scratch{};
    std::array<size_t, 9> bank_sizes{}, block_counts{};
    std::optional<S98Info> s98;
};
Result<Song> probe(std::span<const uint8_t> input, Mode mode = Mode::strict, const Limits& limits = {});
Result<Song> probe_input(std::span<const uint8_t> input, Mode mode = Mode::strict, const Limits& limits = {});
} // namespace vgm
