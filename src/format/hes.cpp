// SPDX-License-Identifier: MIT
#include "hes.hpp"
#include "decoder.hpp"
#include <vgm/player.h>
#include <algorithm>

namespace vgm {
namespace {
constexpr size_t rom_size = 0x100000, ram_base = 0x1f0000, ram_size = 0x8000;

// Check each physical interval before converting it to a compact coverage index.
size_t mapped(size_t address, size_t length, size_t at) {
    if (address >= 0x200000 || length > 0x200000 - address)
        fail(at, "HES address outside 21-bit space");
    if (address < rom_size && length <= rom_size - address)
        return address;
    if (address >= ram_base && address < ram_base + ram_size && length <= ram_base + ram_size - address)
        return rom_size + (address - ram_base);
    fail(at, "unsupported HES memory region", ErrorCode::unsupported);
}
}

Result<HesImage> probe_hes(std::span<const uint8_t> bytes, Mode mode, const Limits& limits) try {
    ByteReader r{bytes};
    if (r.u32(0) != 0x4d534548) // HESM
        fail(0, "invalid HES signature");
    if (r.u8(4))
        fail(4, "unsupported HES version", ErrorCode::unsupported);
    const auto initial = r.u8(5);
    const auto request = r.u16(6);
    std::array<uint8_t, 8> mpr{};
    std::ranges::copy(r.bytes(8, 8), mpr.begin());
    const size_t entry = (size_t(mpr[request >> 13]) << 13) | (request & 0x1fff);
    const auto entry_index = mapped(entry, 1, 6);
    if (bytes.size() == 16)
        fail(16, "missing HES DATA");

    // Account for both the immutable initial RAM and the execution copy.
    constexpr size_t storage = rom_size + ram_size + (rom_size + ram_size) / 8;
    ProgramSpec spec{VGM_PLAYER_FORMAT_HES, 0, 0, 255, initial, {}, ram_size, {}};
    Decoder d{{}, r, mode, limits, limits.memory, limits.banks};
    charge(d.budget, storage, 0);
    charge(d.budget, ram_size, 0);
    charge(d.budget, bytes.size(), 0);
    auto image = ProgramImage::probe(bytes, spec, limits);
    if (auto* error = std::get_if<Diagnostic>(&image))
        return *error;
    HesImage h{std::get<ProgramImage>(std::move(image)), request, mpr,
               std::vector<uint8_t>(rom_size, 0xff), std::vector<uint8_t>(ram_size),
               std::vector<bool>(rom_size + ram_size), {}};
    size_t blocks = 0;
    for (size_t at = 16; at < bytes.size();) {
        if (++blocks > limits.commands)
            fail(at, "HES block limit", ErrorCode::overflow);
        r.bytes(at, 16);
        if (r.u32(at) != 0x41544144) // DATA
            fail(at, "unknown HES block", ErrorCode::unsupported);
        const auto length = r.u32(at + 4);
        const auto payload = r.bytes(at + 16, length);
        const auto start = mapped(r.u32(at + 8), length, at + 8);
        if (r.u32(at + 12)) {
            if (mode == Mode::strict)
                fail(at + 12, "nonzero HES reserved field");
            d.warn(at + 12, "ignored HES reserved field");
        }
        if (start < rom_size)
            charge(d.banks, length, at + 4);
        bool overlap = false;
        for (size_t i = start; i < start + length; ++i) {
            overlap |= h.supplied[i];
            h.supplied[i] = true;
        }
        if (overlap) {
            if (mode == Mode::strict)
                fail(at + 8, "overlapping HES DATA");
            d.warn(at + 8, "overlapping HES DATA, later block wins");
        }
        auto* dest = start < rom_size ? h.rom.data() + start : h.ram.data() + (start - rom_size);
        std::ranges::copy(payload, dest);
        at += 16;
        at += length;
    }
    if (!h.supplied[entry_index])
        fail(6, "missing HES request code");
    h.warnings = std::move(d.song.warnings);
    return h;
} catch (const Diagnostic& error) {
    return error;
}
}
