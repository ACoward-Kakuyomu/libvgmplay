// SPDX-License-Identifier: MIT
#include "fmp.hpp"
#include "decoder.hpp"
#include "mdx.hpp"
#include "pmd.hpp"
#include <algorithm>

namespace vgm {
namespace {
// Operand widths for the three melodic streams. The version nibble affects
// playback, not the size of the observed commands.
size_t operands(FmpKind kind, std::span<const uint8_t> cmd) {
    const auto op = cmd.front();
    if (kind == FmpKind::rhythm) {
        if (op < 0x80) return op < 0x40 ? 1 : 0;
        if (op >= 0xc0) return 0;
        if (op == 0x90) return 1;
        if (op == 0x91) return 4;
        if (op == 0x92) return 2;
        if (op == 0x94 || op == 0x95) return 0;
        if ((op & 7) >= 6) fail(0,"invalid FMP rhythm channel");
        return op < 0x88 ? 1 : 0;
    }
    if (op < 0x62) return 1;
    if (op >= 0x80) {
        if (op <= 0xe1) return 0;
        if (kind == FmpKind::fm && op <= 0xe3) return 2;
        fail(0,"unsupported FMP command",ErrorCode::unsupported);
    }
    ByteReader r{cmd};
    switch (op) {
    case 0x63: return kind == FmpKind::ssg ? (r.u8(1) & 0x80 ? 2 : 4) : 1;
    case 0x64: return 4;
    case 0x65: case 0x6e: case 0x7f: return 2;
    case 0x66: case 0x6a: case 0x6b: case 0x70: case 0x7a: return 0;
    case 0x68: return kind == FmpKind::adpcm ? 1 : 4;
    case 0x75: return (r.u8(1) & 0xe0) == 0x60 ? 5 : 1;
    case 0x76: case 0x77: case 0x78: return 5;
    case 0x79: return kind == FmpKind::ssg ? 6 : 4;
    case 0x7c:
        if (kind != FmpKind::fm) return 1;
        if (r.u8(1) & 1) return r.u8(3) & 0x80 ? 3 : 4;
        if (r.u8(1) & 2) return 6;
        return r.u8(1) & 4 ? 2 : 1;
    case 0x7e: return r.u8(1) ? 1 : 2;
    default: return 1;
    }
}

Status scan(ByteReader r, FmpLayout& f, size_t slot, size_t limit, size_t first, size_t tail) {
    auto& part = f.parts[slot];
    const bool rhythm = part.kind == FmpKind::rhythm;
    const auto repeat = rhythm ? 0x91 : 0x64;
    const auto escape = rhythm ? 0x92 : 0x65;
    std::vector<bool> starts(limit-part.start);
    auto boundary = [&](size_t at) {
        return at >= part.start && at < limit && starts[at-part.start];
    };
    size_t pos = part.start;
    try {
        while (pos < limit) {
            starts[pos-part.start] = true;
            const auto op = r.data[pos];
            if (op == (rhythm ? 0x93 : 0x74)) {
                part.end = uint16_t(pos+1);
                break;
            }
            const size_t width = 1+operands(part.kind,r.data.subspan(pos,limit-pos));
            if (width > limit-pos) fail(pos,"truncated FMP command");
            if (op == repeat) {
                size_t back = r.u16(pos+2);
                if (back > pos+4 || !boundary(pos+4-back)) fail(pos,"invalid FMP repeat");
            }
            if (op == 0x71 && part.kind == FmpKind::fm) {
                const size_t end = f.adpcm == 0xffff ? first : f.adpcm;
                if (f.fm + 25u*(1u+r.data[pos+1]) > end) fail(pos,"invalid FMP FM tone");
            }
            if (op == 0x71 && part.kind == FmpKind::adpcm && r.data[pos+1] < 128 &&
                f.adpcm + 6u*(1u+r.data[pos+1]) > first)
                fail(pos,"invalid FMP ADPCM tone");
            if (op == 0x71 && part.kind == FmpKind::adpcm)
                f.sample_refs[r.data[pos+1]] = uint16_t(pos);
            if (op == 0x7c && part.kind == FmpKind::ssg && f.ssg + 6u*(1u+r.data[pos+1]) > tail)
                fail(pos,"invalid FMP SSG tone");
            pos += width;
        }
        if (!part.end) fail(pos,"missing FMP terminator");
        // The final iteration skips over the five-byte repeat command.
        for (pos = part.start; pos < part.end; ++pos) {
            if (!boundary(pos) || r.data[pos] != escape) continue;
            const auto dest = pos+3+r.u16(pos+1);
            if (dest < pos+8 || !boundary(dest) || !boundary(dest-5) || r.data[dest-5] != repeat)
                fail(pos,"invalid FMP repeat exit");
        }
        if (part.loop != 0xffff && !boundary(part.loop)) {
            pos = part.end-1;
            fail(pos,"invalid FMP loop");
        }
    } catch (Diagnostic& d) {
        d.source = FilePosition{pos,0,0};
        if (pos < limit) d.opcode = r.data[pos];
        d.message += " (part " + std::to_string(slot+1) + ")";
        return d;
    }
    return {};
}

void comments(FmpLayout& f, std::string_view text, size_t base) {
    text = text.substr(0,text.find('\0'));
    for (auto& line : f.comments) {
        std::string plain;
        size_t i = 0;
        while (i < text.size()) {
            const char c = text[i++];
            if (c == '\n') break;
            if (c == '\r') continue;
            if (c != '\x1b') {
                plain.push_back(c);
                continue;
            }
            if (i == text.size()) fail(base+i,"truncated FMP escape");
            const char type = text[i++];
            if (type == '[') {
                i = text.find_first_not_of("0123456789;",i);
                if (i == text.npos) fail(base+text.size(),"truncated FMP CSI");
                ++i;
            } else if (type == '!') {
                if (i == text.size()) fail(base+i,"truncated FMP sync");
                ++i;
            }
        }
        if (!decode_text(plain,false,line)) fail(base,"invalid FMP comment");
        if (plain.find("using PDZF") != plain.npos) f.pdzf = true;
        text.remove_prefix(i);
        base += i;
    }
    if (!text.empty()) {
        f.z8x_hint = uint16_t(base);
        if (text.find("using PDZF") != text.npos) f.pdzf = true;
    }
}
} // namespace

Result<FmpLayout> inspect_fmp(std::span<const uint8_t> data) try {
    ByteReader r{data};
    if (data.size() > 65535) fail(0,"FMP size limit",ErrorCode::overflow);
    const size_t p = r.u16(0);
    std::string_view raw(reinterpret_cast<const char*>(data.data()),data.size());
    for (std::string_view magic : {"Vgm ","\x1f\x8b","S98","KSCC","KSSX","HESM",
                                   "NESM","NSFE","SNES-SPC700","PSF"})
        if (raw.starts_with(magic)) fail(0,"other format signature");
    r.bytes(p,4);
    const auto magic = raw.substr(p,3);
    if (magic == "ELF") fail(p,"unsupported PLAY6",ErrorCode::unsupported);
    if (magic != "FMC") fail(p,"missing FMC signature");
    FmpLayout f;
    f.version = r.u8(p+3);
    if (f.version > 0x69) fail(p+3,"unsupported FMC version",ErrorCode::unsupported);
    const bool small = f.version <= 0x29;
    const bool split = f.version >= 0x4a;
    const size_t count = small ? 6 : split ? 14 : 11;
    const size_t loops = small ? 14 : split ? 48 : 24;
    const size_t bar = small ? 26 : split ? 94 : 46;
    f.fm = small ? 28 : split ? 102 : 50;
    if (p < f.fm) fail(p,"overlapping FMP header");
    f.bar = data[bar];
    f.flags = data[bar+1];
    const size_t suffix = small ? 2 : f.flags & 2 ? 18 : 10;
    if (p < f.fm+suffix) fail(p,"overlapping FMP metadata");
    const size_t tail = p-suffix;
    auto name = [&](size_t at, std::string& value) {
        auto bytes = raw.substr(at,8);
        if (!decode_text(bytes.substr(0,bytes.find('\0')),false,value))
            fail(at,"invalid FMP bank name");
    };
    if (!small) {
        f.adpcm = r.u16(bar+2);
        name(p-10,f.pvi);
        if (f.flags & 2) name(p-18,f.ppz);
    }
    f.ssg = r.u16(p-2);
    if (f.ssg != 0xffff && (f.ssg < f.fm || f.ssg > tail)) fail(p-2,"invalid FMP SSG table");
    const size_t end = std::min<size_t>(f.ssg,tail);
    size_t first = end;
    for (size_t i=0; i<count; ++i) {
        auto& part = f.parts[i];
        part.kind = i == 9 ? FmpKind::rhythm : i == 10 ? FmpKind::adpcm :
                    i >= (small ? 3u : 6u) && i < 9 ? FmpKind::ssg : FmpKind::fm;
        part.start = r.u16(2+2*i);
        part.loop = r.u16(loops+2*i);
        if (part.start == 0xffff && part.loop == 0xffff) continue;
        if (part.start < f.fm || part.start >= end) fail(2+2*i,"invalid FMP start");
        first = std::min<size_t>(first,part.start);
    }
    if (first == end) fail(2,"no FMP parts");
    if (f.adpcm != 0xffff && (f.adpcm < f.fm || f.adpcm > first))
        fail(bar+2,"invalid FMP ADPCM table");
    for (size_t i=0; i<count; ++i) {
        const auto start = f.parts[i].start;
        if (start == 0xffff) continue;
        size_t limit = end;
        for (const auto& other : f.parts)
            if (other.start > start) limit = std::min<size_t>(limit,other.start);
        if (auto d = scan(r,f,i,limit,first,tail)) return std::move(*d);
    }
    comments(f,raw.substr(p+4),p+4);
    if (std::holds_alternative<PmdLayout>(inspect_pmd(data)) ||
        std::holds_alternative<MdxImage>(probe_mdx(data,Mode::compatibility)))
        fail(0,"ambiguous FMP input");
    return f;
} catch (const Diagnostic& d) { return d; }
static bool missing_tail(const FmpLayout& f, ByteReader song, ByteReader bank, size_t index) {
    if (bank.u32(16+4*index)!=0) return false;
    // The local table through index was bounded by the 71h command scan.
    size_t next=0;
    for (size_t j=0; j<index; ++j) {
        const size_t at=f.adpcm+6*j;
        const auto end=song.u16(at+2);
        if (song.u16(at)!=next || end<next || !end ||
            song.u32(at)!=bank.u32(16+4*j)) return false;
        next=size_t(end)+1;
    }
    return next==f.samples[index].start;
}

Result<std::span<const uint8_t>> bind_pvi(FmpLayout& f, std::span<const uint8_t> song,
                                          std::span<const uint8_t> bank, Status* correction) try {
    ByteReader local{song}, external{bank};
    const bool pvi1 = bank.size()>=4 && std::equal(bank.begin(),bank.begin()+4,"PVI1");
    const size_t header = pvi1 ? 0x214 : 0x210;
    if (pvi1) {
        if (!correction)
            fail(0,"FMP PVI1 requires compatibility mode",ErrorCode::unsupported);
        if (bank.size()<=header || bank.size()>header+fmp_opna_ram_size ||
            (bank.size()-header)%32 || external.u32(0x210)!=bank.size()-header)
            fail(0,"invalid PVI1 waveform size");
    } else if (!bank.empty() && (bank.size() < header || (!correction && bank.size()>header+fmp_opna_ram_size) ||
                                 !std::equal(bank.begin(),bank.begin()+4,"PVI2")))
        fail(0,"invalid PVI2 header or size");
    const auto wave = bank.empty() ? bank : bank.subspan(header);
    const bool oversized=wave.size()>fmp_opna_ram_size;
    size_t missing=f.sample_refs.size();
    bool playable=false;
    for (size_t i=0; i<f.sample_refs.size(); ++i) {
        const auto pos = f.sample_refs[i];
        if (!pos) continue;
        if (bank.empty()) fail(pos,"missing FMP PVI2 bank");
        auto& s = f.samples[i];
        if (i<128) {
            const size_t at = f.adpcm+6*i;
            s = {local.u16(at),local.u16(at+2),local.u16(at+4)};
            if (!pvi1 && correction && !wave.empty() && size_t(s.start)*32==wave.size() &&
                s.start<=s.end && s.end<8192 && missing_tail(f,local,external,i)) {
                missing=i;
                continue;
            }
            if (!pvi1 && !oversized && correction && s.end > 1 && size_t(s.end)*32 == wave.size() &&
                external.u16(16+4*i) == s.start && external.u16(18+4*i) == s.end-1) {
                --s.end;
                if (!*correction)
                    *correction = Diagnostic{ErrorCode::invalid_input,
                        "compatibility: limiting FMP sample end to matching PVI2 waveform",
                        FilePosition{pos,0,0},{}};
            }
        } else {
            const size_t at = 16+4*(i-128);
            s = {external.u16(at),external.u16(at+2),external.u16(8)};
            if (!s.start && !s.end)
                fail(pos,pvi1 ? "unset PVI1 entry" : "unset PVI2 entry",ErrorCode::unsupported);
        }
        if (oversized && (size_t(s.end)+1)*32>fmp_opna_ram_size)
            fail(pos,"FMP sample exceeds YM2608 RAM");
        if (s.start>s.end || (size_t(s.end)+1)*32>wave.size())
            fail(pos,pvi1 ? "FMP sample outside PVI1 waveform" : "FMP sample outside PVI2 waveform");
        playable=true;
    }
    if (missing<f.sample_refs.size()) {
        const auto pos=f.sample_refs[missing];
        if (!playable) fail(pos,"FMP sample outside PVI2 waveform");
        f.samples[missing].suppressed=true;
        *correction=Diagnostic{ErrorCode::invalid_input,
            "compatibility: suppressing missing FMP PVI2 sample "+std::to_string(missing),
            FilePosition{pos,0,0},{}};
    }
    if (oversized)
        *correction=Diagnostic{ErrorCode::invalid_input,
            "compatibility: ignoring unused PVI2 data beyond 256 KiB for YM2608",
            FilePosition{header+fmp_opna_ram_size,0,0},{}};
    if (pvi1)
        *correction = Diagnostic{ErrorCode::invalid_input,
            "compatibility: using length-prefixed PVI1 waveform for FMP OPNA",FilePosition{0x210,0,0},{}};
    return wave;
} catch (const Diagnostic& d) { return d; }

Result<PpzBank> inspect_ppz_pvi(std::span<const uint8_t> bank) try {
    constexpr size_t header = 0x210;
    if (bank.size()<header || !std::equal(bank.begin(),bank.begin()+4,"PVI2"))
        fail(0,"invalid PPZ8 PVI2 header");
    ByteReader r{bank};
    PpzBank result;
    for (size_t i=0; i<128; ++i) {
        const size_t at=16+4*i;
        const uint32_t start=r.u16(at), end=r.u16(at+2);
        // Only the first entry can represent a single block at 0/0.
        if (i && !start && !end) break;
        if (start>end || (end+1)*32>bank.size()-header)
            fail(at,"invalid PPZ8 PVI2 waveform range");
        if (start*64!=result.boundary[i]) {
            if (!i) fail(at,"invalid PPZ8 PVI2 first block");
            break;
        }
        result.boundary[i+1]=(end+1)*64;
    }
    return result;
} catch (const Diagnostic& d) { return d; }

Status FmpImage::add(std::string_view name, std::span<const uint8_t> bank,
                     std::vector<Diagnostic>& warnings) {
    const bool opna=opna_index && image.name(*opna_index)==name;
    const bool ppz=ppz_index && image.name(*ppz_index)==name;
    if ((!opna && !ppz) || image.supplied(opna ? *opna_index : *ppz_index))
        return Diagnostic{ErrorCode::invalid_input,"unknown or duplicate FMP resource",{},{}};
    PpzBank parsed;
    if (ppz) {
        auto index=inspect_ppz_pvi(bank);
        if (auto* d=std::get_if<Diagnostic>(&index)) return std::move(*d);
        parsed=std::get<PpzBank>(index);
    }
    Status correction;
    if (opna) {
        auto wave=bind_pvi(layout,image.bytes(),bank,mode==Mode::compatibility ? &correction : nullptr);
        if (auto* d=std::get_if<Diagnostic>(&wave)) return std::move(*d);
        bank=std::get<std::span<const uint8_t>>(wave);
    } else bank=bank.subspan(0x210);
    if (auto d=image.add(name,bank)) return d;
    if (ppz) ppz_bank=parsed;
    if (correction) warnings.push_back(std::move(*correction));
    return {};
}
} // namespace vgm
