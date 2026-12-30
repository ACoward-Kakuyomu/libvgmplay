// SPDX-License-Identifier: MIT
#include "playlist.hpp"
#include "decoder.hpp"
#include <charconv>
#include <memory>

vgm_playlist_entry vgm_playlist::Entry::view() const {
    auto bytes = [](const std::string& s) -> vgm_player_bytes {
        return {reinterpret_cast<const uint8_t*>(s.data()),s.size()};
    };
    vgm_playlist_entry out{sizeof(out),!number.empty(),bytes(file),bytes(format),bytes(number),song};
    out.song.title = bytes(title);
    return out;
}

namespace vgm {
namespace {
using View = std::string_view;
struct Error {
    const char* reason;
    vgm_status status = VGM_INVALID_ARGUMENT;
};
View trim(View s) {
    auto first = s.find_first_not_of(" \t");
    if (first == View::npos)
        return {};
    return s.substr(first,s.find_last_not_of(" \t")-first+1);
}
uint64_t number(View s, int base = 10) {
    if (s.empty())
        throw Error{"empty number"};
    uint64_t n{};
    auto result = std::from_chars(s.data(),s.data()+s.size(),n,base);
    if (result.ec == std::errc::result_out_of_range && result.ptr == s.data()+s.size())
        throw Error{"number overflow",VGM_OVERFLOW};
    if (result.ec != std::errc{} || result.ptr != s.data()+s.size())
        throw Error{"invalid number"};
    return n;
}
uint64_t milliseconds(View text) {
    auto dot = text.find('.');
    uint64_t fraction = 0;
    if (dot != View::npos) {
        auto decimal = text.substr(dot+1);
        if (decimal.size() > 3)
            throw Error{"invalid time fraction"};
        fraction = number(decimal) * (decimal.size()==1 ? 100 : decimal.size()==2 ? 10 : 1);
        text = text.substr(0,dot);
    }
    uint64_t seconds = 0;
    for (int i=0;; ++i) {
        auto sep = text.find(':');
        auto n = number(text.substr(0,sep));
        if (i > 2 || (i && n >= 60))
            throw Error{"invalid time"};
        if (seconds > (UINT64_MAX-n)/60)
            throw Error{"time overflow",VGM_OVERFLOW};
        seconds = seconds*60+n;
        if (sep == View::npos)
            break;
        text.remove_prefix(sep+1);
    }
    if (seconds > (UINT64_MAX-fraction)/1000)
        throw Error{"time overflow",VGM_OVERFLOW};
    return seconds*1000+fraction;
}
void parse_line(View line, vgm_playlist::Entry& row) {
    View fields[7]{};
    for (unsigned i=0;; ++i) {
        if (i == 7)
            throw Error{"too many fields"};
        size_t j=0;
        for (; j<line.size() && line[j]!=','; ++j) {
            if (i==2 && line[j]=='\\') {
                if (++j==line.size() || (line[j]!=',' && line[j]!='\\'))
                    throw Error{"invalid title escape"};
            }
            if (i==2)
                row.title += line[j];
        }
        if (i!=2)
            fields[i]=trim(line.substr(0,j));
        if (j==line.size())
            break;
        line.remove_prefix(j+1);
    }
    auto sep = fields[0].rfind("::");
    row.file = trim(fields[0].substr(0,sep));
    if (row.file.empty())
        throw Error{"missing file"};
    if (sep != View::npos)
        row.format = trim(fields[0].substr(sep+2));
    else if (auto dot = row.file.rfind('.'); dot != std::string::npos)
        row.format = row.file.substr(dot+1);
    for (auto& c : row.format)
        if (c>='a' && c<='z')
            c = char(c-'a'+'A');
    if (row.format!="KSS" && row.format!="HES" && row.format!="NSF" && row.format!="SPC" && row.format!="PSF")
        throw Error{"unsupported playlist format",VGM_UNSUPPORTED};
    row.number = fields[1];
    if (row.file.size()>4096 || row.title.size()>4096 || row.number.size()>4096)
        throw Error{"playlist field limit",VGM_OVERFLOW};
    auto& s = row.song;
    s.struct_size = sizeof(s);
    if (!row.number.empty()) {
        bool hex = row.number.front()=='$';
        auto id = hex ? number(fields[1].substr(1),16) : number(fields[1]);
        if (!hex && row.format!="KSS") {
            if (!id)
                throw Error{"expected one-based song number"};
            --id;
        }
        if (id>255)
            throw Error{"song number out of range"};
        s.song_id=uint32_t(id);
    }
    if (!row.title.empty()) {
        s.valid_fields |= VGM_SONG_TITLE;
        s.title_source = VGM_TIME_PLAYLIST;
    }
    if (!fields[3].empty()) {
        s.duration_ms = milliseconds(fields[3]);
        s.valid_fields |= VGM_SONG_DURATION;
        s.duration_source = VGM_TIME_PLAYLIST;
    }
    if (auto loop=fields[4]; !loop.empty()) {
        if (loop.ends_with('-')) {
            loop.remove_suffix(1);
            s.intro_ms = loop.empty() ? 0 : milliseconds(loop);
            if (!(s.valid_fields & VGM_SONG_DURATION) || s.intro_ms>s.duration_ms)
                throw Error{"loop requires a sufficient duration"};
            s.loop_ms = s.duration_ms-s.intro_ms;
            s.valid_fields |= VGM_SONG_INTRO;
            s.intro_source = VGM_TIME_PLAYLIST;
        } else {
            s.loop_ms = milliseconds(loop);
        }
        s.valid_fields |= VGM_SONG_LOOP;
        s.loop_source = VGM_TIME_PLAYLIST;
    }
    if (!fields[5].empty()) {
        s.fade_ms = milliseconds(fields[5]);
        s.valid_fields |= VGM_SONG_FADE;
        s.fade_source = VGM_TIME_PLAYLIST;
    }
    if (!fields[6].empty()) {
        auto n = number(fields[6]);
        if (n>UINT32_MAX)
            throw Error{"repeat count overflow",VGM_OVERFLOW};
        s.repeat_count=uint32_t(n);
        s.valid_fields |= VGM_SONG_REPEAT;
        s.repeat_source = VGM_TIME_PLAYLIST;
    }
}
} // namespace

vgm_status VGM_CALL parse_playlist(vgm_player_bytes data, uint32_t encoding, vgm_playlist** out,
                                   vgm_playlist_diagnostic* d) {
    if (!out)
        return VGM_INVALID_ARGUMENT;
    *out=nullptr;
    if (d && d->struct_size<sizeof(*d))
        return VGM_INVALID_ARGUMENT;
    uint32_t line=0;
    size_t pos=0;
    auto error = [&](Error e) {
        if (d)
            *d={sizeof(*d),line,pos,e.reason};
        return e.status;
    };
    try {
        if (!data.data || !data.size || (encoding!=VGM_M3U && encoding!=VGM_M3U8))
            throw Error{"invalid playlist input"};
        if (data.size>4u*1024*1024)
            throw Error{"playlist input limit",VGM_OVERFLOW};
        View input(reinterpret_cast<const char*>(data.data),size_t(data.size));
        bool bom=input.starts_with("\xef\xbb\xbf");
        auto list=std::make_unique<vgm_playlist>();
        size_t budget=16u*1024*1024;
        while (pos<input.size()) {
            auto end=input.find('\n',pos);
            auto bytes=input.substr(pos,end==View::npos ? end : end-pos);
            if (++line>65536 || bytes.size()>65536)
                throw Error{"playlist line limit",VGM_OVERFLOW};
            if (bom && !pos)
                bytes.remove_prefix(3);
            if (bytes.ends_with('\r') && end!=View::npos)
                bytes.remove_suffix(1);
            std::string decoded;
            if (bytes.find_first_of("\r\0",0,2)!=View::npos ||
                !decode_text(bytes,bom || encoding==VGM_M3U8,decoded))
                throw Error{"invalid playlist text"};
            if (decoded.size()>budget)
                throw Error{"decoded playlist limit",VGM_OVERFLOW};
            budget-=decoded.size();
            auto text=trim(decoded);
            if (!text.empty() && text.front()!='#')
                parse_line(text,list->entries.emplace_back());
            if (end==View::npos)
                break;
            pos=end+1;
        }
        if (list->entries.empty())
            throw Error{"no playlist entries"};
        *out=list.release();
        return VGM_OK;
    } catch (Error e) {
        return error(e);
    } catch (const std::bad_alloc&) {
        return error({"playlist allocation failed",VGM_OUT_OF_MEMORY});
    } catch (...) {
        return error({"playlist failure",VGM_CORE_ERROR});
    }
}
void VGM_CALL destroy_playlist(vgm_playlist* list) { delete list; }
vgm_status VGM_CALL playlist_count(const vgm_playlist* list,uint32_t* count) {
    if (!list || !count)
        return VGM_INVALID_ARGUMENT;
    *count=uint32_t(list->entries.size());
    return VGM_OK;
}
vgm_status VGM_CALL playlist_entry(const vgm_playlist* list,uint32_t i,vgm_playlist_entry* out) {
    if (!list || !out || out->struct_size<sizeof(*out) || i>=list->entries.size())
        return VGM_INVALID_ARGUMENT;
    *out=list->entries[i].view();
    return VGM_OK;
}
} // namespace vgm
