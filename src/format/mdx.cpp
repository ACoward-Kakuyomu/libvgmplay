// SPDX-License-Identifier: MIT
#include "mdx.hpp"
#include "decoder.hpp"
#include <vgm/player.h>
#include <algorithm>

namespace vgm {
namespace {
uint16_t be16(ByteReader r, size_t p) {
    auto b = r.bytes(p,2);
    return uint16_t((b[0] << 8) | b[1]);
}

size_t arguments(ByteReader r, size_t p, uint8_t op) {
    if (op < 0x80) return 0;
    if (op < 0xe0) return 1;
    switch (op) {
    case 0xff: case 0xfd: case 0xfc: case 0xfb: case 0xf8:
    case 0xf0: case 0xef: case 0xed: case 0xe9: return 1;
    case 0xfe: case 0xf6: case 0xf5: case 0xf4: case 0xf3: case 0xf2: return 2;
    case 0xfa: case 0xf9: case 0xf7: case 0xee: case 0xe8: return 0;
    case 0xf1: return r.u8(p) ? 2 : 1;
    case 0xea: case 0xeb: case 0xec:
        if (r.u8(p) < 0x80) return 5; // EA packs sync and waveform in one byte.
        if (r.u8(p) <= 0x81) return 1;
        break;
    case 0xe7:
        if (r.u8(p) == 1) return 2;
        break;
    }
    fail(p-1,"unsupported MDX command",ErrorCode::unsupported);
}

Status scan(MdxImage& m, size_t i, size_t end, size_t& commands, size_t free) {
    const size_t begin = m.start[i];
    ByteReader r{m.image.bytes().first(end)};
    struct Repeat { size_t body, exit; };
    std::vector<Repeat> stack;
    // The only arbitrary backward jump is the terminal F1, with a signed 16-bit displacement.
    std::bitset<32768> boundaries;
    charge(free,sizeof(boundaries),begin);
    const std::string label = std::string("MDX part ") + "ABCDEFGHPQRSTUVW"[i] + " ";
    size_t p = begin;
    while (p < end) {
        const auto at = p;
        const auto op = r.u8(p++);
        try {
            charge(commands,1,at);
            auto args = r.bytes(p,arguments(r,p,op));
            p += args.size();
            if (!m.unsupported && op == 0xe8 && !(m.pcm8 && at == begin))
                m.unsupported = Diagnostic{ErrorCode::unsupported,label+"unsupported PCM8 switch",FilePosition{at,0,0},{},op};
            if (!m.unsupported && !m.pcm8 && i >= 9 && at == begin && !(op == 0xf1 && !args[0]))
                m.unsupported = Diagnostic{ErrorCode::unsupported,label+"requires PCM8",FilePosition{at,0,0},{},op};
            if (op >= 0x80 && op < 0xe0 && i >= 8)
                m.used.set(op-0x80);
            if (op == 0xfd) {
                if (i < 8 && !m.voice[args[0]])
                    fail(at,"undefined FM instrument");
                if (i >= 8 && m.pcm8) {
                    m.bank_selected = true;
                    if (args[0]) m.multi_bank = true;
                }
            }
            if (op == 0xf6) {
                charge(free,sizeof(Repeat),at);
                stack.push_back({p,0});
            } else if (op == 0xf4) {
                // The displacement addresses the first operand of the matching F5.
                auto delta = int16_t(be16(r,at+1));
                if (stack.empty() || delta <= 0 || size_t(delta) > end-p ||
                    (stack.back().exit && stack.back().exit != p+size_t(delta)))
                    fail(at,"invalid repeat escape");
                stack.back().exit = p+size_t(delta);
            } else if (op == 0xf5) {
                if (stack.empty() || int64_t(p)+int16_t(be16(r,at+1)) != int64_t(stack.back().body) ||
                    (stack.back().exit && stack.back().exit != at+1))
                    fail(at,"invalid repeat end");
                stack.pop_back();
                free += sizeof(Repeat);
            } else if (op == 0xf1) {
                if (!stack.empty()) fail(at,"unclosed repeat");
                if (!m.pcm8 && i >= 9 && p != end && !m.unsupported)
                    fail(p,"unexpected data after PCM8 stop",ErrorCode::unsupported);
                if (args[0]) {
                    int delta = int16_t(be16(r,at+1));
                    if (delta >= -3 || size_t(-delta) > p-begin ||
                        !boundaries[(p-size_t(-delta)) % boundaries.size()])
                        fail(at,"invalid loop target");
                    m.loop[i] = p-size_t(-delta);
                }
                return {};
            }
            boundaries[at % boundaries.size()] = true;
            for (size_t j = at+1; j < p; ++j)
                boundaries[j % boundaries.size()] = false;
        } catch (Diagnostic& d) {
            d.message = label + d.message;
            d.opcode = op;
            return d;
        }
    }
    return Diagnostic{ErrorCode::invalid_input,label+"missing end",FilePosition{end,0,0},{}};
}
}

Result<MdxImage> probe_mdx(std::span<const uint8_t> data, Mode mode, const Limits& limits) try {
    if (data.size() > std::min({limits.input,limits.decoded,limits.memory}))
        fail(0,"MDX input limit",ErrorCode::overflow);
    if (data.empty()) fail(0,"empty MDX");
    std::string_view raw(reinterpret_cast<const char*>(data.data()),data.size());
    auto title_end = raw.find("\r\n\x1a");
    if (title_end == raw.npos || raw.find('\0') < title_end)
        fail(0,"missing MDX title delimiter");
    auto nul = raw.find('\0',title_end+3);
    if (nul == raw.npos) fail(title_end+3,"unterminated PDX name");
    auto free = limits.memory-data.size();
    charge(free,sizeof(MdxImage),0);
    if (nul > limits.gd3 || nul > free/6) fail(0,"MDX text limit",ErrorCode::overflow);
    const size_t base = nul+1;
    ByteReader r{data.subspan(base)};
    // The minimum offset for the short layout must be exactly 20.
    size_t first = 65536;
    std::array<size_t,17> offsets{};
    size_t parts = 9;
    for (size_t k = 0; k <= parts; ++k) {
        if (r.data.size() < 2*(k+1)) fail(base+2*k,"truncated MDX table");
        auto rel = be16(r,2*k);
        if (rel > r.data.size() || (k && rel == r.data.size()))
            fail(base+2*k,"invalid MDX offset");
        first = std::min(first,size_t(rel));
        offsets[k] = base+rel;
        if (k == 9 && first > 20) parts = 16;
    }
    if (first != 2*(parts+1)) fail(base,"invalid MDX table size");
    std::string title, name;
    bool valid = decode_text(raw.substr(0,title_end),false,title);
    if (!valid && mode == Mode::strict) fail(0,"invalid MDX title");
    if (!decode_text(raw.substr(title_end+3,nul-title_end-3),false,name))
        fail(title_end+3,"invalid PDX name");
    ProgramSpec spec{VGM_PLAYER_FORMAT_MDX,0,0,0,0,1,0,{},sizeof(MdxImage)+title.size()};
    if (!name.empty()) spec.resources.push_back(name);
    auto result = ProgramImage::probe(data,spec,limits);
    if (auto* d = std::get_if<Diagnostic>(&result)) return *d;
    MdxImage m{std::get<ProgramImage>(std::move(result)),std::move(title),parts};
    m.mode = mode;
    // The declaration may lead the first FM part (A) or the first PCM part (P).
    m.pcm8 = parts == 16 && (data[offsets[1]] == 0xe8 || data[offsets[9]] == 0xe8);
    if (!valid) {
        m.title.clear();
        m.warnings.push_back({ErrorCode::invalid_input,"omitting invalid MDX title",FilePosition{0,0,0},{}});
    }
    auto end = [&](size_t start) {
        size_t next = data.size();
        for (size_t k = 0; k <= parts; ++k)
            if (offsets[k] > start) next = std::min(next,offsets[k]);
        return next;
    };
    size_t stop = end(offsets[0]);
    if (mode == Mode::compatibility && stop == data.size() && stop-offsets[0] > 27 &&
        (stop-offsets[0]) % 27 == 1 && data.back() == 0xff) {
        --stop;
        m.warnings.push_back({ErrorCode::invalid_input,"ignoring trailing MDX instrument marker",
                              FilePosition{stop,0,0},{}});
    }
    if ((stop-offsets[0]) % 27) fail(offsets[0],"incomplete MDX instrument");
    for (size_t p = offsets[0]; p < stop; p += 27) {
        auto& v = m.voice[data[p]];
        if (v) fail(p,"duplicate MDX instrument");
        v = p;
    }
    charge(free,m.title.size()+2*name.size(),0);
    auto commands = limits.commands;
    for (size_t i = 0; i < parts; ++i) {
        const auto p = offsets[i+1];
        if (p == offsets[0]) fail(p,"MDX part overlaps instruments");
        m.start[i] = p;
        if (auto d = scan(m,i,end(p),commands,free)) return std::move(*d);
    }
    if (m.used.any() && name.empty() && !m.unsupported)
        fail(title_end+3,"missing PDX declaration");
    // Validate the declared name even when no PCM part references a sample.
    m.discard_unused_pdx();
    return m;
} catch (const Diagnostic& d) { return d; }

PdxIndex read_pdx(std::span<const uint8_t> data, std::bitset<96> used, bool pcm8, Mode mode) {
    ByteReader r{data};
    PdxIndex checked{};
    const size_t header = checked.size()*8;
    if (mode == Mode::strict) r.bytes(0,header);
    bool long_sample = false;
    size_t first = data.size();
    size_t boundary = header;
    size_t first_empty = header;
    bool playable = false;
    for (size_t i = 0; i*8 < boundary; ++i) {
        size_t p = i*8;
        const auto high = be16(r,p+4);
        if (high && !pcm8) fail(p+4,"unsupported PDX index",ErrorCode::unsupported);
        const auto length = (uint32_t(high)<<16) | be16(r,p+6);
        if (!length) {
            if (used[i]) {
                if (mode == Mode::strict || be16(r,p) || be16(r,p+2))
                    fail(p,"empty referenced PDX sample");
                first_empty = std::min(first_empty,p);
            }
            continue;
        }
        uint32_t offset = (uint32_t(be16(r,p)) << 16) | be16(r,p+2);
        // The earliest sample need not be the first numbered sample.
        if (offset < boundary) {
            if (mode == Mode::strict || offset < p+8 || offset%8)
                fail(p,"PDX sample overlaps index");
            boundary = offset;
        }
        r.bytes(offset,length);
        first = std::min(first,size_t(offset));
        long_sample |= high != 0;
        checked[i] = {offset,length};
        playable |= used[i];
    }
    // Unused waveforms cannot compensate for a score with only missing samples.
    if (!playable && first_empty < header) fail(first_empty,"empty referenced PDX sample");
    if (long_sample && first != header)
        fail(header,"unsupported extended PDX layout",ErrorCode::unsupported);
    if (boundary < header) {
        if ((pcm8 || !playable) && (used >> (boundary/8)).any())
            fail(boundary,"missing shortened PDX entry");
        for (size_t p=0;p<boundary;p+=8)
            if (!checked[p/8].length && (be16(r,p) || be16(r,p+2)))
                fail(p,"invalid empty shortened PDX entry");
        auto ordered=checked;
        std::ranges::sort(ordered,{},&PdxSample::offset);
        size_t end=boundary;
        for (auto s : ordered) {
            if (!s.length) continue;
            if (s.offset!=end) fail(s.offset,"noncontiguous shortened PDX samples");
            end+=s.length;
        }
        const bool padded = mode==Mode::compatibility && end%2 && data.size()-end==1 && data[end]==0;
        if (end!=data.size() && !padded) fail(end,"trailing shortened PDX bytes");
    }
    return checked;
}

// X68000 LZX 0.42. Control bits and payload bytes share one input cursor.
size_t decode_lzx(std::span<const uint8_t> input, size_t at, std::span<uint8_t> output) {
    ByteReader r{input};
    unsigned control=0, mask=0;
    auto bit = [&]() {
        if (!mask) {
            control=r.u8(at++);
            mask=0x80;
        }
        const unsigned value=(control & mask) != 0;
        mask >>= 1;
        return value;
    };
    size_t written=0;
    for (;;) {
        const auto token=at;
        if (bit()) {
            if (written==output.size()) fail(token,"LZX literal exceeds PDX size");
            output[written++]=r.u8(at++);
            continue;
        }
        size_t length, distance;
        if (!bit()) {
            const auto high=bit();
            length=2+2*high+bit();
            distance=256u-r.u8(at++);
        } else {
            const auto word=be16(r,at);
            at+=2;
            distance=8192u-(word>>3);
            length=word&7;
            if (length) length+=2;
            else {
                const auto extra=r.u8(at++);
                if (!extra) {
                    if (written!=output.size()) fail(token,"early LZX end");
                    return at;
                }
                length=1u+extra;
            }
        }
        if (distance>written) fail(token,"invalid LZX distance");
        if (length>output.size()-written) fail(token,"LZX copy exceeds PDX size");
        // A copy may read bytes just emitted by this same token.
        for (size_t i=0;i<length;++i,++written)
            output[written]=output[written-distance];
    }
}

namespace {
PdxSample bank_entry(ByteReader r, size_t at) {
    return {(uint32_t(be16(r,at))<<16) | be16(r,at+2),
            (uint32_t(be16(r,at+4))<<16) | be16(r,at+6)};
}

size_t validate_banks(std::span<const uint8_t> data) {
    ByteReader r{data};
    size_t first = data.size();
    for (size_t at=0; at<first; at+=8) {
        if (at>=256*96*8) fail(at,"too many PDX banks");
        const auto s = bank_entry(r,at);
        if (!s.offset && !s.length) continue;
        if (!s.length || s.length>0xffffff) fail(at+4,"invalid PDX bank sample length");
        if (s.offset<at+8) fail(at,"PDX sample overlaps bank index");
        r.bytes(s.offset,s.length);
        first = std::min(first,size_t(s.offset));
    }
    if (first==data.size() || first%(96*8)) fail(first,"invalid PDX bank index");
    return first/8;
}
}

PdxSample MdxImage::bank_sample(unsigned index) const {
    if (index>=bank_entries) return {};
    return bank_entry(ByteReader{image.resource(0)},index*8);
}

Status MdxImage::add(std::string_view name, std::span<const uint8_t> data,
                     std::vector<Diagnostic>& diagnostics) try {
    if (unsupported) return unsupported;
    auto register_pdx = [&](std::span<const uint8_t> bytes, auto store) -> Status {
        PdxIndex checked{};
        size_t entries=0;
        uint8_t selected=0;
        Status warning;
        constexpr size_t stride=96*8;
        if (multi_bank) {
            entries=validate_banks(bytes);
        } else if (pcm8 && mode==Mode::compatibility && !bank_selected && used.any() &&
                   bytes.size()>2*stride && std::ranges::all_of(bytes.first(stride),[](auto b){return b==0;})) {
            entries=validate_banks(bytes);
            // Require one bank covering every referenced note, not just the first nonempty bank.
            for (size_t base=96; base<entries; base+=96) {
                size_t i=0;
                for (; i<96; ++i)
                    if (used[i] && !bank_entry(ByteReader{bytes},(base+i)*8).length) break;
                if (i!=96) continue;
                if (selected) fail(0,"ambiguous initial PCM8 bank");
                selected=uint8_t(base/96);
            }
            if (!selected) fail(0,"no matching initial PCM8 bank");
            warning=Diagnostic{ErrorCode::invalid_input,"using initial PCM8 bank "+std::to_string(selected),
                               FilePosition{0,0,0},{}};
        } else {
            checked=read_pdx(bytes,used,pcm8,mode);
            auto first=std::ranges::find_if(checked,[](auto s){ return s.length && s.offset<stride; });
            if (first!=checked.end())
                warning=Diagnostic{ErrorCode::invalid_input,"using shortened PDX index",
                                   FilePosition{size_t(first-checked.begin())*8,0,0},{}};
        }
        if (warning) diagnostics.reserve(diagnostics.size()+1);
        if (auto d=store()) return d;
        sample=checked;
        bank_entries=entries;
        multi_bank=entries!=0;
        initial_bank=selected;
        if (warning) diagnostics.push_back(std::move(*warning));
        return {};
    };
    constexpr uint8_t signature[]{0x60,0x26,0x60,0x4a,'L','Z','X',' '};
    if (data.size()<sizeof(signature) || !std::ranges::equal(data.first(sizeof(signature)),signature)) {
        return register_pdx(data,[&]{ return image.add(name,data); });
    }
    constexpr size_t header=164, min_trailer=187;
    ByteReader r{data};
    constexpr uint8_t version[]{'0','.','4','2'};
    if (!std::ranges::equal(r.bytes(8,4),version))
        fail(8,"unsupported X68000 LZX version",ErrorCode::unsupported);
    r.bytes(0,header+min_trailer);
    const size_t size=(size_t(be16(r,18))<<16) | be16(r,20);
    auto slot=image.pending(name,std::max(data.size(),size));
    if (auto* d=std::get_if<Diagnostic>(&slot)) return *d;
    const size_t end=data.size()-min_trailer;
    if (size<(mode==Mode::strict ? sample.size()*8 : 9u) || (size-1)/256+1>end-header)
        fail(18,"invalid LZX PDX size");
    std::vector<uint8_t> expanded(size);
    const auto consumed=decode_lzx(data.first(end),header,expanded);
    // Observed 0.42 files have one extra padding byte after an even end.
    if (data.size()-consumed != min_trailer + (consumed%2 == 0))
        fail(consumed,"invalid LZX trailer length");
    try {
        return register_pdx(expanded,[&]() -> Status {
            auto& entry=*std::get<ProgramImage::Resource*>(slot);
            entry.data=std::move(expanded);
            image.finish(entry);
            return {};
        });
    } catch (const Diagnostic& d) {
        auto error=d;
        error.message="expanded PDX: "+error.message;
        return error;
    }
} catch (const Diagnostic& d) { return d; }
}
