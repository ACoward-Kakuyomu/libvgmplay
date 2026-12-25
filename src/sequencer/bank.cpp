// SPDX-License-Identifier: MIT
#include <vgm/scheduler.hpp>
#include <algorithm>

namespace vgm {
Status Scheduler::block(const Command& cmd, const Block& b, Step& step) {
    auto data = std::span(song_.bytes).subspan(b.offset, b.length);
    if (b.chip) {
        const bool ram = b.type == 0x87 || b.type >= 0xc0;
        const uint64_t size = b.type < 0xc0 ? b.image_size : (uint64_t{1} << (b.type < 0xe0 ? 16 : 32));
        if (b.high_bytes) {
            if (!expanded_rom_.capacity())
                expanded_rom_.reserve(song_.rom_scratch);
            expanded_rom_.resize(data.size() * 2);
            for (size_t i = 0; i < data.size(); ++i)
                expanded_rom_[2 * i + 1] = data[i];
            data = expanded_rom_;
        }
        MemoryWrite w{ram ? MemoryRegion::ram : MemoryRegion::rom, b.region_id, size, b.address,
                      std::as_bytes(data)};
        step.write = TypedOperation{step.time, cmd.source, *b.chip, b.variant, w};
        return {};
    }
    if (b.type == 0x7f) {
        auto c = *b.compression;
        tables_[c.method][c.subtype] = &b;
        return {};
    }
    if (repeated_)
        return {};
    auto id = b.type & 63;
    auto& bank = banks_[id];
    auto& bytes = bank.bytes;
    if (bank.blocks.empty()) {
        bytes.reserve(song_.bank_sizes[id]);
        bank.blocks.reserve(song_.block_counts[id]);
    }
    auto start = bytes.size();
    if (!b.compression)
        bytes.insert(bytes.end(), data.begin(), data.end());
    else {
        auto c = *b.compression;
        const auto* table = tables_[c.method][c.subtype];
        bool lookup = c.method || c.subtype == 2;
        if (lookup && (!table || table->compression->bits != c.bits ||
                       table->compression->packed_bits != c.packed_bits))
            return Diagnostic{
                ErrorCode::invalid_input, "missing or incompatible PCM table", cmd.source, {}, cmd.opcode};

        unsigned stride = (c.bits + 7) / 8;
        auto mask = UINT32_MAX >> (32 - c.bits);
        uint32_t state = c.parameter;
        uint64_t buffer = 0;
        unsigned available = 0;
        size_t pos = 0;
        // Decoder has verified the exact packed byte count for all output values.
        for (size_t i = 0; i < b.expanded; i += stride) {
            while (available < c.packed_bits) {
                buffer = (buffer << 8) | data[pos++];
                available += 8;
            }
            available -= c.packed_bits;
            uint32_t value = uint32_t(buffer >> available) & (UINT32_MAX >> (32 - c.packed_bits));
            if (lookup) {
                if (value >= table->compression->parameter) {
                    bytes.resize(start);
                    return Diagnostic{
                        ErrorCode::invalid_input, "PCM table index out of range", cmd.source, {}, cmd.opcode};
                }
                size_t at = table->offset + value * stride;
                value = 0;
                for (unsigned j = 0; j < stride; ++j)
                    value |= uint32_t(song_.bytes[at + j]) << (8 * j);
                if (c.method) {
                    state = (state + value) & mask;
                    value = state;
                }
            } else {
                if (c.subtype == 1)
                    value <<= c.bits - c.packed_bits;
                value += c.parameter;
            }
            value &= mask;
            for (unsigned j = 0; j < stride; ++j)
                bytes.push_back(uint8_t(value >> (8 * j)));
        }
    }
    bank.blocks.push_back({start, b.expanded});
    return {};
}
} // namespace vgm
