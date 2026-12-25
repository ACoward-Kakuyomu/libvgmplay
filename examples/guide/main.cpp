// SPDX-License-Identifier: MIT
#include "chip_names.hpp"
#include <vgm/player.hpp>
#include "playback.hpp"
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
using vgm::Player;

Bytes read_file(const fs::path& path, uint64_t limit) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff length = in.tellg();
    if (length <= 0 || uint64_t(length) > limit)
        throw std::runtime_error("missing, empty or oversized input: " + path.string());
    Bytes data(static_cast<size_t>(length));
    if (!in.seekg(0).read(reinterpret_cast<char*>(data.data()), length))
        throw std::runtime_error("input read failed");
    return data;
}

std::ofstream output(const fs::path& path) {
    if (fs::exists(path) || fs::is_symlink(path))
        throw std::runtime_error("choose a new output file");
    std::ofstream out(path, std::ios::binary);
    if (!out)
        throw std::runtime_error("cannot create output");
    return out;
}

// A one-second SN76489 loop, four quarter-second notes. No external assets.
void tone(const fs::path& path) {
    Bytes data(64);
    auto put = [&](size_t at, uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            data[at + i] = uint8_t(value >> (8 * i));
    };
    put(0, 0x206d6756);
    put(8, 0x150);
    put(12, 3579545);
    put(24, 44100);
    put(28, 64 - 28);
    put(32, 44100);
    put(40, 0x100009);
    put(52, 64 - 52);
    for (unsigned period : {428u, 339u, 285u, 214u}) {
        data.insert(data.end(), {0x50, uint8_t(0x80 | (period & 15)), 0x50, uint8_t(period >> 4),
                                 0x50, 0x96, 0x61, 0x11, 0x2b});
    }
    data.push_back(0x66);
    put(4, uint32_t(data.size() - 4));
    auto out = output(path);
    out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    out.close();
    if (!out)
        throw std::runtime_error("tone write failed");
}

vgm_status VGM_CALL write_bytes(void* user, const uint8_t* data, uint64_t size) noexcept {
    auto& out = *static_cast<std::ofstream*>(user);
    try {
        out.write(reinterpret_cast<const char*>(data), std::streamsize(size));
        return out ? VGM_OK : VGM_SINK_ERROR;
    } catch (...) {
        return VGM_SINK_ERROR;
    }
}

// An automated device substitute. See device.cpp for real callbacks and keyboard input.
struct DemoDevice {
    vgm::cli::Queue* queue{};
    uint64_t generation{};
    unsigned step{};
    std::array<float, 512> first{};

    vgm::cli::Status start(vgm::cli::Queue& q, uint32_t) {
        queue = &q;
        generation = q.generation;
        return {};
    }
    vgm::cli::Status stop() {
        queue = nullptr;
        return {};
    }
    char poll() {
        if (!queue) {
            std::cout << "resume\n";
            return 'p';
        }
        std::array<float, 512> block{};
        queue->read(block, generation);
        if (step == 0) {
            first = block;
            ++step;
            std::cout << "pause\n";
            return 'p';
        }
        if (step == 1) {
            ++step;
            std::cout << "rewind\n";
            return 'r';
        }
        if (step == 2) {
            ++step;
            if (block != first)
                throw std::runtime_error("rewind mismatch");
        }
        return 0;
    }
};

struct Events {
    uint64_t writes{}, replay{}, stream{};
    uint32_t address{}, value{};
};
void VGM_CALL observe(void* user, const vgm_player_event* e) noexcept {
    auto& events = *static_cast<Events*>(user);
    if (!e->write && !e->memory)
        events = {};
    if (!e->write)
        return;
    ++events.writes;
    events.replay += e->replay;
    events.stream += e->stream;
    events.address = e->write->address;
    events.value = e->write->value;
}

