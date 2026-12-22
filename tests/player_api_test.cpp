// SPDX-License-Identifier: MIT
#include "vgm_fixture.hpp"
#include <vgm/player.hpp>
#include <vgm/render.hpp>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <cmath>
#include <set>
#include <string_view>

namespace vgm::test {
TEST(PlayerApi, NegotiationAndShortBuffers) {
    EXPECT_EQ(nullptr, vgm_get_player_api(2, 0));
    for (unsigned minor : {1u, 2u, 99u})
        EXPECT_EQ(nullptr, vgm_get_player_api(1, minor));
    auto* api = vgm_get_player_api(1, 0);
    ASSERT_NE(nullptr, api);
    EXPECT_EQ(api->struct_size, sizeof(*api));
    EXPECT_EQ(0u, api->minor);
    vgm_player* p{};
    ASSERT_EQ(VGM_OK, api->create(&p));
    vgm_player_options o{};
    o.struct_size = sizeof(o) - 1;
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->defaults(nullptr, &o));
    EXPECT_EQ(VGM_OK, api->probe(p, {gzip.data(), gzip.size()}, VGM_PLAYER_STRICT, nullptr));
    vgm_player_info info{};
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->info(p, &info));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->open(p, &o));
    api->destroy(p);
    api->destroy(nullptr);
}
TEST(PlayerApi, FailedProbeAndBorrowedDiagnostics) {
    const PlayerError empty(vgm_player_diagnostic{});
    EXPECT_STREQ("", empty.what());
    EXPECT_STREQ("", empty.diagnostic().message);
    Player p;
    try {
        p.probe(file({0xff}));
        FAIL();
    } catch (const PlayerError& e) {
        EXPECT_EQ(64u, e.diagnostic().offset);
        p.probe(gzip);
        EXPECT_NE(0u, std::string(e.what()).size());
        EXPECT_EQ(1u, p.info().ticks);
    }
}
TEST(PlayerApi, DefaultCompatibilityAndExplicitStrict) {
    const auto reserved = file({0x32, 0, 0x62, 0x66});
    Player strict;
    EXPECT_THROW(strict.probe(reserved, VGM_PLAYER_STRICT), PlayerError);
    Player p;
    p.probe(reserved);
    ASSERT_GT(p.warning_count(), 0u);
    EXPECT_EQ(0u, p.info().chip_count);
    p.open();
    EXPECT_EQ(0u, p.position().track_count);
    EXPECT_EQ(800u, p.position().total_frames);
}
TEST(PlayerApi, AllSkippedFailsBeforePlayback) {
    auto score = file({0x50, 0x90, 0x62, 0x66});
    put(score, 12, 3579545);
    put(score, 40, 0x100009);
    Player p; // No cores registered.
    p.probe(score);
    ASSERT_EQ(1u, p.info().chip_count);
    auto before = p.warning_count();
    try {
        p.open();
        FAIL();
    } catch (const PlayerError& e) {
        EXPECT_EQ(VGM_UNSUPPORTED, e.diagnostic().status);
        EXPECT_NE(std::string_view::npos, std::string_view(e.what()).find("no playable tracks"));
    }
    ASSERT_GT(p.warning_count(), before);
    EXPECT_TRUE(p.warning(before).has_chip);
    EXPECT_THROW(p.position(), PlayerError);
    auto count = p.warning_count();
    EXPECT_THROW(p.open(), PlayerError);
    EXPECT_EQ(count, p.warning_count());
    p.add_standard();
    if (p.core_count()) {
        for (uint64_t i = 0; i < p.core_count(); ++i)
            if (std::string_view(p.core(i).id) == "emu76489") {
                p.open();
                EXPECT_EQ(1u, p.position().track_count);
                EXPECT_EQ(before, p.warning_count());
                break;
            }
    }
}
#ifdef TEST_CORE_VERSIONS
TEST(PlayerApi, StandardImplementationVersions) {
    constexpr struct {
        unsigned chip;
        const char* id;
        uint64_t caps;
        const char* revision;
        const char* version;
    } rows[]{
#include "matrix.inc"
    };
    static_assert(std::size(rows) == 51);
    Player catalog;
    catalog.add_standard();
    std::set<std::string_view> found;
    for (uint64_t i = 0; i < catalog.core_count(); ++i) {
        auto c = catalog.core(i);
        SCOPED_TRACE(c.id);
        auto row = std::find_if(std::begin(rows), std::end(rows),
                                [&](auto& r) { return std::string_view(c.id) == r.id; });
        ASSERT_NE(row, std::end(rows));
        EXPECT_EQ(row->chip, c.chip);
        EXPECT_STREQ(row->version, c.version);
        EXPECT_STREQ(row->revision, c.revision);
        found.insert(c.id);
    }
    EXPECT_EQ(found.size(), std::size(rows));

    constexpr struct {
        const char* id;
        unsigned offset, clock;
        uint8_t command;
    } tracks[]{
        {"ymfm.opll", 0x10, 3579545, 0x51}, {"ymfm.opn2", 0x2c, 7670454, 0x52},
        {"ymfm.opm", 0x30, 3579545, 0x54},  {"ymfm.opn", 0x44, 4000000, 0x55},
        {"ymfm.opna", 0x48, 7987200, 0x56}, {"ymfm.opnb", 0x4c, 8000000, 0x58},
        {"ymfm.opnb-b", 0x4c, 8000000 | 0x80000000u, 0x58},
        {"ymfm.opl2", 0x50, 3579545, 0x5a}, {"ymfm.opl", 0x54, 3579545, 0x5b},
        {"ymfm.y8950", 0x58, 3579545, 0x5c}, {"ymfm.opl3", 0x5c, 14318180, 0x5e},
        {"ymfm.opl4", 0x60, 33868800, 0xd0},
    };
    for (auto& t : tracks) {
        SCOPED_TRACE(t.id);
        auto bytes = file({t.command, 0, 0, 0x62, 0x66}, 0x171, 128);
        if (t.command == 0xd0)
            bytes = file({0xd0, 0, 0, 0, 0x62, 0x66}, 0x171, 128);
        put(bytes, t.offset, t.clock);
        put(bytes, 24, 735);
        Player p;
        p.add_standard();
        p.probe(bytes);
        p.choose(p.chip(0).key, t.id);
        p.open();
        auto c = p.track(0).core;
        EXPECT_STREQ(t.id, c.id);
        auto row = std::find_if(std::begin(rows), std::end(rows),
                                [&](auto& r) { return std::string_view(t.id) == r.id; });
        ASSERT_NE(row, std::end(rows));
        EXPECT_STREQ(row->version, c.version);
        EXPECT_STREQ(row->revision, c.revision);
    }
}
#endif
#ifdef VGM_CORE_EMU76489
TEST(PlayerApi, RatesBlocksAndUnboundedLoop) {
    auto bytes = file({0x50, 0x85, 0x50, 0x14, 0x50, 0x90, 0x62, 0x66}, 0x150);
    put(bytes, 12, 3579545);
    put(bytes, 24, 735);
    put(bytes, 28, 64 - 28);
    put(bytes, 32, 735);
    put(bytes, 40, 0x100009);
    for (auto rate : {44100u, 48000u, 96000u}) {
        SCOPED_TRACE(rate);
        Player finite, live;
        for (Player* p : {&finite, &live}) {
            p->probe(bytes);
            p->add_standard();
            auto opts = p->options();
            opts.loop_mode = p == &finite ? VGM_PLAYER_REPEAT : VGM_PLAYER_UNBOUNDED;
            opts.rate = rate;
            opts.repeats = 3;
            p->open(opts);
        }
        EXPECT_EQ(finite.position().total_frames, rate / 15);
        EXPECT_FALSE(live.position().has_total);
        EXPECT_EQ(live.position().total_frames, UINT64_MAX);
        // Compare the first two passes, away from the finite SRC tail.
        std::vector<float> expected(2 * (rate / 30)), actual(expected.size());
        ASSERT_EQ(finite.pull(expected), rate / 30);
        for (auto left = std::span(actual); !left.empty();) {
            auto block = left.first(std::min<size_t>(left.size(), 74));
            ASSERT_EQ(live.pull(block), block.size() / 2);
            left = left.subspan(block.size());
        }
        EXPECT_EQ(expected, actual);
        EXPECT_EQ(live.position().frame, rate / 30);
        EXPECT_THROW(finite.seek(UINT64_MAX), PlayerError);
        EXPECT_EQ(finite.position().frame, rate / 30);
    }
}
TEST(PlayerApi, CompareEngineSeekTapsVoicesAndFailure) {
    auto bytes = file({0x50, 0x85, 0x50, 0x14, 0x50, 0x90, 0x62, 0x66}, 0x150);
    put(bytes, 12, 3579545);
    put(bytes, 24, 735);
    put(bytes, 40, 0x100009);
    auto song = std::get<Song>(probe(bytes));
    Registry registry;
    ASSERT_FALSE(registry.add_standard());
    auto r = std::get<Renderer>(Renderer::open(song, registry));
    std::vector<float> ref(1600), pcm(1600), tap(1600);
    ASSERT_EQ(800u, std::get<size_t>(r.pull(ref)));
    Player p;
    p.add_standard();
    p.probe(bytes);
    bytes.clear();
    auto key = p.chip(0).key;
    p.choose(key, "emu76489");
    p.open();
    EXPECT_STREQ("emu76489", p.track(0).core.id);
    EXPECT_EQ(800u, p.position().total_frames);
    unsigned writes{};
    p.observe([](void* ctx, const vgm_player_event* e) {
        if (e->write)
            ++*static_cast<unsigned*>(ctx);
    }, &writes);
    vgm_player_tap taps[]{{key, VGM_PLAYER_AFTER, tap.data(), 800}};
    EXPECT_THROW(p.pull(tap, taps), PlayerError);
    EXPECT_EQ(p.position().frame, 0u);
    ASSERT_EQ(800u, p.pull(pcm, taps));
    EXPECT_EQ(ref, pcm);
    EXPECT_EQ(ref, tap);
    EXPECT_EQ(3u, writes);
    p.seek(100);
    EXPECT_EQ(700u, p.pull(pcm));
    EXPECT_TRUE(std::equal(ref.begin() + 200, ref.end(), pcm.begin()));
    ASSERT_GT(p.voice_count(key), 0u);
    auto voice = p.voice(key, 0);
    EXPECT_EQ(p.voice_state(key, voice.id).struct_size, sizeof(vgm_voice_state_v1));
    for (bool control : {false, true}) {
        try {
            if (control)
                p.voice_control(key, UINT32_MAX, VGM_PLAYER_MUTE, true);
            else
                (void)p.voice_state(key, UINT32_MAX);
            FAIL();
        } catch (const PlayerError& e) {
            EXPECT_EQ(VGM_INVALID_ARGUMENT, e.diagnostic().status);
        }
    }
    p.voice_control(key, voice.id, VGM_PLAYER_MUTE, true);
    EXPECT_TRUE(p.voice(key, 0).mute);
    p.control(key, VGM_PLAYER_SOLO, 1);
    EXPECT_TRUE(p.track(0).solo);
    p.seek(0);
    try {
        p.write_wav(VGM_PLAYER_F32, [](void*, const uint8_t*, uint64_t) -> vgm_status {
            return VGM_SINK_ERROR;
        }, nullptr);
        FAIL();
    } catch (const PlayerError& e) {
        EXPECT_EQ(VGM_SINK_ERROR, e.diagnostic().status);
    }
}
#endif
#ifdef TEST_ORIGINAL_BANKS
class OriginalOpll : public testing::TestWithParam<unsigned> {};
TEST_P(OriginalOpll, AllPresetsBlockSizeAndSeek) {
    const auto rate = GetParam();
    auto load = [](const char* name) {
        std::ifstream f(std::string(ORIGINAL_OPLL_DIR "/") + name, std::ios::binary);
        return Bytes(std::istreambuf_iterator<char>(f), {});
    };
    const auto bank = load("ym2413.bin");
    const auto drums = load("ym2413-rhythm.bin");
    ASSERT_EQ(bank.size(), 144u);
    ASSERT_EQ(drums.size(), 24u);
    ASSERT_TRUE(std::equal(drums.begin(), drums.end(), bank.begin() + 120));
    for (auto [id, vrc] : {std::pair{"emu2413", false}, {"ymfm.opll", false}, {"emu2413", true}}) {
        SCOPED_TRACE(id);
        const auto melody = load(vrc ? "vrc7-melody.bin" : "ym2413-melody.bin");
        ASSERT_EQ(melody.size(), 120u);
        if (!vrc)
            ASSERT_TRUE(std::equal(melody.begin(), melody.end(), bank.begin()));
        Bytes ops;
        auto reg = [&](uint8_t addr, uint8_t value) { ops.insert(ops.end(), {0x51, addr, value}); };
        for (int n = 1; n <= 15; ++n) {
            reg(48, uint8_t(n << 4));
            reg(16, 89);
            reg(32, 23);
            ops.insert(ops.end(), {0x62, 0x62});
            reg(32, 7);
            ops.push_back(0x62);
        }
        if (!vrc) {
            for (uint8_t ch = 6; ch <= 8; ++ch) {
                reg(uint8_t(16 + ch), 89);
                reg(uint8_t(32 + ch), 5);
            }
            for (unsigned mask : {16u, 8u, 4u, 2u, 1u, 31u}) {
                reg(14, uint8_t(32 | mask));
                ops.insert(ops.end(), {0x62, 0x62});
                reg(14, 32);
                ops.push_back(0x62);
            }
        }
        ops.push_back(0x66);
        auto song = file(ops);
        put(song, 16, 3579545u | (vrc ? 0x80000000u : 0u));
        const size_t frames = (vrc ? 15u : 21u) * (rate / 20);
        std::vector<float> reference;
        enum Supply { defaults, split, combined, melody_only, rhythm_only };
        for (auto mode : {defaults, split, combined, melody_only, rhythm_only}) {
            if (vrc && mode != defaults && mode != split)
                continue;
            SCOPED_TRACE(mode);
            Player p;
            p.probe(song);
            p.add_standard();
            p.choose({VGM_CHIP_YM2413, 0}, id);
            auto opt = p.options();
            opt.rate = rate;
            if (mode == combined) {
                opt.opll_bank = {bank.data(), bank.size()};
            } else if (mode == split || mode == melody_only) {
                opt.melody_mode = 1;
                auto& field = vrc ? opt.vrc7_melody : opt.opll_melody;
                field = vgm_player_bytes{melody.data(), melody.size()};
            }
            if ((!vrc && mode == split) || mode == rhythm_only)
                opt.opll_rhythm = {drums.data(), drums.size()};
            p.open(opt);
            ASSERT_EQ(p.position().total_frames, frames);
            for (size_t block : {127u, 512u}) {
                for (size_t start : {size_t(0), frames - 701}) {
                    p.seek(start);
                    std::vector<float> pcm(2 * (frames - start));
                    for (auto left = std::span(pcm); !left.empty();) {
                        auto dest = left.first(std::min(2 * block, left.size()));
                        ASSERT_EQ(p.pull(dest), dest.size() / 2);
                        left = left.subspan(dest.size());
                    }
                    if (reference.empty()) {
                        ASSERT_TRUE(std::ranges::any_of(pcm, [](float v) { return v != 0; }));
                        reference = pcm;
                    }
                    ASSERT_TRUE(std::equal(pcm.begin(), pcm.end(), reference.begin() + 2 * start));
                }
            }
        }
    }
}
INSTANTIATE_TEST_SUITE_P(PlayerApi, OriginalOpll, testing::Values(44100u, 48000u, 96000u));

#endif
} // namespace vgm::test
