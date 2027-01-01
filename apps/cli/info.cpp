// SPDX-License-Identifier: MIT
#include <vgm/player.hpp>
#include <filesystem>
#include <optional>
#include <vector>
#ifdef VGM_ENABLE_AUDIO
#include "playback.hpp"
#endif
#include <charconv>
#include <cmath>
#include <concepts>
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <string_view>

namespace {
using namespace vgm;
using std::cout;
constexpr const char* names[]{
    "SN76489", "YM2413",   "YM2612",  "YM2151",   "SegaPCM", "RF5C68",   "YM2203",     "YM2608",  "YM2610",
    "YM3812",  "YM3526",   "Y8950",   "YMF262",   "YMF278B", "YMF271",   "YMZ280B",    "RF5C164", "PWM",
    "AY8910",  "Game Boy", "NES APU", "MultiPCM", "uPD7759", "OKIM6258", "OKIM6295",   "SCC",     "K054539",
    "HuC6280", "C140",     "K053260", "POKEY",    "QSound",  "SCSP",     "WonderSwan", "VSU",     "SAA1099",
    "ES5503",  "ES5505",   "X1-010",  "C352",     "GA20",    "Mikey",   "K007232", "K005289",
    "MSM5205", "MSM5232", "BSMT2000", "ICS2115"};
constexpr const char* tags[]{"title",  "title_ja",  "game", "game_ja", "system", "system_ja",
                             "author", "author_ja", "date", "creator", "notes"};
void quoted_text(std::string_view value) {
    cout << '"';
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : value) {
        if (c < 32)
            cout << "\\u00" << hex[c >> 4] << hex[c & 15];
        else {
            if (c == '"' || c == '\\')
                cout << '\\';
            cout << char(c);
        }
    }
    cout << '"';
}
void show_warnings(const Player& player, bool json) {
    for (uint64_t i = 0; i < player.warning_count(); ++i) {
        auto w = player.warning(i);
        if (json) {
            if (i)
                cout << ',';
            cout << "{\"offset\":" << w.offset << ",\"message\":";
            quoted_text(w.message);
            cout << '}';
        } else
            cout << "Warning at " << w.offset << ": " << w.message << '\n';
    }
    if (json)
        cout << "]}\n";
}
constexpr const char* sources[]{"absent", "default", "tag", "explicit", "playlist", "measured"};

void print_song(const SongInfo& song, bool has_song, bool json) {
    cout << (json ? ",\"song_id\":" : " song_id=")
         << (has_song ? std::to_string(song.song_id) : "null");
    auto field = [&](const char* name, const auto& value, uint32_t source) {
        if (!json && !source)
            return;
        if (json)
            cout << ",\"" << name << "\":";
        else
            cout << ' ' << name << '=';
        if (!source)
            cout << "null";
        else if constexpr (std::integral<std::remove_cvref_t<decltype(value)>>)
            cout << value;
        else
            quoted_text(value);
        if (json)
            cout << ",\"" << name << "_source\":\"" << sources[source] << '"';
        else
            cout << '(' << sources[source] << ')';
    };
    field("title", song.title, song.title_source);
    field("artist", song.artist, song.artist_source);
    field("duration_ms", song.duration_ms, song.duration_source);
    field("fade_ms", song.fade_ms, song.fade_source);
    field("intro_ms", song.intro_ms, song.intro_source);
    field("loop_ms", song.loop_ms, song.loop_source);
    field("repeat_count", song.repeat_count, song.repeat_source);
    field("raw_type", song.raw_type, song.type_source);
    cout << (json ? "}" : "\n");
}

void show_catalog(const Player& player, bool json) {
    auto c = player.catalog();
    cout << (json ? "{\"first\":" : "first=") << c.first << (json ? ",\"last\":" : " last=") << c.last
         << (json ? ",\"initial\":" : " initial=") << c.initial << (json ? ",\"count\":" : " count=")
         << (c.has_count ? std::to_string(c.count) : "null")
         << (json ? ",\"list_count\":" : " list_count=") << c.list_count << (json ? ",\"songs\":[" : "\n");
    for (uint32_t i = 0; i < c.list_count; ++i) {
        if (json && i)
            cout << ',';
        cout << (json ? "{\"index\":" : "index=") << i;
        print_song(player.song_at(i), true, json);
    }
    if (json)
        cout << "],\"warnings\":[";
    show_warnings(player, json);
}

void show_playlist(const Playlist& rows, bool json) {
    auto count = rows.size();
    cout << (json ? "{\"list_count\":" : "list_count=") << count << (json ? ",\"entries\":[" : "\n");
    for (uint32_t i = 0; i < count; ++i) {
        auto row = rows.entry(i);
        if (json && i)
            cout << ',';
        cout << (json ? "{\"playlist_index\":" : "playlist_index=") << i
             << (json ? ",\"position\":" : " position=") << i+1 << (json ? ",\"file\":" : " file=");
        quoted_text(row.file);
        cout << (json ? ",\"format\":" : " format=");
        quoted_text(row.format);
        cout << (json ? ",\"number\":" : " number=");
        quoted_text(row.number);
        print_song(row.song, row.has_song, json);
    }
    if (json)
        cout << "]}\n";
}

uint32_t playlist_encoding(const std::filesystem::path& path) {
    auto ext = path.extension().u8string();
    for (auto& ch : ext)
        if (ch >= 'A' && ch <= 'Z')
            ch += 'a' - 'A';
    return ext == u8".m3u" ? VGM_M3U : ext == u8".m3u8" ? VGM_M3U8 : 0;
}

