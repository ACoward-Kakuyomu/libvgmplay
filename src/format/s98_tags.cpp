// SPDX-License-Identifier: MIT
#include "decoder.hpp"

namespace vgm {
void Decoder::s98_tags() {
    const auto start_at = song.s98->tag;
    if (song.s98->version == 1) {
        const std::string_view title(reinterpret_cast<const char*>(song.bytes.data() + start_at),
                                     start - start_at);
        const auto n = title.find('\0');
        if (n == title.npos)
            fail(start_at, "unterminated S98 V1 title");
        if (n > budget / 6)
            fail(start_at, "S98 title memory limit", ErrorCode::overflow);
        charge(budget, n * 6, start_at);
        auto& field = song.metadata.gd3[0];
        if (!decode_text(title.substr(0, n), false, field)) {
            warn(start_at, "ignored invalid S98 V1 title");
            field.clear();
        }
        if (field.size() > limits.gd3)
            fail(start_at, "S98 title limit", ErrorCode::overflow);
        return;
    }
    std::string_view text(reinterpret_cast<const char*>(song.bytes.data() + start_at),
                          song.bytes.size() - start_at);
    if (!text.starts_with("[S98]")) {
        warn(start_at, "missing S98 tag signature");
        return;
    }
    text.remove_prefix(5);
    const bool utf8 = text.starts_with("\xef\xbb\xbf");
    if (utf8)
        text.remove_prefix(3);
    const auto base = song.bytes.size() - text.size();
    text = text.substr(0, text.find('\0'));
    if (text.size() > budget / 8)
        fail(base, "S98 tag memory limit", ErrorCode::overflow);
    charge(budget, text.size() * 8, base);
    constexpr std::string_view keys[]{"title", "game", "system", "artist", "year", "s98by",
                                      "comment", "genre", "copyright"};
    constexpr unsigned fields[]{0, 2, 4, 6, 8, 9, 10};
    std::array<std::string, std::size(keys)> values;
    bool seen[std::size(keys)]{};
    bool warned = false;
    for (size_t pos = 0; pos < text.size();) {
        const auto at = base + pos;
        auto line = text.substr(pos);
        line = line.substr(0, line.find('\n'));
        pos += line.size() + 1;
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        auto eq = line.find('=');
        if (eq == std::string_view::npos || eq > 9)
            continue;
        std::string key(line.substr(0, eq));
        for (auto& c : key)
            if (c >= 'A' && c <= 'Z')
                c = char(c + ('a' - 'A'));
        for (size_t i = 0; i < std::size(keys); ++i) {
            if (seen[i] || keys[i] != key)
                continue;
            if (decode_text(line.substr(eq + 1), utf8, values[i]))
                seen[i] = true;
            else {
                values[i].clear();
                if (!warned)
                    warn(at, "ignored invalid S98 tag encoding");
                warned = true;
            }
            break;
        }
    }
    auto& tags = song.metadata.gd3;
    for (size_t i = 0; i < std::size(fields); ++i)
        tags[fields[i]] = std::move(values[i]);
    for (size_t i = std::size(fields); i < std::size(keys); ++i) {
        if (!seen[i])
            continue;
        if (!tags[10].empty())
            tags[10] += '\n';
        tags[10] += keys[i];
        tags[10] += '=';
        tags[10] += values[i];
    }
    size_t remaining = limits.gd3;
    for (const auto& field : tags)
        charge(remaining, field.size(), start_at);
}
} // namespace vgm
