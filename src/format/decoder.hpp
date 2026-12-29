// SPDX-License-Identifier: MIT
#pragma once
#include "io/reader.hpp"
#include <vgm/plugin_api.h>
#include <string_view>
namespace vgm {
bool decode_text(std::string_view bytes, bool utf8, std::string& out);
bool valid_utf8(std::string_view bytes);
void append_utf8(std::string& field, uint32_t cp);
inline uint64_t register_caps(ChipId chip, uint32_t address) {
    if ((chip == ChipId::okim6258 || chip == ChipId::okim6295) && address >= 8 && address <= 12)
        return VGM_CAP_RUNTIME_CLOCK;
    if ((chip == ChipId::es5505 && address >= 0x40 && address < 0x80) ||
        (chip == ChipId::k007232 && (address == 0x14 || address == 0x15)) ||
        (chip == ChipId::okim6295 && address >= 14 && address <= 19) ||
        (chip == ChipId::c140 && ((address < 0x180 && (address & 15) == 4) ||
                                 (address >= 0x1f1 && address <= 0x1ff && (address & 1)))) ||
        (chip == ChipId::upd7759 && address == 3))
        return VGM_CAP_BANK;
    return 0;
}
struct Decoder {
    Song song;
    ByteReader r;
    Mode mode;
    const Limits& limits;
    size_t budget, banks;
    size_t start{}, loop{}, end{};
    size_t second_multi_pcm_clock_at{}, second_k054539_clock_at{};
    std::array<Variant, 48> variants{};
    std::array<size_t, 96> index{};
    size_t chip_count() const { return song.metadata.version >= 0x172 ? variants.size() : 41; }
    uint32_t old_fm{};
    std::optional<uint8_t> opcode{};
    std::array<uint32_t, 128> image_sizes{};
    template <class T> void append(std::vector<T>& list, T item, size_t at) {
        if (list.size() == list.capacity()) {
            if (list.size() > list.max_size() / 2)
                fail(at, "too many entries", ErrorCode::overflow);
            auto next = list.empty() ? 1 : list.size() * 2;
            charge(budget, next * sizeof(T), at);
            budget += list.capacity() * sizeof(T);
            list.reserve(next);
            charge(budget, (list.capacity() - next) * sizeof(T), at);
        }
        list.push_back(std::move(item));
    }
    void warn(size_t at, const char* message) {
        charge(budget, 128, at);
        append(song.warnings,
               Diagnostic{
                   ErrorCode::invalid_input, message, FilePosition{at, song.ticks, song.commands.size()}, {}},
               at);
    }
    ChipRequirement& require(ChipKey key, uint64_t caps, size_t at);
    void header();
    void s98();
    void s98_tags();
    void extra(size_t p);
    void gd3(size_t p);
    void commands();
    void write(Command& cmd);
    void block(Command& cmd, size_t& next);
    void stream(Command& cmd);
};
} // namespace vgm
