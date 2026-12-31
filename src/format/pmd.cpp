// SPDX-License-Identifier: MIT
#include "pmd.hpp"
#include "decoder.hpp"
#include <algorithm>

namespace vgm {
namespace {
enum class PmdStream { fm, ssg, adpcm, rhythm, pattern };

// Positions in repeat operands use the file-byte-1 base, even inside patterns.
void scan(std::span<const uint8_t> body, size_t pos, size_t end, PmdStream kind,
          size_t patterns, bool allow_counts = false) {
    struct Repeat { size_t back, count; bool exit; };
    std::vector<Repeat> stack;
    const bool pattern = kind == PmdStream::pattern;
    const bool regular = !pattern && kind != PmdStream::rhythm;
    while (pos < end) {
        const size_t at = pos;
        const auto op = body[pos++];
        auto take = [&](size_t n) {
            if (n > end-pos) fail(at+1, "truncated PMD command");
            pos += n;
        };
        auto link = [&]() {
            take(2);
            return size_t(body[pos-2] | body[pos-1] << 8);
        };
        if (op == (pattern ? 0xff : 0x80)) {
            if (!stack.empty()) fail(at+1, "unclosed PMD repeat");
            if (pos != end && !(allow_counts && end-pos == 8))
                fail(pos+1, "unexpected data after PMD terminator");
            return;
        }
        if (kind == PmdStream::rhythm && op < 0x80) {
            if (op >= patterns) fail(at+1, "invalid PMD pattern number");
        } else if (op < 0x80) {
            take(1);
        } else if (pattern && op < 0xc0) {
            take(2);
        } else if (op == 0xf9) {
            const auto back = pos;
            auto count = link();
            if (count <= pos || count >= end) fail(at+1, "invalid PMD repeat target");
            stack.push_back({back,count,false});
        } else if (op == 0xf7) {
            if (stack.empty() || stack.back().exit || link() != stack.back().count)
                fail(at+1, "invalid PMD repeat exit");
            stack.back().exit = true;
        } else if (op == 0xf8) {
            if (stack.empty() || stack.back().count != pos)
                fail(at+1, "unmatched PMD repeat end");
            take(2);
            if (link() != stack.back().back) fail(at+1, "invalid PMD repeat back link");
            stack.pop_back();
        } else if (regular && op == 0xfc) {
            take(1);
            const auto tempo = body[pos-1];
            if (tempo >= 0xfd) take(1);
            else if (tempo > 250) fail(at+1, "unsupported PMD tempo", ErrorCode::unsupported);
        } else if (regular && op == 0xc0) {
            take(1);
            const auto sub = body[pos-1];
            if (sub >= 0xf8 || sub == 0xf5 || sub == 0xf6) take(1);
            else if (sub > 1) fail(at+1, "unsupported PMD control", ErrorCode::unsupported);
        } else if (op == 0xf6 && !pattern) {
            continue; // Loop point.
        } else if (regular && (op == 0xfb || op == 0xf3 || op == 0xf4)) {
            continue;
        } else if ((regular && (op == 0xfe || op == 0xfd || op == 0xf5 || op == 0xf1 ||
                                op == 0xca || op == 0xbb || op == 0xb2)) ||
                   (op == 0xff && (kind == PmdStream::fm || kind == PmdStream::adpcm)) ||
                   (pattern && op == 0xe8)) {
            take(1);
        } else if (regular && op == 0xfa) {
            take(2);
        } else if (kind == PmdStream::fm && op == 0xda) {
            take(3);
        } else if (kind == PmdStream::ssg && op == 0xf0) {
            take(4);
        } else {
            fail(at+1, "unsupported PMD command", ErrorCode::unsupported);
        }
    }
    fail(end+1, "missing PMD terminator");
}
} // namespace

Result<PmdLayout> inspect_pmd(std::span<const uint8_t> data) try {
    ByteReader r{data};
    if (data.size() > 65535) fail(0, "PMD size limit", ErrorCode::overflow);
    auto mode = r.u8(0);
    if (mode) fail(0, mode == 1 ? "PMD OPM mode" : "unknown PMD mode", ErrorCode::unsupported);
    const size_t header = r.u16(1);
    if (header != 24 && header != 26) fail(1, "invalid PMD header");
    r.bytes(1, header);
    const auto body = data.subspan(1);
    PmdLayout out;
    const size_t index = r.u16(23);
    if (index <= header || index > body.size()) fail(23, "invalid PMD rhythm index");
    for (size_t i = 0; i < out.parts.size(); ++i) {
        auto& part = out.parts[i];
        part = r.u16(1+2*i);
        if (part < header || part >= index) fail(1+2*i, "invalid PMD part");
    }
    size_t limit = body.size();
    if (header == 26) {
        out.tones = r.u16(25);
        if (out.tones < index+4 || out.tones > limit) fail(25, "invalid PMD tone offset");
        limit = out.tones-4;
        const auto gen = body[limit+2];
        if (gen < 0x40 || (gen != 0x40 && body[limit+3] != 0xfe))
            fail(limit+3, "unsupported PMD memo descriptor", ErrorCode::unsupported);
        const size_t table = r.u16(1+limit);
        if (table < out.tones+2u || table >= body.size()) fail(1+limit, "invalid PMD memo table");
        const size_t text = r.u16(1+table);
        if (text < out.tones+2u || text >= table || (text-out.tones-2)%26 ||
            body[text-2] != 0 || body[text-1] != 0xff)
            fail(1+table, "invalid PMD tone extent");
        out.tone_count = uint16_t((text-out.tones-2)/26);

        // Packed strings, followed by their offsets and a zero word.
        const std::array fields{&out.ppz, &out.pps, &out.ppc, &out.title, &out.composer};
        size_t field = gen >= 0x48 ? 0 : gen >= 0x42 ? 1 : 2;
        size_t next = text;
        for (size_t pos = table; ; pos += 2) {
            const auto start = r.u16(1+pos);
            if (!start) {
                if (next != table || pos+2 != body.size()) fail(1+pos, "invalid PMD memo end");
                break;
            }
            if (start != next || start >= table) fail(1+pos, "invalid PMD memo offset");
            std::string_view bytes(reinterpret_cast<const char*>(body.data()+start), table-start);
            auto len = bytes.find('\0');
            if (len == bytes.npos) fail(1+start, "unterminated PMD memo");
            std::string value;
            if (!decode_text(bytes.substr(0,len), false, value)) fail(1+start, "invalid PMD text");
            next = start+len+1;
            if (field < fields.size()) *fields[field] = std::move(value);
            else out.notes.push_back(std::move(value));
            ++field;
        }
    }
    const size_t first = r.u16(1+index);
    if (first <= index || first >= limit || (first-index)%2) fail(1+index, "invalid PMD pattern table");
    for (size_t pos = index; pos < first; pos += 2) {
        auto start = r.u16(1+pos);
        if (start < first || start >= limit || (!out.patterns.empty() && start <= out.patterns.back()))
            fail(1+pos, "invalid PMD pattern offset");
        out.patterns.push_back(start);
    }
    for (size_t i = 0; i < out.parts.size(); ++i) {
        const auto part = out.parts[i];
        size_t end = index;
        for (auto other : out.parts)
            if (other > part) end = std::min(end, size_t(other));
        const auto kind = i < 6 ? PmdStream::fm : i < 9 ? PmdStream::ssg :
                          i == 9 ? PmdStream::adpcm : PmdStream::rhythm;
        scan(body, part, end, kind, out.patterns.size());
    }
    for (size_t i = 0; i < out.patterns.size(); ++i) {
        const size_t end = i+1 < out.patterns.size() ? out.patterns[i+1] : limit;
        // MC 4.8a+ may append four TC/LC words before the memo descriptor.
        scan(body, out.patterns[i], end, PmdStream::pattern, out.patterns.size(),
             end == limit && header == 26 && body[limit+2] >= 0x48);
    }
    return out;
} catch (const Diagnostic& d) { return d; }
} // namespace vgm
