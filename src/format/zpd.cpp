// SPDX-License-Identifier: MIT
#include "zpd.hpp"
#include "mdx.hpp"
#include "../io/reader.hpp"
#include <algorithm>

namespace vgm {
Result<ZmdBank> read_zpd(std::span<const uint8_t> data, int type) try {
    ByteReader r{data};
    ZmdBank bank;
    if (type==2) {
        auto index=read_pdx(data,{},false);
        for (unsigned i=0;i<index.size();++i)
            if (auto s=index[i]; s.length) bank.emplace(i+15,ZmdSample{s.offset,s.length});
        return bank;
    }
    size_t p=0;
    if (type==-1) {
        constexpr uint8_t old[]{16,'Z','m','A','d','p','C','m'};
        constexpr uint8_t modern[]{26,'Z','m','a','D','P','c','M'};
        if (std::ranges::equal(r.bytes(0,8),old)) type=0;
        else if (std::ranges::equal(r.bytes(0,8),modern)) type=1;
        else fail(0,"invalid ZPD signature");
        p=8;
    }
    auto word=[&](size_t at) {
        auto b=r.bytes(at,2);
        return (unsigned(b[0])<<8)|b[1];
    };
    auto wide=[&](size_t at) { return (uint32_t(word(at))<<16)|word(at+2); };
    if (type!=0 && type!=1) fail(0,"unsupported ZMD bank",ErrorCode::unsupported);
    unsigned count=0;
    if (type==1) {
        count=wide(p+4);
        p+=8;
        if (count>65536 || count>(data.size()-p)/36) fail(p,"invalid ZPD count");
    }
    size_t first=data.size();
    while (!type || count) {
        unsigned id=word(p);
        if (!type && id==65535) { p+=2; break; }
        if (!type && id>511) fail(p,"invalid ZPD number");
        auto field=p+(type ? 6 : 2);
        auto delta=wide(field);
        auto length=wide(field+4);
        if (!length || delta>data.size()-field-4) fail(field,"invalid ZPD sample");
        auto offset=field+4+delta;
        r.bytes(offset,length);
        first=std::min(first,offset);
        if (!bank.emplace(id,ZmdSample{offset,length}).second) fail(p,"duplicate ZPD number");
        if (type) {
            if (r.u8(p+2)!=255 || r.u8(p+3)>127 || r.u8(p+4) ||
                wide(p+14) || wide(p+18)!=length-1 || wide(p+22)!=1)
                fail(p,"unsupported ZPD encoding or loop",ErrorCode::unsupported);
            p+=34;
            for (unsigned n=0;n<32;++n) if (!r.u8(p++)) break;
            p+=p%2;
            --count;
        } else p+=10;
    }
    if (p>first) fail(first,"ZPD sample overlaps index");
    return bank;
} catch (const Diagnostic& d) { return d; }
}