void monitor(Player& p, uint64_t frame, Events& events) {
    auto track_info = p.track(0);
    auto key = track_info.key;
    std::cout << guide::chip_name(key.chip, track_info.core.variant) << " #" << key.instance << '\n';
    p.observe(observe, &events);
    if (frame)
        p.seek(frame);
    std::vector<uint32_t> state_ids;
    std::optional<uint32_t> mutable_voice;
    try {
        auto count = p.voice_count(key);
        std::cout << "voices " << count << '\n';
        for (uint32_t i = 0; i < count; ++i) {
            auto voice = p.voice(key, i);
            std::cout << voice.name << " id " << voice.id << '\n';
            if (voice.capabilities & VGM_VOICE_INFO_STATE)
                state_ids.push_back(voice.id);
            if (voice.capabilities & VGM_VOICE_INFO_MUTE) {
                if (!mutable_voice && !voice.mute)
                    mutable_voice = voice.id;
            }
        }
    } catch (const vgm::PlayerError& e) {
        if (e.diagnostic().status != VGM_UNSUPPORTED)
            throw;
        std::cout << "Voice unavailable: " << e.what() << '\n';
    }

    // Voice Peak can be present even if the Voice extension is absent.
    struct Meter {
        uint32_t id;
        uint32_t valid{};
        std::array<float, VGM_MAX_CHANNELS> maximum{};
    };
    std::vector<Meter> meters;
    try {
        auto count = p.peak_count(key);
        for (uint32_t i = 0; i < count; ++i)
            meters.push_back({p.peak_info(key, i).voice_id});
        p.enable_peaks(key, true);
    } catch (const vgm::PlayerError& e) {
        if (e.diagnostic().status != VGM_UNSUPPORTED)
            throw;
        meters.clear();
        std::cout << "Voice Peak unavailable\n";
    }

    p.control(key, VGM_PLAYER_GAIN, 0.5);
    unsigned block = 0;
    std::array<float, 1024> master{}, track{};
    vgm_player_tap taps[]{{key, VGM_PLAYER_AFTER, track.data(), track.size() / 2}};
    float peak = 0;
    while (auto n = p.pull(master, taps)) {
        ++block;
        for (auto& meter : meters) {
            auto window = p.voice_peak(key, meter.id);
            if (window.state != VGM_PEAK_VALID)
                continue;
            meter.valid |= window.valid_mask;
            for (unsigned b = 0; b < VGM_MAX_CHANNELS; ++b)
                if (window.valid_mask & (1u << b))
                    meter.maximum[b] = std::max(meter.maximum[b], window.peak[b]);
        }
        if (!meters.empty())
            p.clear_peaks(key); // One native interval for all voices, including lookahead.
        // Sample after the first pull so the initial register writes have run.
        if (block == 1) {
            for (auto id : state_ids) {
                auto state = p.voice_state(key, id);
                if (!(state.valid_fields & VGM_VOICE_FREQUENCY) || state.frequency_hz <= 0)
                    continue;
                std::cout << "voice " << id << " at tick " << state.time.tick << ": "
                          << state.frequency_hz << " Hz, ";
                try {
                    auto note = p.pitch(state);
                    std::cout << note.name << note.octave << " (MIDI " << note.midi << ", "
                              << note.cents << " cents)\n";
                } catch (const vgm::PlayerError& e) {
                    if (e.diagnostic().status != VGM_OVERFLOW)
                        throw;
                    std::cout << "outside MIDI range\n";
                }
            }
        }
        if (block == 1 || block == 3)
            p.control(key, VGM_PLAYER_MUTE, block == 1);
        if (mutable_voice && (block == 5 || block == 7))
            p.voice_control(key, *mutable_voice, VGM_PLAYER_MUTE, block == 5);
        for (size_t i = 0; i < n * 2; ++i)
            peak = std::max(peak, std::abs(track[i]));
    }
    for (const auto& meter : meters) {
        if (!meter.valid)
            std::cout << "voice peak " << meter.id << " unavailable\n";
        for (unsigned b = 0; b < VGM_MAX_CHANNELS; ++b)
            if (meter.valid & (1u << b))
                std::cout << "voice peak " << meter.id << " bus " << b << " = " << meter.maximum[b] << '\n';
    }
    std::cout << "track peak " << peak << ", writes " << events.writes << ", replay "
              << events.replay << ", stream " << events.stream << ", last address "
              << events.address << ", value " << events.value << '\n';
    p.observe(nullptr, nullptr);
}

uint64_t number(std::string_view text) {
    uint64_t n{};
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, n);
    if (result.ec != std::errc{} || result.ptr != end)
        throw std::runtime_error("expected an unsigned integer");
    return n;
}