std::filesystem::path resolve_file(const std::filesystem::path& list, std::string file) {
    namespace fs = std::filesystem;
    std::replace(file.begin(), file.end(), '\\', '/');
    if (file.empty() || file.front() == '/' || file.find(':') != std::string::npos)
        return {};
    fs::path relative(std::u8string(file.begin(), file.end()));
    relative = relative.lexically_normal();
    if (*relative.begin() == ".." || playlist_encoding(relative))
        return {};
    auto root = fs::canonical(fs::absolute(list).parent_path());
    auto path = fs::weakly_canonical(root / relative);
    auto local = path.lexically_relative(root);
    if (local.empty() || local == "." || *local.begin() == ".." || playlist_encoding(path))
        return {};
    return path;
}

void show(const Player& player, bool json) {
    auto m = player.info();
    auto format = player.format_info();
    if (format.format != VGM_PLAYER_FORMAT_VGM && format.format != VGM_PLAYER_FORMAT_S98) {
        const auto p = player.program_info();
        auto count = p.has_count ? std::to_string(p.count) : (json ? "null" : "unknown");
        const bool kss = format.format == VGM_PLAYER_FORMAT_KSS;
        const auto gain = kss ? player.volume(0).effective_main : 1.;
        if (json)
            cout << "{\"format\":" << format.format << ",\"version\":" << format.format_version
                 << ",\"song_count\":" << count << ",\"default_song\":" << uint64_t(p.initial) + 1
                 << ",\"duration_ms\":" << p.duration_ms << ",\"duration_source\":\"" << sources[p.duration_source]
                 << "\",\"fade_ms\":" << p.fade_ms << ",\"fade_source\":\"" << sources[p.fade_source]
                 << "\",\"missing\":" << p.missing << ",\"resources\":[";
        else
            cout << (kss ? "KSS" : format.format == VGM_PLAYER_FORMAT_HES ? "HES v0" :
                     format.format == VGM_PLAYER_FORMAT_NSF ? "NSF v1" :
                     format.format == VGM_PLAYER_FORMAT_PSF1 ? "PSF1" :
                     format.format == VGM_PLAYER_FORMAT_ZMD ? (format.format_version==0x20 ? "ZMD Ver.2" : "ZMD Ver.3") :
                     format.format == VGM_PLAYER_FORMAT_FMP ? "FMP" :
                     format.format == VGM_PLAYER_FORMAT_MDX ? "MDX" :
                     format.format == VGM_PLAYER_FORMAT_SPC ? "SPC v0.30" : "Program " + std::to_string(format.format) + " v" +
                                      std::to_string(format.format_version)) << ", songs " << count
                 << ", default " << uint64_t(p.initial) + 1 << "\nduration " << p.duration_ms << " ms ("
                 << sources[p.duration_source] << "), fade " << p.fade_ms << " ms (" << sources[p.fade_source]
                 << ")\nmissing " << p.missing << '\n';
        for (uint32_t i = 0; i < p.resources; ++i) {
            auto resource = player.resource_name(i);
            if (json)
                cout << (i ? ",{" : "{") << "\"name\":";
            quoted_text(resource.name);
            if (json)
                cout << ",\"supplied\":" << (resource.supplied ? "true" : "false") << "}";
            else
                cout << (resource.supplied ? " supplied\n" : " missing\n");
        }
        if (json)
            cout << "]";
        if (format.format == VGM_PLAYER_FORMAT_ZMD) {
            if (json) cout << ",\"devices\":[";
            for (uint64_t i=0;i<m.chip_count;++i) {
                if (i) cout << (json ? "," : ", ");
                auto name=names[player.chip(i).key.chip];
                if (json) quoted_text(name);
                else cout << name << " #0";
            }
            cout << (json ? "]" : "\n");
        }
        if (format.format == VGM_PLAYER_FORMAT_FMP) {
            cout << (json ? ",\"devices\":[\"YM2608\"" : "YM2608 #0");
            if (m.chip_count>1) cout << (json ? ",\"PPZ8\"" : ", PPZ8 #0");
            cout << (json ? "],\"title\":" : "\nTitle: ");
            quoted_text(player.song_info(0).title);
            cout << (json ? ",\"effective_ssg\":" : "\n  Effective SSG gain: x") << player.volume(0).effective_ssg;
            if (!json) cout << '\n';
        }
        if (format.format == VGM_PLAYER_FORMAT_MDX) {
            if (json) cout << ",\"title\":";
            else cout << "Title: ";
            quoted_text(player.song_info(0).title);
            cout << (json ? ",\"devices\":[\"YM2151\"" : "\nYM2151 #0");
            if (m.chip_count > 1) {
                auto name = player.chip(1).key.chip == VGM_PLAYER_PCM8 ? "PCM8" : "OKIM6258";
                cout << (json ? ",\"" : ", ") << name << (json ? "\"" : " #0");
            }
            cout << (json ? "]" : "\n");
        }
        if (format.format == VGM_PLAYER_FORMAT_PSF1)
            cout << (json ? ",\"device\":\"SPU\",\"volume\":" : "SPU #0, volume ")
                 << std::setprecision(17) << player.volume(0).effective_main << (json ? "" : "\n");
        if (format.format == VGM_PLAYER_FORMAT_SPC)
            cout << (json ? ",\"device\":\"S-DSP\"" : "S-DSP #0, 32000 Hz stereo\n");
        if (kss) {
            cout << (json ? ",\"psg_gain\":" : "PSG gain ") << std::setprecision(17) << gain;
            for (uint64_t i = 1; i < m.chip_count; ++i) {
                if (player.chip(i).key.chip == VGM_CHIP_SCC)
                    cout << (json ? ",\"scc_candidate\":true,\"scc_gain\":" : ", SCC candidate gain ")
                         << player.volume(i).effective_main;
                else if (player.chip(i).key.chip == VGM_CHIP_YM2413)
                    cout << (json ? ",\"fmpac_gain\":" : ", FMPAC gain ") << player.volume(i).effective_main;
            }
        }
        if (format.format == VGM_PLAYER_FORMAT_NSF) {
            const auto mix = player.nsf_mix();
            constexpr const char* names[]{"VRC6","VRC7","FDS","MMC5","N163","5B"};
            if (json)
                cout << ",\"nsf_mix\":{\"declared_mask\":" << mix.declared_mask
                     << ",\"synchronous_mask\":" << mix.synchronous_mask
                     << ",\"apu_gain\":" << mix.apu_gain << ",\"expansion_gain\":{";
            else
                cout << "NSF expansions: " << mix.declared_mask << " (declared)\n"
                     << "Base gains (not measured): APU x" << mix.apu_gain << '\n';
            bool first = true;
            for (unsigned i=0; i<6; ++i) {
                if (!(mix.declared_mask & (1u<<i)))
                    continue;
                if (json)
                    cout << (first ? "\"" : ",\"") << names[i] << "\":";
                else
                    cout << "  " << names[i] << ((mix.synchronous_mask & (1u<<i)) ?
                            " (APU mix)" : " (separate track)") << " x";
                cout << std::setprecision(17) << mix.expansion_gain[i];
                if (!json)
                    cout << '\n';
                first = false;
            }
            if (json)
                cout << "}}";
        }
        if (json)
            cout << ",\"warnings\":[";
        else if (kss)
            cout << '\n';
        show_warnings(player, json);
        return;
    }
    // Resolve all gains before writing JSON so a bad volume cannot truncate the report.
    std::vector<vgm_player_volume> volumes;
    for (uint64_t i = 0; i < m.chip_count; ++i)
        volumes.push_back(player.volume(i));
    constexpr const char* modes[]{"default", "absolute", "relative", "absolute+relative"};
    if (format.format == VGM_PLAYER_FORMAT_S98)
        cout << (json ? "{\"playable\":false,\"format\":\"S98\",\"version\":\"" : "S98 v")
             << format.format_version;
    else {
        if (json)
            cout << "{\"playable\":false,\"version\":\"";
        else
            cout << "VGM ";
        cout << std::hex << (m.version >> 8) << '.' << ((m.version >> 4) & 15) << (m.version & 15) << std::dec;
    }
    if (json)
        cout << "\",\"ticks\":" << m.ticks << ",\"declared_ticks\":" << m.declared_ticks
             << ",\"loop_ticks\":" << m.loop_ticks << ",\"declared_loop_ticks\":" << m.declared_loop
             << ",\"gd3\":{";
    else
        cout << " (probe only)\nTicks at 44100 Hz (measured/declared): " << m.ticks << "/"
             << m.declared_ticks << " loop " << m.loop_ticks << "/" << m.declared_loop << '\n';
    for (size_t i = 0; i < std::size(m.gd3); i++) {
        if (json) {
            if (i)
                cout << ',';
            quoted_text(tags[i]);
            cout << ':';
            quoted_text(m.gd3[i]);
        } else if (*m.gd3[i]) {
            cout << tags[i] << " ";
            quoted_text(m.gd3[i]);
            cout << '\n';
        }
    }
    if (json)
        cout << '}' << std::setprecision(17);
    if (!volumes.empty()) {
        const auto& v = volumes.front();
        if (json)
            cout << ",\"volume_modifier\":" << v.modifier << ",\"raw_volume_modifier\":" << v.raw_modifier
                 << ",\"master_gain\":" << v.master;
        else
            cout << "Volume modifier: " << v.modifier << " (x" << v.master << ")\n";
    }
    if (json)
        cout << ",\"chips\":[";
    for (uint64_t i = 0; i < m.chip_count; ++i) {
        auto c = player.chip(i);
        const auto& v = volumes[i];
        const double before = v.master * v.ssg * v.builtin_ssg;
        const bool adjusted = before != v.effective_ssg;
        const bool ssg_only = adjusted && v.effective_main == 0;
        unsigned id = c.key.chip;
        const bool extension = id >= VGM_CHIP_K007232;
        if (json) {
            if (i)
                cout << ',';
            cout << "{\"id\":" << id << ",\"name\":\"" << names[id]
                 << "\",\"instance\":" << unsigned(c.key.instance) << ",\"variant\":" << unsigned(c.variant)
                 << ",\"clock_hz\":" << c.clock_hz << ",\"caps\":" << c.required_caps
                 << (extension ? ",\"implementation_extension\":true" : "")
                 << ",\"volume\":{\"main\":" << v.main << ",\"main_mode\":\"" << modes[v.main_mode]
                 << "\",\"effective_main\":" << v.effective_main << ",\"ssg\":" << v.ssg
                 << ",\"ssg_mode\":\"" << modes[v.ssg_mode] << "\",\"has_ssg\":" << (v.has_ssg ? "true" : "false");
            if (v.has_ssg)
                cout << ",\"builtin_ssg\":" << v.builtin_ssg << ",\"ssg_before_compat\":" << before
                     << ",\"ssg_only_adjusted\":" << (ssg_only ? "true" : "false")
                     << ",\"ssg_adjusted\":" << (adjusted ? "true" : "false")
                     << ",\"effective_ssg\":" << v.effective_ssg;
            cout << "}}";
        } else {
            cout << names[id] << " #" << unsigned(c.key.instance) << " variant " << unsigned(c.variant)
                 << " clock " << c.clock_hz << " Hz caps " << c.required_caps
                 << (extension ? " (implementation extension)" : "") << '\n';
            cout << "  Main volume: " << 100 * v.main << "% (" << modes[v.main_mode] << ")\n";
            if (v.has_ssg || v.ssg_mode)
                cout << "  SSG volume: " << 100 * v.ssg << "% (" << modes[v.ssg_mode] << ")"
                     << (v.has_ssg ? "" : " (no separate built-in SSG output)") << '\n';
            if (v.has_ssg) {
                cout << "  Built-in SSG gain: " << 100 * v.builtin_ssg << "%\n"
                     << "  SSG before compatibility: x" << before << '\n'
                     << "  Compatibility SSG: "
                     << (ssg_only ? "SSG-only (main muted)" : !adjusted ? "unchanged" :
                         v.effective_ssg == v.effective_main * .25 ? "25% of main" : "50% of main") << '\n';
            }
            cout << "  Effective main gain: x" << v.effective_main << '\n';
            if (v.has_ssg)
                cout << "  Effective SSG gain: x" << v.effective_ssg << '\n';
        }
    }
    if (json)
        cout << "],\"unsupported\":[";
    if (json)
        cout << "],\"warnings\":[";
    show_warnings(player, json);
}
std::optional<unsigned> chip_id(std::string_view text) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : int(c); };
    for (unsigned i = 0; i < std::size(names); i++) {
        if (std::ranges::equal(std::string_view(names[i]), text, {}, lower, lower))
            return unsigned(i);
    }
    return {};
}
template <std::integral T> bool number(std::string_view arg, T& out) {
    auto [ptr, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), out);
    return ec == std::errc{} && ptr == arg.data() + arg.size();
}
// Xcode 16.4 only provides integral from_chars. Keep decimal seconds locale-independent.
bool number(std::string_view arg, double& out) {
    if (arg.empty() || arg.front() == '+')
        return false;
    std::istringstream input{std::string(arg)};
    input.imbue(std::locale::classic());
    return (input >> std::noskipws >> out) && input.eof() && std::isfinite(out);
}
// Multiply in decimal before truncation: 0.35 * 44100 in binary can fall below 15435.
bool limit_ticks(std::string_view text, uint64_t& out) {
    auto e = text.find_first_of("eE");
    int exponent{};
    if (e != text.npos) {
        auto power = text.substr(e + 1);
        if (power.starts_with('+')) {
            power.remove_prefix(1);
            if (power.starts_with('-'))
                return false;
        }
        if (!number(power, exponent))
            return false;
        text = text.substr(0, e);
    }
    std::string digits(text);
    auto dot = digits.find('.');
    int64_t shift = exponent;
    if (dot != digits.npos) {
        shift -= static_cast<int64_t>(digits.size() - dot - 1);
        digits.erase(dot, 1);
    }
    unsigned carry{};
    for (auto it = digits.rbegin(); it != digits.rend(); ++it) {
        if (*it < '0' || *it > '9')
            return false;
        const unsigned product = unsigned(*it - '0') * 44100 + carry;
        *it = char('0' + product % 10);
        carry = product / 10;
    }
    digits.insert(0, std::to_string(carry));
    digits.erase(0, digits.find_first_not_of('0'));
    const auto length = static_cast<int64_t>(digits.size()) + shift;
    if (digits.empty() || length < 1 || length > 20)
        return false;
    digits.resize(static_cast<size_t>(length), '0');
    return number(digits, out);
}
bool milliseconds(std::string_view text, uint64_t& out) {
    auto dot = text.find('.');
    uint64_t seconds{};
    if (!number(text.substr(0, dot), seconds))
        return false;
    uint32_t fraction{};
    if (dot != text.npos) {
        auto digits = text.substr(dot + 1);
        if (digits.empty() || digits.size() > 3 || !number(digits, fraction))
            return false;
        if (digits.size() < 3)
            fraction *= digits.size() == 1 ? 100 : 10;
    }
    if (seconds > (UINT64_MAX - fraction) / 1000)
        return false;
    out = seconds * 1000 + fraction;
    return true;
}
int fail(vgm_player_diagnostic d) {
    std::cerr << d.message;
    if (d.has_chip)
        std::cerr << " " << (d.key.chip == VGM_PLAYER_S_DSP ? "S-DSP" : d.key.chip == VGM_PLAYER_SPU ? "SPU" :
                             d.key.chip == VGM_PLAYER_PCM8 ? "PCM8" :
                             d.key.chip == VGM_PLAYER_PPZ8 ? "PPZ8" : names[d.key.chip]) << ":" << d.key.instance;
    if (d.has_source)
        std::cerr << " at " << d.offset;
    std::cerr << '\n';
    if (d.status == VGM_INVALID_ARGUMENT || d.status == VGM_OVERFLOW)
        return 2;
    return d.status == VGM_UNSUPPORTED ? 3 : 4;
}
int list(const Player& player, bool json, std::optional<unsigned> filter) {
    if (json)
        cout << "{\"cores\":[";
    bool comma = false;
    for (uint64_t i = 0; i < player.core_count(); ++i) {
        auto s = player.core(i);
        if (filter && *filter != s.chip)
            continue;
        if (json) {
            if (comma)
                cout << ',';
            cout << "{\"id\":";
            quoted_text(s.id);
            cout << ",\"chip\":";
            quoted_text(names[s.chip]);
            cout << ",\"variant\":" << s.variant << ",\"caps\":" << s.capabilities << ",\"license\":";
            quoted_text(s.license);
            cout << ",\"revision\":";
            quoted_text(s.revision);
            cout << "}";
            comma = true;
        } else
            cout << s.id << " " << names[s.chip] << " variant " << s.variant << " caps "
                 << s.capabilities << " " << s.license << " " << s.revision << "\n";
    }
    if (json)
        cout << "]}\n";
    return 0;
}
std::string utf8_text(const std::filesystem::path& path) {
    auto bytes = path.u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
} // namespace
#ifdef _WIN32
int wmain(int argc, wchar_t** native) try {
    // Open paths directly from UTF-16. Virtual names must match the UTF-8 Player API.
    std::vector<std::string> argv;
    for (int i = 0; i < argc; ++i)
        argv.push_back(utf8_text(native[i]));
#else
int main(int argc, char** native) try {
    auto argv = native;
#endif
    auto usage = [] {
        std::cerr
            << "usage: vgmplay --version\n"
               "       vgmplay info <file> [--songs] [--json] [--strict] [--resource name file]\n"
               "  Compatibility mode is the default. Use --strict for strict mode.\n"
               "  cores [--chip name] [--json] [--plugin absolute-path]\n"
               "  plugin inspect <trusted-absolute-path> [--json] (executes native code)\n"
#ifdef VGM_ENABLE_AUDIO
               "  play <file> [same options as render below, except -o and --format]\n"
#endif
               "  render <file> -o <wav> [--rate hz] [--format s16|f32] [--loops count|infinite]\n"
               "    [--strict] [--limit seconds] [--fade seconds] [--core chip[:instance]=id] [--plugin "
               "absolute-path]\n"
               "    [--opll-bank file]\n"
               "    [--opll-rhythm file] [--opll-melody file] [--vrc7-melody file] [--opna-rhythm file] [--opna-crc32 hex]\n"
               "    [--opl4-rom file] [--opl4-crc32 hex]\n"
               "    [--song N] [--duration seconds] [--resource name file] (program inputs only)\n"
               "    [--volume factor] (linear gain, default 1, 0 mutes)\n";
        return 1;
    };
    if (argc < 2)
        return usage();
    std::string_view cmd = argv[1];
    if (cmd == "--version" && argc == 2) {
        std::cout << "libvgmplay " VGM_PRODUCT_VERSION "\n";
        return 0;
    }
    if (cmd == "--help" && argc == 2) {
        usage();
        return 0;
    }
    bool play = cmd == "play";
#ifndef VGM_ENABLE_AUDIO
    if (play) {
        std::cerr << "audio device support disabled\n";
        return 5;
    }
#endif
    bool info = cmd == "info", render = play || cmd == "render", cores = cmd == "cores",
         inspect = cmd == "plugin";
    if ((!info && !render && !cores && !inspect) || ((info || render) && argc < 3) ||
        (inspect && (argc < 4 || std::string_view(argv[2]) != "inspect")))
        return usage();
    bool songs = false, json = false, volume_set = false;
    Player player;
    uint32_t mode = VGM_PLAYER_COMPAT;
    auto options = player.options();
    vgm_player_program_options selection{};
    bool program = false;
    std::optional<std::string_view> fade;
    std::vector<std::pair<std::string_view, std::filesystem::path>> resources;
    uint32_t format = VGM_PLAYER_S16;
    std::optional<unsigned> filter;
    uint32_t custom = VGM_PLAYER_NO_BANK;
    std::filesystem::path output, rhythm, opl4_path, drums, combined, melody, vrc7_melody;
    std::optional<uint32_t> opl4_crc;
    std::vector<std::filesystem::path> plugins;
    if (inspect)
        plugins.emplace_back(native[3]);
    for (int i = cores ? 2 : inspect ? 4 : 3; i < argc; i++) {
        std::string_view arg = argv[i];
        if (arg == "--songs" && info) {
            songs = true;
            continue;
        }
        if (arg == "--json" && !render) {
            json = true;
            continue;
        }
        if (arg == "--strict" && (info || render)) {
            mode = VGM_PLAYER_STRICT;
            continue;
        }
        if (++i >= argc)
            return usage();
        std::string_view v = argv[i];
        if (arg == "--plugin" && (cores || render))
            plugins.emplace_back(native[i]);
        else if (arg == "--chip" && cores) {
            filter = chip_id(v);
            if (!filter)
                return usage();
        } else if ((info || render) && arg == "--resource" && !v.empty() && i + 1 < argc)
            resources.emplace_back(v, native[++i]);
        else if (!render)
            return usage();
        else if (arg == "--song" && !(selection.fields & VGM_PROGRAM_SONG)) {
            if (!number(v, selection.song) || !selection.song)
                return usage();
            --selection.song;
            selection.fields |= VGM_PROGRAM_SONG;
        } else if (arg == "--duration" && !(selection.fields & VGM_PROGRAM_DURATION)) {
            if (!milliseconds(v, selection.duration_ms))
                return usage();
            selection.fields |= VGM_PROGRAM_DURATION;
        }
        else if ((arg == "--custom-opll-melody" || arg == "--custom-vrc7-melody") &&
                 !v.empty() && melody.empty() && vrc7_melody.empty()) {
            custom = arg == "--custom-opll-melody" ? VGM_PLAYER_YM2413 : VGM_PLAYER_VRC7;
            (custom == VGM_PLAYER_VRC7 ? vrc7_melody : melody) = native[i];
        } else if (!custom && arg == "--opll-melody" && !v.empty() && melody.empty())
            melody = native[i];
        else if (!custom && arg == "--vrc7-melody" && !v.empty() && vrc7_melody.empty())
            vrc7_melody = native[i];
        else if (arg == "--opll-bank" && !v.empty() && combined.empty())
            combined = native[i];
        else if (arg == "--opll-rhythm" && !v.empty() && drums.empty())
            drums = native[i];
        else if (arg == "--opna-rhythm" && !v.empty() && rhythm.empty())
            rhythm = native[i];
        else if (arg == "--opl4-rom" && !v.empty() && opl4_path.empty())
            opl4_path = native[i];
        else if ((arg == "--opna-crc32" && !options.check_crc) || (arg == "--opl4-crc32" && !opl4_crc)) {
            uint32_t value{};
            auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), value, 16);
            if (v.size() != 8 || ec != std::errc{} || end != v.data() + v.size())
                return usage();
            if (arg == "--opl4-crc32")
                opl4_crc = value;
            else {
                options.opna_crc32 = value;
                options.check_crc = 1;
            }
        } else if (!play && arg == "-o")
            output = native[i];
        else if (!play && arg == "--format") {
            if (v == "f32")
                format = VGM_PLAYER_F32;
            else if (v == "s16")
                format = VGM_PLAYER_S16;
            else
                return usage();
        } else if (arg == "--rate") {
            if (!number(v, options.rate))
                return usage();
        } else if (arg == "--volume" && !volume_set) {
            if (!number(v, options.master_gain) || options.master_gain < 0)
                return usage();
            volume_set = true;
        } else if (arg == "--fade") {
            fade = v;
            if (!number(v, options.fade_seconds))
                return usage();
        } else if (arg == "--limit") {
            if (!limit_ticks(v, options.limit_ticks))
                return usage();
        } else if (arg == "--loops") {
            if (v == "infinite")
                options.loop_mode = VGM_PLAYER_UNBOUNDED;
            else {
                uint64_t count{};
                if (!number(v, count))
                    return usage();
                options.loop_mode = VGM_PLAYER_REPEAT;
                options.repeats = count;
            }
        } else if (arg == "--core") {
            auto eq = v.find('=');
            if (eq == v.npos || eq + 1 == v.size())
                return usage();
            auto key = v.substr(0, eq);
            auto colon = key.find(':');
            auto id = chip_id(key.substr(0, colon));
            if (!id)
                return usage();
            uint32_t index = VGM_PLAYER_ALL_INSTANCES;
            if (colon != key.npos && (!number(key.substr(colon + 1), index) || index > 1))
                return usage();
            try {
                player.choose({*id, index}, v.data() + eq + 1);
            } catch (const PlayerError& e) {
                if (e.diagnostic().status == VGM_INVALID_ARGUMENT)
                    return usage();
                throw;
            }
        } else
            return usage();
    }
    if (render && !play && output.empty())
        return usage();
    auto error = [&](int code, std::string_view msg, uint64_t at = 0, std::optional<uint8_t> opcode = {}) {
        if (json) {
            cout << "{\"error\":";
            quoted_text(msg);
            cout << ",\"offset\":" << at;
            if (opcode)
                cout << ",\"opcode\":" << unsigned(*opcode);
            cout << "}\n";
        } else {
            std::cerr << msg << " at " << at;
            if (opcode)
                std::cerr << " opcode " << unsigned(*opcode);
            std::cerr << '\n';
        }
        return code;
    };
    try {
        if (cores || render)
            player.add_standard();
        for (auto& path : plugins) {
            auto utf8 = utf8_text(path);
            std::cerr << "Loading this plugin executes native code: " << std::quoted(utf8) << '\n';
            player.load(utf8.c_str());
        }
        if (cores || inspect)
            return list(player, json, filter);
    } catch (const PlayerError& e) {
        if (!json)
            throw;
        auto d = e.diagnostic();
        return error(d.status == VGM_UNSUPPORTED ? 3 :
                     d.status == VGM_INVALID_ARGUMENT || d.status == VGM_OVERFLOW ? 2 : 4, d.message);
    }
    std::filesystem::path input(native[2]);
    std::optional<Playlist> rows;
    uint32_t expected_format{};
    uint32_t index = 0;
    try {
        std::vector<uint8_t> data;
        auto read_input = [&](uint64_t limit) {
            std::ifstream in(input, std::ios::binary | std::ios::ate);
            if (!in)
                return error(4, "cannot open input");
            std::streamoff n = in.tellg();
            if (n < 0)
                return error(4, "cannot measure input");
            if (uint64_t(n) > limit)
                return error(2, "input limit");
            data.resize(size_t(n));
            if (!in.seekg(0).read(reinterpret_cast<char*>(data.data()), n))
                return error(4, "cannot read input");
            return 0;
        };
        if (auto encoding = playlist_encoding(input)) {
            if (auto rc = read_input(4 * 1024 * 1024))
                return rc;
            rows.emplace(Playlist::parse(data, encoding));
            if (info) {
                if (!resources.empty())
                    return error(2, "--resource requires a program file, not a playlist listing");
                show_playlist(*rows, json);
                return 0;
            }
            if (!(selection.fields & VGM_PROGRAM_SONG))
                return error(2, "playlist requires --song");
            index = selection.song;
            if (index >= rows->size())
                return error(2, "playlist position out of range");
            selection.fields &= ~uint32_t(VGM_PROGRAM_SONG);
            selection.song = 0;
            auto row = rows->entry(index);
            if (row.format == "KSS")
                expected_format = VGM_PLAYER_FORMAT_KSS;
            else if (row.format == "HES")
                expected_format = VGM_PLAYER_FORMAT_HES;
            else if (row.format == "NSF")
                expected_format = VGM_PLAYER_FORMAT_NSF;
            else if (row.format == "SPC")
                expected_format = VGM_PLAYER_FORMAT_SPC;
            else if (row.format == "PSF")
                expected_format = VGM_PLAYER_FORMAT_PSF1;
            else
                return error(3, "playlist selection supports KSS, HES, NSF, SPC and PSF only");
            input = resolve_file(input, row.file);
            if (input.empty())
                return error(2, "expected relative file under playlist directory");
            std::cerr << "playlist position " << index+1 << ", number "
                      << (row.has_song ? row.number : "initial") << '\n';
        }
        if (auto rc = read_input(player.limits().input))
            return rc;
        player.probe(data, mode);
        const auto kind = player.format_info().format;
        if (rows && kind != expected_format)
            return error(2, "playlist format does not match input");
        program = kind != VGM_PLAYER_FORMAT_VGM && kind != VGM_PLAYER_FORMAT_S98;
        if (!program && (selection.fields || !resources.empty()))
            return error(2, "program options require program input");
        if (program && (!opl4_path.empty() || opl4_crc))
            return error(2, "OPL4 ROM requires an input with YMF278B");
        if (program && fade) {
            if (options.fade_seconds < 0)
                return error(2, "negative fade");
            auto seconds = std::string_view(*fade);
            if (options.fade_seconds == 0 && seconds.starts_with('-'))
                seconds.remove_prefix(1);
            if (!milliseconds(seconds, selection.fade_ms))
                return usage();
            selection.fields |= VGM_PROGRAM_FADE;
            options.fade_seconds = 0;
        }
        auto remaining = player.limits().input - data.size();
        for (const auto& [name, path] : resources) {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file)
                return error(4, "cannot open resource");
            const std::streamoff size = file.tellg();
            if (size < 0)
                return error(4, "cannot measure resource");
            if (uint64_t(size) > remaining)
                return error(2, "resource input limit");
            remaining -= uint64_t(size);
            std::vector<uint8_t> bytes(static_cast<size_t>(size));
            if (!file.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size))
                return error(4, "cannot read resource");
            player.add_resource(name, bytes);
        }
        if (info) {
            if (songs)
                show_catalog(player, json);
            else
                show(player, json);
            return 0;
        }
    } catch (const PlayerError& e) {
        auto d = e.diagnostic();
        return error(d.status == VGM_UNSUPPORTED ? 3 : 2, d.message, d.offset,
                     d.has_opcode ? std::optional{uint8_t(d.opcode)} : std::nullopt);
    }
    uint64_t reported = player.warning_count();
    for (uint64_t i = 0; i < reported; ++i) {
        auto w = player.warning(i);
        std::cerr << w.message << " at " << w.offset << '\n';
    }
    const auto fm = player.required_bank();
    const bool vrc7 = fm == VGM_PLAYER_VRC7;
    if (program && ((!vrc7_melody.empty() && !vrc7) || (!melody.empty() && fm != VGM_PLAYER_YM2413)))
        return error(2, vrc7 || (fm == VGM_PLAYER_NO_BANK && !vrc7_melody.empty())
                            ? "program melody requires VRC7 and a VRC7 option"
                            : "program melody requires YM2413 and an OPLL option");
    if (custom && custom != fm)
        return error(2, "custom melody does not match the requested chip");
    std::vector<uint8_t> bytes, rom_bytes;
    auto& bank_path = vrc7 ? vrc7_melody : melody;
    if (!combined.empty()) {
        if (fm != VGM_PLAYER_YM2413 || !melody.empty() || !vrc7_melody.empty() || !drums.empty())
            return error(2, "--opll-bank requires YM2413 and excludes separate melody and rhythm options");
        std::ifstream bank(combined, std::ios::binary);
        if (!bank)
            return error(4, "cannot open YM2413 bank");
        bytes.resize(144);
        const bool exact_size = bank.read(reinterpret_cast<char*>(bytes.data()), 144) &&
                                bank.peek() == std::char_traits<char>::eof();
        if (bank.bad())
            return error(4, "cannot read YM2413 bank");
        if (!exact_size)
            return error(2, "expected 144-byte YM2413 bank");
        options.opll_bank = {bytes.data(), bytes.size()};
    } else if (fm != VGM_PLAYER_NO_BANK && !bank_path.empty()) {
        std::ifstream bank(bank_path, std::ios::binary | std::ios::ate);
        bytes.resize(120);
        const auto size = bank.tellg();
        if (size != 120 || !bank.seekg(0).read(reinterpret_cast<char*>(bytes.data()), 120)) {
            std::cerr << "missing or invalid " << (vrc7 ? "VRC7" : "YM2413") << " melody file "
                      << std::quoted(utf8_text(bank_path))
                      << " (expected 120 bytes; specify "
                      << (vrc7 ? "--vrc7-melody" : "--opll-melody")
                      << ")\n";
            return size >= 0 && size != 120 ? 2 : 4;
        }
        if (vrc7)
            set_vrc7_melody(options, bytes);
        else
            set_opll_melody(options, bytes);
    }
    uint8_t drum_bytes[24]{};
    if (!drums.empty()) {
        if (fm != VGM_PLAYER_YM2413)
            return error(2, "--opll-rhythm requires YM2413");
        std::ifstream file(drums, std::ios::binary | std::ios::ate);
        if (!file)
            return error(4, "cannot open OPLL rhythm file");
        const std::streamoff size = file.tellg();
        if (size < 0)
            return error(4, "cannot measure OPLL rhythm file");
        if (size != 24)
            return error(2, "expected 24-byte OPLL rhythm file");
        if (!file.seekg(0).read(reinterpret_cast<char*>(drum_bytes), 24))
            return error(4, "cannot read OPLL rhythm file");
        options.opll_rhythm = {drum_bytes, 24};
    }
    std::vector<uint8_t> opl4_bytes;
    if (!opl4_path.empty()) {
        std::ifstream rom(opl4_path, std::ios::binary | std::ios::ate);
        if (!rom)
            return error(4, "cannot open OPL4 ROM");
        const std::streamoff size = rom.tellg();
        if (size < 0)
            return error(4, "cannot measure OPL4 ROM");
        if (size != 0x200000)
            return error(2, "expected 2097152-byte OPL4 ROM");
        opl4_bytes.resize(0x200000);
        if (!rom.seekg(0).read(reinterpret_cast<char*>(opl4_bytes.data()), 0x200000))
            return error(4, "cannot read OPL4 ROM");
    } else if (opl4_crc)
        return error(2, "--opl4-crc32 requires --opl4-rom");
    if (!rhythm.empty()) {
        std::ifstream rom(rhythm, std::ios::binary | std::ios::ate);
        if (!rom)
            return error(4, "cannot open OPNA rhythm ROM");
        const std::streamoff size = rom.tellg();
        if (size < 0)
            return error(4, "cannot measure OPNA rhythm ROM");
        if (size != 8192)
            return error(2, "expected 8192-byte OPNA rhythm ROM");
        rom_bytes.resize(8192);
        options.opna_rhythm = {rom_bytes.data(), rom_bytes.size()};
        if (!rom.seekg(0).read(reinterpret_cast<char*>(rom_bytes.data()), 8192))
            return error(4, "cannot read OPNA rhythm ROM");
    }
    if (options.loop_mode == VGM_PLAYER_UNBOUNDED && !options.limit_ticks && !(program && play)) {
        std::cerr << "invalid output rate, fade or unbounded loop\n";
        return 2;
    }
    auto report = [&] {
        while (reported < player.warning_count())
            fail(player.warning(reported++));
    };
    try {
        if (program) {
            if (rows)
                player.open_entry(options, *rows, index, selection);
            else
                player.open_program(options, selection);
        } else if (opl4_bytes.empty())
            player.open(options);
        else
            player.open(options, opl4_bytes, opl4_crc);
    } catch (const PlayerError& e) {
        report();
        auto d = e.diagnostic();
        if (d.has_chip && d.key.chip == VGM_CHIP_YM2413 && (!combined.empty() || !bank_path.empty()))
            std::cerr << (vrc7 ? "VRC7" : "OPLL") << " bank file "
                      << std::quoted(utf8_text(combined.empty() ? bank_path : combined)) << '\n';
        return fail(d);
    }
    report();
