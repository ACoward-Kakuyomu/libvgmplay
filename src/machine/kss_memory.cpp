// SPDX-License-Identifier: MIT
#include "kss_memory.hpp"
#include <algorithm>

namespace vgm {
Result<KssMemory> KssMemory::start(const KssImage& k, uint32_t song) {
    auto state = k.image.start(song, [](const ProgramImage&, ProgramState&) -> Status { return {}; });
    if (auto* d = std::get_if<Diagnostic>(&state))
        return *d;
    return KssMemory(k, std::get<ProgramState>(std::move(state)));
}

KssMemory::KssMemory(const KssImage& k, ProgramState state) : k_(k), state_(std::move(state)) {
    reset();
}

void KssMemory::reset() {
    rom_ = {};
    auto& ram = state_.ram;
    std::fill(ram.begin(), ram.end(), 0);
    std::fill_n(ram.begin(), 0x4000, 0xc9);
    // KSS v1.03 loading process: writable WRTPSG and RDPSG, then the file overlay.
    constexpr uint8_t helpers[]{0xd3, 0xa0, 0xf5, 0x7b, 0xd3, 0xa1, 0xf1, 0xc9,
                                0xd3, 0xa0, 0xdb, 0xa2, 0xc9};
    constexpr uint8_t entries[]{0xc3, 1, 0, 0xc3, 9, 0};
    std::ranges::copy(helpers, ram.begin() + 1);
    std::ranges::copy(entries, ram.begin() + 0x93);
    const auto data = k_.image.bytes().subspan(k_.body);
    const auto count = std::min<size_t>(data.size(), k_.length);
    std::copy_n(data.begin(), count, ram.begin() + k_.load);
    missing_at_ = k_.load + count;
}

void KssMemory::select16(uint8_t value) {
    if (k_.small_banks)
        return;
    const unsigned index = unsigned(value) - k_.first_bank;
    if (index >= k_.banks) {
        rom_ = {};
        return;
    }
    const auto base = k_.body + k_.length + index * 16384;
    rom_ = {base, base + 8192};
}

Result<uint8_t> KssMemory::read(uint16_t address) const {
    if (address >= 0x8000 && address < 0xc000) {
        if (auto base = rom_[(address >> 13) & 1]) {
            const auto at = *base + (address & 8191);
            if (at >= k_.image.bytes().size())
                return Diagnostic{ErrorCode::invalid_input, "missing KSS bank byte", FilePosition{at, 0, 0}, {}};
            return k_.image.bytes()[at];
        }
    }
    if (address >= missing_at_ && address < k_.load + k_.length &&
        !state_.ram[65536 + address - missing_at_])
        return Diagnostic{ErrorCode::invalid_input, "missing KSS initial byte",
                          FilePosition{k_.body + address - k_.load, 0, 0}, {}};
    return state_.ram[address];
}

std::optional<RegisterWrite> KssMemory::write(uint16_t address, uint8_t value) {
    if (address >= 0x8000 && address < 0xc000) {
        auto& window = rom_[(address >> 13) & 1];
        if (k_.small_banks && (address == 0x9000 || address == 0xb000)) {
            const unsigned index = unsigned(value) - k_.first_bank;
            if (index < k_.banks)
                window = k_.body + k_.length + index * 8192;
            else
                window.reset();
            return {};
        }
        if (!k_.ram_mode || window) {
            // KSS maps both windows directly. Reads still see the selected ROM.
            const bool plus = address >= 0xb800;
            const unsigned offset = unsigned(address) - (plus ? 0xb800u : 0x9800u);
            const unsigned wave = plus ? 160 : 128;
            if (offset < wave)
                return RegisterWrite{WriteKind::port, plus ? 4u : 0u, offset, value, 8};
            const auto reg = offset - wave;
            if (reg < 10)
                return RegisterWrite{WriteKind::port, 1, reg, value, 8};
            if (reg < 15)
                return RegisterWrite{WriteKind::port, 2, reg - 10, value, 8};
            if (reg == 15)
                return RegisterWrite{WriteKind::port, 3, 0, value, 8};
            return {};
        }
    }
    state_.ram[address] = value;
    if (address >= missing_at_ && address < k_.load + k_.length)
        state_.ram[65536 + address - missing_at_] = 1;
    return {};
}
}
