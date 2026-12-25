// SPDX-License-Identifier: MIT
// One cache entry per sample and playback scope. No ABI object dumps or borrowed pointers.
#include <vgm/player.hpp>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <vector>

using Definition = vgm_player_pcm_definition;
struct Entry {
    std::optional<Definition> analysis; // Present even when has_pitch == 0.
    std::optional<double> manual_hz;    // At the demo's reference rate of 16000.
};

std::string identity(const vgm_player_sample_key& k, const vgm_pcm_voice_state_v1& s) {
    std::ostringstream id;
    id << "pcm-v1 " << k.schema << ' ' << k.format << ' ' << k.decoder_version << ' '
       << k.sample_count << ' ' << s.start - s.origin << ' ';
    if (s.valid_fields & VGM_PCM_LOOP)
        id << s.loop - s.origin;
    else
        id << '-';
    id << ' ' << std::hex << std::setfill('0');
    for (auto byte : k.sha256)
        id << std::setw(2) << unsigned(byte);
    return id.str();
}

void save(const std::filesystem::path& path, const Entry& e, const vgm_pcm_voice_state_v1& s) {
    const auto& d = e.analysis.value();
    std::ofstream out(path);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << std::setprecision(std::numeric_limits<double>::max_digits10)
        << identity(d.key, s) << '\n' << d.source << ' ' << d.analysis_version << ' '
        << d.analysis_offset << ' ' << d.analysis_count << ' ' << d.has_pitch << ' '
        << d.cycles_per_sample << ' ' << d.has_periodicity << ' ' << d.periodicity << '\n'
        << e.manual_hz.value_or(0) << '\n';
    out.close();
}

Entry load(const std::filesystem::path& path, const vgm::Player& p,
           const vgm_player_sample_key& key, const vgm_pcm_voice_state_v1& s) {
    std::ifstream in(path);
    std::string id;
    if (!std::getline(in, id))
        throw std::runtime_error("Cannot read entry");
    if (id != identity(key, s))
        return {};
    Definition d{};
    d.struct_size = sizeof(d);
    d.key = key;
    d.start = s.start - s.origin;
    d.has_loop = (s.valid_fields & VGM_PCM_LOOP) != 0;
    d.loop = d.has_loop ? s.loop - s.origin : 0;
    double manual{};
    if (!(in >> d.source >> d.analysis_version >> d.analysis_offset >> d.analysis_count
             >> d.has_pitch >> d.cycles_per_sample >> d.has_periodicity >> d.periodicity >> manual)
        || d.source != VGM_PCM_AUTOCORRELATION || manual < 0)
        throw std::runtime_error("Invalid entry");
    Entry e;
    if (manual > 0)
        e.manual_hz = manual;
    if (d.analysis_version == 1) {
        p.resolve_pcm(key, s, d); // Validate version, window and values before reuse.
        e.analysis = d;
    }
    return e;
}

int main(int argc, char** argv) try {
    if (argc != 2 || !std::filesystem::create_directory(argv[1]))
        throw std::runtime_error("Supply a new output directory");
    const std::filesystem::path dir(argv[1]);
    vgm::Player player;
    // Synthetic decoded copy. In a player use the complete ticket and copy_samples.
    vgm_pcm_voice_state_v1 s{};
    s.struct_size = sizeof(s);
    s.format = VGM_PCM_SIGNED_8;
    s.valid_fields = VGM_PCM_START | VGM_PCM_END | VGM_PCM_COMPLETE | VGM_PCM_RANGE | VGM_PCM_SPEED;
    s.length = s.end = 320;
    s.speed = 16000;
    for (bool silent : {false, true}) {
        std::vector<int16_t> x(s.length);
        if (!silent)
            for (size_t i = 0; i < x.size(); ++i)
                x[i] = int16_t(256 * (i % 40));
        auto key = player.identify_copy(s.format, x);
        auto path = dir / (silent ? "silent.txt" : "tone.txt");
        Entry entry;
        unsigned analyses = 0;
        auto analyze = [&] {
            ++analyses;
            entry.analysis = player.analyze_pcm(s, x);
        };
        auto choose = [&](const Definition* trusted = nullptr) {
            if (entry.manual_hz)
                return player.define_reference(key, s, *entry.manual_hz, 16000);
            if (trusted)
                return *trusted;
            if (!entry.analysis)
                analyze();
            return *entry.analysis;
        };
        auto first = player.resolve_pcm(key, s, choose());
        save(path, entry, s);
        entry = load(path, player, key, s);
        auto reused = player.resolve_pcm(key, s, choose());
        if (analyses != 1 || first.frequency_hz != reused.frequency_hz || bool(reused.has_frequency) == silent)
            throw std::runtime_error("Unexpected reuse result");
        if (silent) {
            std::cout << "unknown, analyses " << analyses << '\n';
            continue;
        }
        auto trusted = player.define_cycles(key, s, .03);
        trusted.has_confidence = 1;
        trusted.confidence = .75;
        auto external = player.resolve_pcm(key, s, choose(&trusted));
        entry.manual_hz = 440;
        save(path, entry, s);
        entry = load(path, player, key, s);
        analyze(); // Explicit refresh must not overwrite the correction.
        auto corrected = player.resolve_pcm(key, s, choose(&trusted));
        if (analyses != 2 || external.frequency_hz != 480 || corrected.frequency_hz != 440)
            throw std::runtime_error("Wrong source priority");
        std::cout << "reused " << reused.frequency_hz << " external " << external.frequency_hz
                  << " manual " << corrected.frequency_hz << " Hz\n";
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