#ifdef VGM_ENABLE_AUDIO
    if (play) {
        int result = vgm::cli::play(player);
        report();
        return result;
    }
#endif
    std::error_code ec;
    if (!vrc7_melody.empty() && std::filesystem::equivalent(vrc7_melody, output, ec))
        return error(4, "output would overwrite VRC7 melody bank");
    if (!melody.empty() && std::filesystem::equivalent(melody, output, ec))
        return error(4, "output would overwrite OPLL melody bank");
    if (!combined.empty() && std::filesystem::equivalent(combined, output, ec))
        return error(4, "output would overwrite YM2413 bank");
    if (!drums.empty() && std::filesystem::equivalent(drums, output, ec))
        return error(4, "output would overwrite OPLL rhythm bank");
    if (!opl4_path.empty() && std::filesystem::equivalent(opl4_path, output, ec))
        return error(4, "output would overwrite OPL4 ROM");
    if (!rhythm.empty() && std::filesystem::equivalent(rhythm, output, ec))
        return error(4, "output would overwrite OPNA rhythm ROM");
    if (std::filesystem::equivalent(native[2], output, ec) || (rows && std::filesystem::equivalent(input, output, ec)))
        return error(4, "output would overwrite input");
    for (auto& path : plugins)
        if (std::filesystem::equivalent(path, output, ec))
            return error(4, "output would overwrite plugin");
    for (const auto& resource : resources)
        if (std::filesystem::equivalent(resource.second, output, ec))
            return error(4, "output would overwrite resource");
    std::ofstream wav(output, std::ios::binary);
    if (!wav)
        return error(4, "cannot open WAV");
    try {
        player.write_wav(format, [](void* user, const uint8_t* buffer, uint64_t size) -> vgm_status {
            auto& out = *static_cast<std::ofstream*>(user);
            return out.write(reinterpret_cast<const char*>(buffer), std::streamsize(size)) ? VGM_OK : VGM_SINK_ERROR;
        }, &wav);
    } catch (const PlayerError& e) {
        report();
        return fail(e.diagnostic());
    }
    report();
    wav.close();
    if (!wav)
        return error(4, "cannot finish WAV");
    auto pos = player.position();
    if (pos.peak > 1)
        std::cerr << "peak exceeds full scale: " << pos.peak << '\n';
    cout << pos.total_frames << " frames\n";
    return 0;
} catch (const vgm::PlayerError& e) {
    return fail(e.diagnostic());
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 4;
}