int main(int argc, char** argv) try {
    std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "names" && argc == 2) {
        static_assert(guide::chip_name(0xffff, 0) == "Unknown");
        static_assert(guide::chip_name(VGM_CHIP_YM2413, 2) == "Unknown");
        static_assert(guide::chip_name(VGM_CHIP_SN76489, 1) == "SN76496");
        static_assert(guide::chip_name(VGM_CHIP_MSM5205, 1) == "MSM6585");
        Player catalog;
        catalog.add_standard();
        for (uint64_t i = 0; i < catalog.core_count(); ++i) {
            auto c = catalog.core(i);
            std::cout << c.chip << ' ' << c.variant << ' ' << guide::chip_name(c.chip, c.variant)
                      << " (" << c.id << ")\n";
        }
        return 0;
    }
    if (mode == "tone" && argc == 3) {
        tone(argv[2]);
        return 0;
    }
    if ((mode != "wav" && mode != "monitor" && mode != "transport") || argc < (mode == "wav" ? 4 : 3))
        throw std::runtime_error("guide names | tone FILE | wav INPUT OUTPUT | monitor INPUT | transport INPUT");

    Events events;
    Player player;
    auto options = player.options();
    fs::path instruments, rhythm;
    uint64_t frame = 0;
    bool strict = false;
    for (int i = mode == "wav" ? 4 : 3; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--strict") {
            strict = true;
            continue;
        }
        if (++i == argc)
            throw std::runtime_error("missing option value");
        if (arg == "--loops") {
            options.loop_mode = VGM_PLAYER_REPEAT;
            options.repeats = number(argv[i]);
        } else if (arg == "--seek" && mode != "transport")
            frame = number(argv[i]);
        else if (arg == "--instruments")
            instruments = argv[i];
        else if (arg == "--rhythm")
            rhythm = argv[i];
        else
            throw std::runtime_error("unknown option");
    }

    player.probe(read_file(argv[2], player.limits().input),
                 strict ? VGM_PLAYER_STRICT : VGM_PLAYER_COMPAT);
    uint64_t reported = 0;
    auto warnings = [&] {
        while (reported < player.warning_count()) {
            auto w = player.warning(reported++);
            std::cerr << "warning: " << w.message << '\n';
        }
    };
    warnings();
    player.add_standard();
    Bytes melody, rom;
    auto bank = player.required_bank();
    if (bank != VGM_PLAYER_NO_BANK && !instruments.empty()) {
        bool vrc7 = bank == VGM_PLAYER_VRC7;
        melody = read_file(instruments / (vrc7 ? "vrc7-melody.bin" : "ym2413-melody.bin"), 120);
        auto& dest = vrc7 ? options.vrc7_melody : options.opll_melody;
        dest = vgm_player_bytes{melody.data(), melody.size()};
    }
    if (!rhythm.empty()) {
        rom = read_file(rhythm, 8192);
        options.opna_rhythm = {rom.data(), rom.size()};
    }
    try {
        player.open(options);
    } catch (const vgm::PlayerError&) {
        warnings();
        throw;
    }
    warnings();
    if (!player.position().track_count && mode == "monitor")
        throw std::runtime_error("no playable tracks");

    if (mode == "wav") {
        if (frame)
            player.seek(frame);
        auto out = output(argv[3]);
        player.write_wav(VGM_PLAYER_F32, write_bytes, &out);
        out.close();
        if (!out)
            throw std::runtime_error("WAV close failed");
    } else if (mode == "monitor") {
        monitor(player, frame, events);
    } else {
        vgm::cli::Source source{player, player.position()};
        vgm::cli::Queue queue(source.frames());
        DemoDevice device;
        if (auto err = vgm::cli::run(source, queue, device))
            throw std::runtime_error(err->message);
        std::cout << "consumed " << queue.played.load() << ", underruns " << queue.underflows.load() << '\n';
    }
    warnings();
    std::cout << "position " << player.position().frame << " frames\n";
    return 0;
} catch (const vgm::PlayerError& e) {
    auto d = e.diagnostic();
    std::cerr << "status " << d.status << " " << e.what();
    if (d.has_source)
        std::cerr << " at offset " << d.offset;
    if (d.has_chip)
        std::cerr << " chip " << d.key.chip << " instance " << d.key.instance;
    std::cerr << '\n';
    return 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
