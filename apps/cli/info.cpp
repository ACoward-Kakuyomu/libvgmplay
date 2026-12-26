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
void show(const Player& player, bool json) {
    auto m = player.info();
    // Resolve all gains before writing JSON so a bad volume cannot truncate the report.
    std::vector<vgm_player_volume> volumes;
    for (uint64_t i = 0; i < m.chip_count; ++i)
        volumes.push_back(player.volume(i));
    constexpr const char* modes[]{"default", "absolute", "relative", "absolute+relative"};
    if (json)
        cout << "{\"playable\":false,\"version\":\"";
    else
        cout << "VGM ";
    cout << std::hex << (m.version >> 8) << '.' << ((m.version >> 4) & 15) << (m.version & 15) << std::dec;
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
                     << (ssg_only ? "SSG-only (main muted)" : adjusted ? "50% of main" : "unchanged") << '\n';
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
int fail(vgm_player_diagnostic d) {
    std::cerr << d.message;
    if (d.has_chip)
        std::cerr << " " << names[d.key.chip] << ":" << d.key.instance;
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
} // namespace
int main(int argc, char** argv) try {
    auto usage = [] {
        std::cerr
            << "usage: vgmplay --version\n"
               "       vgmplay info <file> [--json] [--strict]\n"
               "  Compatibility mode is the default. Use --strict for strict mode.\n"
               "  cores [--chip name] [--json] [--plugin absolute-path]\n"
               "  plugin inspect <trusted-absolute-path> [--json] (executes native code)\n"
#ifdef VGM_ENABLE_AUDIO
               "  play <file> [same options as render below, except -o and --format]\n"
#endif
               "  render <file> -o <wav> [--rate hz] [--format s16|f32] [--loops count|infinite]\n"
               "    [--strict] [--limit seconds] [--fade seconds] [--core chip[:instance]=id] [--plugin "
               "absolute-path]\n"
               "    [--custom-opll-melody file | --custom-vrc7-melody file]\n"
               "    [--opll-bank file]\n"
               "    [--opll-rhythm file] [--opll-melody file] [--vrc7-melody file] [--opna-rhythm file] [--opna-crc32 hex]\n"
               "    [--opl4-rom file] [--opl4-crc32 hex]\n"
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
    bool json = false, volume_set = false;
    Player player;
    uint32_t mode = VGM_PLAYER_COMPAT;
    auto options = player.options();
    uint32_t format = VGM_PLAYER_S16;
    std::optional<unsigned> filter;
    uint32_t custom = VGM_PLAYER_NO_BANK;
    std::filesystem::path output, rhythm, opl4_path, drums, combined, melody, vrc7_melody;
    std::optional<uint32_t> opl4_crc;
    std::vector<std::filesystem::path> plugins;
    if (inspect)
        plugins.emplace_back(argv[3]);
    for (int i = cores ? 2 : inspect ? 4 : 3; i < argc; i++) {
        std::string_view arg = argv[i];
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
            plugins.emplace_back(v);
        else if (arg == "--chip" && cores) {
            filter = chip_id(v);
            if (!filter)
                return usage();
        } else if (!render)
            return usage();
        else if ((arg == "--custom-opll-melody" || arg == "--custom-vrc7-melody") &&
                 !v.empty() && melody.empty() && vrc7_melody.empty()) {
            custom = arg == "--custom-opll-melody" ? VGM_PLAYER_YM2413 : VGM_PLAYER_VRC7;
            (custom == VGM_PLAYER_VRC7 ? vrc7_melody : melody) = v;
        } else if (!custom && arg == "--opll-melody" && !v.empty() && melody.empty())
            melody = v;
        else if (!custom && arg == "--vrc7-melody" && !v.empty() && vrc7_melody.empty())
            vrc7_melody = v;
        else if (arg == "--opll-bank" && !v.empty() && combined.empty())
            combined = v;
        else if (arg == "--opll-rhythm" && !v.empty() && drums.empty())
            drums = v;
        else if (arg == "--opna-rhythm" && !v.empty() && rhythm.empty())
            rhythm = v;
        else if (arg == "--opl4-rom" && !v.empty() && opl4_path.empty())
            opl4_path = v;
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
            output = v;
        else if (!play && arg == "--format") {
            if (v == "f32")
                format = VGM_PLAYER_F32;
            else if (v != "s16")
                return usage();
        } else if (arg == "--rate") {
            if (!number(v, options.rate))
                return usage();
        } else if (arg == "--volume" && !volume_set) {
            if (!number(v, options.master_gain) || options.master_gain < 0)
                return usage();
            volume_set = true;
        } else if (arg == "--fade") {
            if (!number(v, options.fade_seconds))
                return usage();
        } else if (arg == "--limit") {
            double seconds{};
            if (!number(v, seconds) || seconds * 44100 < 1 || seconds * 44100 >= double(UINT64_MAX))
                return usage();
            options.limit_ticks = uint64_t(seconds * 44100);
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
                player.choose({*id, index}, argv[i] + eq + 1);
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
            std::cerr << "Loading this plugin executes native code: " << path << '\n';
            auto utf8 = path.u8string();
            player.load(reinterpret_cast<const char*>(utf8.c_str()));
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
    std::ifstream in(argv[2], std::ios::binary | std::ios::ate);
    if (!in)
        return error(4, "cannot open input");
    std::streamoff n = in.tellg();
    if (n < 0)
        return error(4, "cannot measure input");
    if (uint64_t(n) > player.limits().input)
        return error(2, "input limit");
    std::vector<uint8_t> data(static_cast<size_t>(n));
    if (!in.seekg(0).read(reinterpret_cast<char*>(data.data()), n))
        return error(4, "cannot read input");
    try {
        player.probe(data, mode);
        if (info) {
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
    if (custom && custom != fm)
        return error(2, "custom melody does not match the requested chip");
    const bool vrc7 = fm == VGM_PLAYER_VRC7;
    std::vector<uint8_t> bytes, rom_bytes;
    auto& bank_path = vrc7 ? vrc7_melody : melody;
    if (!combined.empty()) {
        if (fm != VGM_PLAYER_YM2413 || !melody.empty() || !vrc7_melody.empty() || !drums.empty())
            return error(2, "--opll-bank requires YM2413 and excludes separate melody and rhythm options");
        std::ifstream bank(combined, std::ios::binary);
        if (!bank)
            return error(4, "cannot open YM2413 bank");
        bytes.resize(144);
        if (!bank.read(reinterpret_cast<char*>(bytes.data()), 144) ||
            bank.peek() != std::char_traits<char>::eof() || bank.bad())
            return error(2, "expected 144-byte YM2413 bank");
        options.opll_bank = {bytes.data(), bytes.size()};
    } else if (fm != VGM_PLAYER_NO_BANK && !bank_path.empty()) {
        std::ifstream bank(bank_path, std::ios::binary | std::ios::ate);
        bytes.resize(120);
        const auto size = bank.tellg();
        if (size != 120 || !bank.seekg(0).read(reinterpret_cast<char*>(bytes.data()), 120)) {
            std::cerr << "missing or invalid " << (vrc7 ? "VRC7" : "YM2413") << " melody file " << bank_path
                      << " (expected 120 bytes; specify "
                      << (vrc7 ? "--vrc7-melody or --custom-vrc7-melody" : "--opll-melody or --custom-opll-melody")
                      << ")\n";
            return size >= 0 && size != 120 ? 2 : 4;
        }
        auto& melody_data = vrc7 ? options.vrc7_melody : options.opll_melody;
        melody_data = vgm_player_bytes{bytes.data(), bytes.size()};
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
    if (options.loop_mode == VGM_PLAYER_UNBOUNDED && !options.limit_ticks) {
        std::cerr << "invalid output rate, fade or unbounded loop\n";
        return 2;
    }
    auto report = [&] {
        while (reported < player.warning_count())
            fail(player.warning(reported++));
    };
    try {
        options.melody_mode = custom ? 1 : 0;
        if (opl4_bytes.empty())
            player.open(options);
        else
            player.open(options, opl4_bytes, opl4_crc);
    } catch (const PlayerError& e) {
        report();
        auto d = e.diagnostic();
        if (d.has_chip && d.key.chip == VGM_CHIP_YM2413 && (!combined.empty() || !bank_path.empty()))
            std::cerr << (vrc7 ? "VRC7" : "OPLL") << " bank file " << (combined.empty() ? bank_path : combined) << '\n';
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
    if (std::filesystem::equivalent(argv[2], output, ec))
        return error(4, "output would overwrite input");
    for (auto& path : plugins)
        if (std::filesystem::equivalent(path, output, ec))
            return error(4, "output would overwrite plugin");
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
} catch (const vgm::PlayerError& e) {
    return fail(e.diagnostic());
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 4;
}
