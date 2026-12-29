// SPDX-License-Identifier: MIT
#include "psf.hpp"
#include "decoder.hpp"
#include <vgm/player.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <locale>
#include <map>
#include <sstream>
#define ZLIB_CONST
#include <zlib.h>

namespace vgm {
namespace {
constexpr uint32_t ram = 2u << 20;
uint32_t physical(uint32_t address, size_t at) {
    if (address < ram || address - 0x80000000u < ram || address - 0xa0000000u < ram)
        return address & (ram - 1);
    fail(at, "PSF address outside RAM");
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && uint8_t(s.front()) <= 32)
        s.remove_prefix(1);
    while (!s.empty() && uint8_t(s.back()) <= 32)
        s.remove_suffix(1);
    return s;
}
uint64_t milliseconds(std::string_view s, size_t at) {
    auto dot = s.find_first_of(".,");
    uint64_t ms = 0;
    if (dot != s.npos) {
        auto part = s.substr(dot + 1);
        if (part.empty() || part.find_first_not_of("0123456789") != part.npos)
            fail(at, "invalid PSF fraction");
        for (size_t i = 0; i < 3; ++i)
            ms = ms * 10 + (i < part.size() ? unsigned(part[i] - '0') : 0);
        if (part.size() > 3 && part[3] >= '5')
            ++ms;
        s = s.substr(0, dot);
    }
    uint64_t seconds = 0;
    for (unsigned i = 0;; ++i) {
        auto colon = s.find(':');
        auto part = s.substr(0, colon);
        uint64_t n = 0;
        auto end = part.data() + part.size();
        auto r = std::from_chars(part.data(), end, n);
        if (i > 2 || r.ec != std::errc{} || r.ptr != end || (i && n >= 60))
            fail(at, "invalid PSF time");
        if (seconds > (UINT64_MAX - n) / 60)
            fail(at, "PSF time overflow", ErrorCode::overflow);
        seconds = seconds * 60 + n;
        if (colon == s.npos)
            break;
        s.remove_prefix(colon + 1);
    }
    if (seconds > (UINT64_MAX - ms) / 1000)
        fail(at, "PSF time overflow", ErrorCode::overflow);
    return seconds * 1000 + ms;
}
using Tags = std::map<std::string, std::string>;
Tags tags(std::string_view s, size_t at, Mode mode, std::vector<Diagnostic>& warnings) {
    Tags values;
    if (s.empty())
        return values;
    if (!s.starts_with("[TAG]") || s.find('\0') != s.npos)
        fail(at, "invalid PSF tag block");
    s.remove_prefix(5);
    std::string previous;
    while (!s.empty()) {
        auto lf = s.find('\n');
        auto line = trim(s.substr(0, lf));
        s.remove_prefix(lf == s.npos ? s.size() : lf + 1);
        if (line.empty())
            continue;
        auto eq = line.find('=');
        std::string key(trim(line.substr(0, eq)));
        if (eq == line.npos || key.empty() || (key.front() >= '0' && key.front() <= '9'))
            fail(at, "invalid PSF tag");
        for (auto& c : key) {
            if (c >= 'A' && c <= 'Z')
                c = char(c - 'A' + 'a');
            if (c != '_' && !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9'))
                fail(at, "invalid PSF tag name");
        }
        auto [it, added] = values.try_emplace(key);
        if (!added) {
            if (previous != key || key[0] == '_' || key == "length" || key == "fade" || key == "volume" ||
                key == "utf8")
                fail(at, "duplicate PSF tag");
            it->second += '\n';
        }
        it->second += trim(line.substr(eq + 1));
        previous = key;
    }
    bool utf8 = values.contains("utf8");
    if (utf8 && values.at("utf8") != "1")
        fail(at, "unsupported PSF encoding", ErrorCode::unsupported);
    bool converted = false;
    for (auto& [key, value] : values) {
        if (utf8) {
            if (!valid_utf8(value))
                fail(at, "invalid PSF UTF-8");
        } else if (std::ranges::any_of(value, [](unsigned char c) { return c >= 128; })) {
            std::string decoded;
            if (mode == Mode::strict || !decode_text(value, false, decoded))
                fail(at, "invalid or unmarked PSF text");
            converted = true;
            value = std::move(decoded);
        }
        if (key.front() == '_' && key != "_refresh" && !key.starts_with("_lib"))
            fail(at, "unsupported PSF control tag", ErrorCode::unsupported);
    }
    if (converted)
        warnings.push_back(
            {ErrorCode::invalid_input, "interpreted unmarked PSF text as Windows-31J", {}, {}});
    return values;
}
std::vector<std::string> dependencies(const Tags& fields, std::string_view name, size_t at,
                                      Mode mode, Limits& remaining, std::vector<Diagnostic>& warnings) {
    std::map<unsigned, std::string_view> ordered;
    auto directory = name.substr(0, name.rfind('/') + 1);
    for (const auto& [key, value] : fields) {
        if (!key.starts_with("_lib"))
            continue;
        unsigned index = 1;
        if (key.size() > 4) {
            auto end = key.data() + key.size();
            auto n = std::from_chars(key.data() + 4, end, index);
            if (n.ec != std::errc{} || n.ptr != end || key[4] == '0' || index < 2)
                fail(at, "invalid PSF dependency number");
        }
        ordered.emplace(index, value);
    }
    unsigned next = fields.contains("_lib") ? 1 : 2;
    std::vector<std::string> refs;
    for (auto [index, value] : ordered) {
        if (index != next++) {
            if (mode == Mode::strict)
                fail(at, "gap in PSF dependencies");
            warnings.push_back({ErrorCode::invalid_input, "ignored PSF dependencies after gap", {}, {}});
            break;
        }
        if (refs.size() == 255)
            fail(at, "PSF application limit", ErrorCode::overflow);
        charge(remaining.memory, 3 * (directory.size() + value.size()), at);
        auto& path = refs.emplace_back(directory);
        path.append(value);
        std::ranges::replace(path, '\\', '/');
    }
    return refs;
}

PsfImage parse(std::span<const uint8_t> data, Mode mode, Limits limits, std::string_view name) {
    ByteReader r{data};
    if (data.size() > limits.input)
        fail(0, "PSF input limit", ErrorCode::overflow);
    if (r.u24(0) != 0x465350)
        fail(0, "invalid PSF signature");
    if (r.u8(3) != 1)
        fail(3, "unsupported PSF version", ErrorCode::unsupported);
    auto reserved = r.bytes(16, r.u32(4));
    size_t at = 16 + reserved.size();
    auto packed = r.bytes(at, r.u32(8));
    if (packed.empty())
        fail(at, "empty PSF program", ErrorCode::unsupported);
    if (crc32(0, packed.data(), static_cast<uInt>(packed.size())) != r.u32(12))
        fail(12, "PSF compressed CRC mismatch");
    size_t tail = at + packed.size();
    if (data.size() - tail > 50000 || data.size() - tail > limits.gd3)
        fail(tail, "PSF tag limit", ErrorCode::overflow);
    limits.input -= data.size();
    charge(limits.memory, data.size(), 0);
    charge(limits.memory, 4 * (data.size() - tail), tail);
    std::vector<Diagnostic> warnings;
    auto fields =
        tags({reinterpret_cast<const char*>(data.data() + tail), data.size() - tail}, tail, mode, warnings);
    auto refs = dependencies(fields, name, tail, mode, limits, warnings);
    auto budget = limits.memory;
    charge(budget, ram + 128 * 1024, at);
    charge(budget, 512 * 1024, at); // SPU RAM
    // The input buffer and the owned ProgramImage text coexist during probe.
    auto cap = std::min<size_t>({2033664, limits.decoded, budget / 2});
    if (!cap)
        fail(at, "PSF decoded limit", ErrorCode::overflow);
    std::vector<uint8_t> decoded(cap);
    z_stream z{};
    z.next_in = packed.data();
    z.avail_in = static_cast<uInt>(packed.size());
    z.next_out = decoded.data();
    z.avail_out = static_cast<uInt>(cap);
    if (inflateInit(&z) != Z_OK)
        fail(at, "PSF inflate initialization failed", ErrorCode::overflow);
    // One bounded call. Z_FINISH cannot spin on truncated input.
    int status = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    if (status == Z_BUF_ERROR && !z.avail_out)
        fail(at, "PSF decoded limit", ErrorCode::overflow);
    if (status != Z_STREAM_END || z.avail_in)
        fail(at + packed.size() - z.avail_in, "invalid PSF zlib stream");
    decoded.resize(cap - z.avail_out);
    limits.decoded -= decoded.size();
    charge(limits.memory, decoded.size(), at);
    ByteReader exe{decoded};
    if (decoded.size() < 2048 || !std::ranges::equal(exe.bytes(0, 8), std::string_view("PS-X EXE")))
        fail(at, "invalid PS-X EXE header");
    auto load = physical(exe.u32(24), at), length = exe.u32(28);
    const auto actual = uint32_t(decoded.size() - 2048);
    if (length > actual ||
        std::ranges::any_of(exe.data.subspan(2048 + length), [](uint8_t b) { return b != 0; })) {
        const bool standalone = name.empty() && refs.empty();
        auto context = standalone ? "standalone" :
                       name.empty() ? "root referencing " + refs.front() : std::string(name);
        if (mode == Mode::strict || (standalone && (!length || length > actual)))
            throw Diagnostic{ErrorCode::invalid_input, "invalid PS-X EXE text size " + context, {}, {}};
        warnings.push_back({ErrorCode::invalid_input, "PSF " + context + " declared " +
                            std::to_string(length) + ", using actual " + std::to_string(actual), {}, {}});
        length = actual;
    }
    if (!length || length > ram - load)
        fail(at, "invalid PS-X EXE placement");
    auto pc = exe.u32(16), sp = exe.u32(48);
    if (length % 2048)
        warnings.push_back({ErrorCode::invalid_input, "PS-X EXE text size not a multiple of 2048", {}, {}});
    Limits inner = limits;
    inner.input = inner.decoded = cap;
    inner.memory = ram + budget - cap;
    ProgramSpec spec{VGM_PLAYER_FORMAT_PSF1, 1, 0, 0, 0, 1, ram, {}};
    for (const auto& ref : refs)
        if (std::ranges::find(spec.resources, ref) == spec.resources.end())
            spec.resources.push_back(ref);
    auto result = ProgramImage::probe(exe.bytes(2048, length), spec, inner);
    if (auto* d = std::get_if<Diagnostic>(&result))
        throw *d;
    PsfImage s{std::get<ProgramImage>(std::move(result)), load, pc, sp};
    s.base = fields.contains("_lib");
    s.name = name;
    s.refs = std::move(refs);
    s.mode = mode;
    s.remaining = limits;
    s.warnings = std::move(warnings);
    s.title = std::move(fields["title"]);
    s.artist = std::move(fields["artist"]);
    if (fields.contains("length"))
        s.duration = milliseconds(fields.at("length"), tail);
    if (fields.contains("fade"))
        s.fade = milliseconds(fields.at("fade"), tail);
    if (fields.contains("volume")) {
        // Floating-point from_chars requires macOS 26. Keep the decimal point locale-independent.
        const auto& value = fields.at("volume");
        std::istringstream input{value};
        input.imbue(std::locale::classic());
        // Some streams accept underflow to zero. Only a zero significand may yield zero.
        if (value.find_first_not_of("0123456789+-.eE") != std::string::npos ||
            !(input >> std::noskipws >> s.volume) || !input.eof() || !std::isfinite(s.volume) ||
            (s.volume == 0 && value.find_first_of("123456789") < value.find_first_of("eE")))
            fail(tail, "invalid PSF volume");
    }
    if (fields.contains("_refresh")) {
        auto& hz = fields.at("_refresh");
        if (hz != "50" && hz != "60")
            fail(tail, "invalid PSF refresh rate");
        s.refresh = hz == "50" ? 50 : 60;
    } else {
        std::string_view region(reinterpret_cast<const char*>(decoded.data() + 76), 2048 - 76);
        region = region.substr(0, region.find('\0'));
        if (region.find("Europe") != region.npos)
            s.refresh = 50;
        else if (region.find("North America") != region.npos || region.find("Japan") != region.npos)
            s.refresh = 60;
    }
    return s;
}

// A child overwrites its entire span, including gaps between its own layers.
struct Placement {
    uint32_t start, end;
    const PsfImage* text;
};
struct Plan {
    std::vector<Placement> ops;
    const PsfImage* entry{};
    const PsfImage* active[8]{};
    unsigned count{};

    void visit(const PsfImage& root, const PsfImage& layer, const PsfImage* incoming,
               unsigned depth = 0, bool first = true) {
        if (std::find(active, active + depth, &layer) != active + depth)
            fail(0, "cyclic PSF dependency");
        active[depth] = &layer;
        const auto slot = ops.size();
        Placement body{layer.load, layer.load + uint32_t(layer.image.bytes().size()), &layer};
        ops.push_back({body.start, body.end, nullptr});
        if (first && !layer.base)
            entry = &layer;
        for (size_t i = 0; i <= layer.refs.size(); ++i) {
            if (i == size_t(layer.base))
                ops.push_back(body);
            if (i == layer.refs.size())
                break;
            if (depth == 7 || ++count >= 256)
                fail(0, "PSF depth or application limit", ErrorCode::overflow);
            const auto& ref = layer.refs[i];
            const auto* child = incoming;
            if (!child || child->name != ref) {
                auto found = std::ranges::find(root.layers, ref, &PsfImage::name);
                if (found == root.layers.end())
                    continue;
                child = &*found;
            }
            const auto sub = ops.size();
            visit(root, *child, incoming, depth + 1, first && layer.base && !i);
            ops[slot].start = std::min(ops[slot].start, ops[sub].start);
            ops[slot].end = std::max(ops[slot].end, ops[sub].end);
        }
    }

    void finish(PsfImage& root, std::vector<Diagnostic>& warnings) const {
        auto pc = entry->pc, sp = entry->sp, hz = root.refresh ? root.refresh : entry->refresh;
        auto offset = physical(pc, 16);
        // A later subtree may have cleared an earlier instruction with a gap.
        unsigned placed = 0;
        for (const auto& op : ops)
            for (unsigned i = 0; i < 4; ++i)
                if (op.start <= offset + i && offset + i < op.end)
                    placed = op.text ? placed | (1u << i) : placed & ~(1u << i);
        if ((pc & 3) || placed != 15)
            fail(16, "invalid PS-X EXE entry point");
        if (!sp && root.mode == Mode::compatibility) {
            sp = 0x801fff00;
            warnings.push_back({ErrorCode::invalid_input, "using PSF stack pointer 0x801fff00", {}, {}});
        }
        if (!sp || (physical(sp, 48) & 3))
            fail(48, "invalid PS-X EXE stack pointer");
        if (!hz) {
            if (root.mode == Mode::strict)
                fail(76, "unknown PSF region");
            hz = 60;
            warnings.push_back({ErrorCode::invalid_input, "unknown PSF region, using 60 Hz", {}, {}});
        }
        root.pc = pc;
        root.sp = sp;
        root.refresh = hz;
    }
};
}

Status PsfImage::supply(std::string_view key, std::span<const uint8_t> data,
                        std::vector<Diagnostic>& notices) try {
    auto& registry = image.resources_;
    using Resource = ProgramImage::Resource;
    auto known = std::ranges::find(registry, key, &Resource::name);
    if (known == registry.end() || known->loaded)
        fail(0, "unknown or duplicate PSF resource");
    auto child = parse(data, mode, remaining, key);
    std::vector<Resource> added;
    for (auto& item : child.image.resources_)
        if (std::ranges::find(registry, item.name, &Resource::name) == registry.end())
            added.push_back(std::move(item));
    if (registry.size() + added.size() > 64)
        fail(0, "PSF resource count limit", ErrorCode::overflow);

    // Validate against a tentative graph. A rejected file must be replaceable.
    Plan plan;
    plan.visit(*this, *this, &child);
    auto next = child.remaining;
    auto pending = std::move(child.warnings);
    notices.reserve(notices.size() + pending.size() + 2);
    if (image.missing() == 1 && added.empty()) {
        const auto span = plan.ops.front();
        auto free = next.memory;
        charge(free, ram + 640 * 1024, 0);
        charge(free, span.end - span.start, 0);
        std::vector<uint8_t> merged(span.end - span.start);
        for (const auto& op : plan.ops) {
            auto dest = merged.begin() + (op.start - span.start);
            if (op.text)
                std::ranges::copy(op.text->image.bytes(), dest);
            else
                std::fill_n(dest, op.end - op.start, uint8_t{});
        }
        plan.finish(*this, pending);
        image.data_.swap(merged);
        load = span.start;
        layers.clear();
        refs.clear();
    } else {
        layers.push_back(std::move(child));
    }
    known->loaded = true;
    for (auto& item : added)
        registry.push_back(std::move(item));
    for (auto& d : pending)
        notices.push_back(std::move(d));
    remaining = next;
    return {};
} catch (const Diagnostic& d) {
    return d;
}

Result<PsfImage> probe_psf(std::span<const uint8_t> data, Mode mode, const Limits& limits) try {
    auto root = parse(data, mode, limits, {});
    if (root.refs.empty()) {
        Plan plan;
        plan.visit(root, root, nullptr);
        plan.finish(root, root.warnings);
    }
    return root;
} catch (const Diagnostic& d) {
    return d;
}
}
