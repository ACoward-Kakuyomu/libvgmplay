// SPDX-License-Identifier: MIT
#include "vgm_fixture.hpp"
#include <vgm/player.hpp>
#include <vgm/render.hpp>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <string_view>

namespace vgm::test {
TEST(PlayerApi, PcmIdentity) {
    const auto* api = vgm_get_player_api(1, 2);
    ASSERT_NE(nullptr, api);
    ASSERT_EQ(2u, api->minor);
    ASSERT_EQ(offsetof(vgm_player_api_v1, peaks), api->struct_size);
    const auto* previous = vgm_get_player_api(1, 3);
    ASSERT_NE(previous, nullptr);
    ASSERT_EQ(previous->struct_size, offsetof(vgm_player_api_v1, open_with_opl4_rom));
    ASSERT_NE(previous->peaks, nullptr);
    auto current = vgm_get_player_api(1, 4);
    ASSERT_NE(current, nullptr);
    ASSERT_NE(current->open_with_opl4_rom, nullptr);
    ASSERT_NE(nullptr, current);
    ASSERT_EQ(sizeof(*current), current->struct_size);
    ASSERT_NE(nullptr, current->peaks);
    EXPECT_NE(nullptr, current->peaks(1, 0));
    EXPECT_EQ(nullptr, current->peaks(1, 1));
    EXPECT_EQ(nullptr, current->peaks(2, 0));
    ASSERT_NE(nullptr, api->pcm);
    EXPECT_EQ(nullptr, api->pcm(2, 0));
    EXPECT_EQ(nullptr, api->pcm(1, 99));
    const auto* pcm = api->pcm(1, 0);
    ASSERT_NE(nullptr, pcm);
    ASSERT_EQ(1u, pcm->major);
    ASSERT_EQ(0u, pcm->minor);
    ASSERT_GE(pcm->struct_size, sizeof(*pcm));
    ASSERT_NE(nullptr, pcm->identify_copy);

    constexpr int16_t data[]{-32768, -1, 0, 1, 32767};
    vgm_player_sample_key key{};
    constexpr auto format = VGM_PCM_SIGNED_8;
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->identify_copy(format, data, 5, &key));
    key.struct_size = sizeof(key);
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->identify_copy(format, nullptr, 5, &key));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->identify_copy(format, data, 0, &key));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->identify_copy(0, data, 5, &key));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->identify_copy(format, data, 5, nullptr));
    EXPECT_EQ(VGM_OVERFLOW, pcm->identify_copy(format, data, UINT64_MAX, &key));
    ASSERT_EQ(VGM_OK, pcm->identify_copy(format, data, 5, &key));
    EXPECT_EQ(key.schema, 1u);
    EXPECT_EQ(key.format, uint32_t(format));
    EXPECT_EQ(key.sample_count, 5u);
    EXPECT_EQ(key.decoder_version, 1u);
    auto hex = [](const auto& k) {
        constexpr char digits[] = "0123456789abcdef";
        std::string s;
        for (auto b : k.sha256) {
            s += digits[b >> 4];
            s += digits[b & 15];
        }
        return s;
    };
    // Independent SHA-256 of 00 80 ff ff 00 00 01 00 ff 7f.
    EXPECT_EQ(hex(key), "556753b4da9b39610600e40b9673205bc62e4df0f649c9957c6282bd59ab42a0");
    Player p;
    const auto other = p.identify_copy(VGM_PCM_C140_COMPRESSED, data);
    EXPECT_EQ(hex(other), hex(key));
    EXPECT_NE(other.format, key.format);
    const int16_t silence[513]{};
    auto zeros = [&](size_t n) { return hex(p.identify_copy(format, {silence, n})); };
    EXPECT_EQ(zeros(28), "d4817aa5497628e7c77e6b606107042bbba3130888c5f47a375e6179be789fbb");
    EXPECT_EQ(zeros(32), "f5a5fd42d16a20302798ef6ed309979b43003d2320d9f0e8ea9831a92759fb4b");
    EXPECT_EQ(zeros(33), "efbb03b7a7f6fd3c29391d4d0281e1830a85caadd831c3f04716faca4107a42e");
    EXPECT_EQ(zeros(513), "0e1950d7d34c1a9789ba1666c1e1e754351b559a8030ca421c4af424dee463f2");
    EXPECT_THROW(p.identify_copy(format, {}), PlayerError);
}
TEST(PlayerApi, AnalyzedPcmPitch) {
    Player p;
    vgm_pcm_voice_state_v1 s{};
    s.struct_size = sizeof(s);
    s.format = VGM_PCM_SIGNED_8;
    s.valid_fields = VGM_PCM_RANGE | VGM_PCM_COMPLETE | VGM_PCM_START | VGM_PCM_END | VGM_PCM_SPEED | VGM_PCM_LOOP;
    s.start = s.origin = 100;
    s.loop = 300;
    s.length = 5000;
    s.end = s.origin + s.length;
    s.speed = 16000;
    std::vector<int16_t> x(5000);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = int16_t((i < 200 ? i % 16 : i % 40) * 256);
    const auto d = p.analyze_pcm(s, x);
    const auto key = p.identify_copy(s.format, x);
    ASSERT_EQ(d.source, VGM_PCM_AUTOCORRELATION);
    EXPECT_FALSE(d.has_confidence);
    ASSERT_TRUE(d.has_periodicity);
    EXPECT_DOUBLE_EQ(d.periodicity, 1.);
    auto forged = d;
    forged.has_confidence = 1;
    EXPECT_THROW(p.resolve_pcm(key, s, forged), PlayerError);
    forged = d;
    forged.periodicity = std::nan("");
    EXPECT_THROW(p.resolve_pcm(key, s, forged), PlayerError);
    EXPECT_EQ(d.analysis_version, 1u);
    EXPECT_EQ(d.analysis_offset, 200u);
    EXPECT_EQ(d.analysis_count, 4096u);
    ASSERT_EQ(d.has_pitch, 1u);
    EXPECT_NEAR(d.cycles_per_sample, .025, 1e-6);
    s.voice.valid_fields = VGM_VOICE_POSITION;
    for (unsigned position : {100u, 300u, 4395u, 4396u, 5099u}) {
        s.voice.sample_position = position;
        auto result = p.resolve_pcm(key, s, d);
        EXPECT_EQ(result.source, VGM_PCM_AUTOCORRELATION);
        ASSERT_TRUE(result.has_frequency);
        EXPECT_NEAR(result.frequency_hz, 400, .02);
        EXPECT_TRUE(result.has_note);
        EXPECT_EQ(result.note.midi, 67u);
    }
    auto bad = d;
    ++bad.analysis_offset;
    EXPECT_THROW(p.resolve_pcm(key, s, bad), PlayerError);
    bad = d;
    ++bad.analysis_version;
    EXPECT_THROW(p.resolve_pcm(key, s, bad), PlayerError);
    bad = d;
    --bad.analysis_count;
    EXPECT_THROW(p.resolve_pcm(key, s, bad), PlayerError);
    auto api = vgm_get_player_api(1, 2)->pcm(1, 0);
    auto out = d;
    EXPECT_EQ(api->analyze(&s, nullptr, s.length, &out), VGM_INVALID_ARGUMENT);
    EXPECT_EQ(api->analyze(&s, x.data(), 4096, &out), VGM_INVALID_ARGUMENT);
    --out.struct_size;
    EXPECT_EQ(api->analyze(&s, x.data(), x.size(), &out), VGM_INVALID_ARGUMENT);
    EXPECT_EQ(out.has_pitch, 1u);
    s.loop = s.end - 20;
    auto negative = p.analyze_pcm(s, x);
    EXPECT_EQ(negative.analysis_count, 20u);
    EXPECT_FALSE(negative.has_pitch);
    EXPECT_FALSE(negative.has_periodicity);
    EXPECT_FALSE(negative.has_confidence);
    auto unknown = p.resolve_pcm(key, s, negative);
    EXPECT_FALSE(unknown.has_frequency);
    EXPECT_FALSE(unknown.has_note);
    s.valid_fields &= ~unsigned(VGM_PCM_LOOP);
    std::ranges::fill(x, 0);
    auto silent = p.analyze_pcm(s, x);
    EXPECT_FALSE(silent.has_pitch);
    EXPECT_EQ(silent.analysis_offset, 0u);
    EXPECT_THROW(p.resolve_pcm(key, s, silent), PlayerError);
    s.valid_fields &= ~unsigned(VGM_PCM_COMPLETE);
    EXPECT_THROW(p.analyze_pcm(s, x), PlayerError);
}
TEST(PlayerApi, ExternalPcmPitch) {
    Player p;
    constexpr int16_t wave[]{0, 256, -256};
    auto key = p.identify_copy(VGM_PCM_SIGNED_8, wave);
    vgm_pcm_voice_state_v1 s{};
    s.struct_size = sizeof(s);
    s.format = key.format;
    s.valid_fields = VGM_PCM_RANGE | VGM_PCM_COMPLETE | VGM_PCM_START | VGM_PCM_END | VGM_PCM_SPEED | VGM_PCM_LOOP;
    s.length = s.end = 3;
    s.loop = 1;
    auto ref = p.define_reference(key, s, 440, 16000);
    auto cycles = p.define_cycles(key, s, 1. / 40);
    EXPECT_FALSE(cycles.has_confidence);
    EXPECT_FALSE(cycles.has_periodicity);
    s.speed = 16000;
    cycles.has_confidence = 1;
    for (double value : {0., .25, 1.}) {
        cycles.confidence = value;
        EXPECT_DOUBLE_EQ(p.resolve_pcm(key, s, cycles).frequency_hz, 400);
    }
    for (double bad : {-.1, 1.1, std::nan(""), std::numeric_limits<double>::infinity()}) {
        cycles.confidence = bad;
        EXPECT_THROW(p.resolve_pcm(key, s, cycles), PlayerError);
    }
    cycles.confidence = .5;
    auto invalidRef = ref;
    invalidRef.has_confidence = 1;
    EXPECT_THROW(p.resolve_pcm(key, s, invalidRef), PlayerError);
    s.start = s.origin = 100;
    s.loop = 101;
    s.end = 103;
    s.speed = 20000;
    auto result = p.resolve_pcm(key, s, cycles);
    EXPECT_DOUBLE_EQ(result.frequency_hz, 500);
    EXPECT_EQ(result.source, VGM_PCM_EXTERNAL_ANALYSIS);
    s.speed = 32000;
    result = p.resolve_pcm(key, s, ref);
    EXPECT_EQ(result.source, VGM_PCM_REFERENCE);
    EXPECT_DOUBLE_EQ(result.frequency_hz, 880);
    ASSERT_TRUE(result.has_note);
    EXPECT_EQ(result.note.midi, 81u);
    EXPECT_EQ(p.resolve_pcm(key, s, ref, 880).note.midi, 69u);
    s.speed = 1;
    result = p.resolve_pcm(key, s, ref);
    EXPECT_FALSE(result.has_note);
    EXPECT_DOUBLE_EQ(result.frequency_hz, .0275);
    s.speed = 16000;
    auto other = key;
    other.sha256[0] ^= 1;
    EXPECT_THROW(p.resolve_pcm(other, s, ref), PlayerError);
    ++s.start;
    EXPECT_THROW(p.resolve_pcm(key, s, ref), PlayerError);
    --s.start;
    ++s.loop;
    EXPECT_THROW(p.resolve_pcm(key, s, ref), PlayerError);
    s.valid_fields &= ~unsigned(VGM_PCM_LOOP);
    EXPECT_THROW(p.resolve_pcm(key, s, ref), PlayerError);
    auto once = p.define_cycles(key, s, .025);
    s.loop = 999;
    EXPECT_DOUBLE_EQ(p.resolve_pcm(key, s, once).frequency_hz, 400);
    for (double bad : {0., -1., std::nan(""), std::numeric_limits<double>::infinity()}) {
        EXPECT_THROW(p.define_reference(key, s, bad, 1), PlayerError);
        EXPECT_THROW(p.define_reference(key, s, 1, bad), PlayerError);
        EXPECT_THROW(p.define_cycles(key, s, bad), PlayerError);
        EXPECT_THROW(p.resolve_pcm(key, s, once, bad), PlayerError);
        s.speed = bad;
        EXPECT_THROW(p.resolve_pcm(key, s, once), PlayerError);
        s.speed = 16000;
    }
    auto* api = vgm_get_player_api(1, 2)->pcm(1, 0);
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->define_cycles(nullptr, &s, .025, &once));
    auto invalid = once;
    invalid.source = 0;
    EXPECT_THROW(p.resolve_pcm(key, s, invalid), PlayerError);
    invalid = once;
    invalid.cycles_per_sample = std::numeric_limits<double>::max();
    EXPECT_EQ(VGM_OVERFLOW, api->resolve(&key, &s, &invalid, 440, &result));
    invalid.struct_size--;
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->resolve(&key, &s, &invalid, 440, &result));
    result.struct_size--;
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->resolve(&key, &s, &once, 440, &result));
    result.struct_size++;
    EXPECT_EQ(VGM_UNSUPPORTED, api->resolve(&key, &s, &ref, 440, &result));
    EXPECT_DOUBLE_EQ(result.frequency_hz, .0275);
    s.valid_fields &= ~unsigned(VGM_PCM_COMPLETE);
    EXPECT_THROW(p.define_cycles(key, s, .025), PlayerError);
}
TEST(PlayerApi, RelativePcmPitch) {
    Player player;
    constexpr int16_t wave[]{256,-256};
    auto k = player.identify_copy(VGM_PCM_SIGNED_8, wave);
    EXPECT_DOUBLE_EQ(0., player.relative(k, 16000, k, 16000));
    EXPECT_DOUBLE_EQ(12., player.relative(k, 32000, k, 16000));
    EXPECT_DOUBLE_EQ(-12., player.relative(k, 8000, k, 16000));
    EXPECT_NEAR(3.863137138648348, player.relative(k, 20000, k, 16000), 1e-12);
    for (auto bad : {0., -1., std::numeric_limits<double>::infinity(), std::nan("")}) {
        EXPECT_THROW(player.relative(k, bad, k, 1), PlayerError);
        EXPECT_THROW(player.relative(k, 1, k, bad), PlayerError);
    }
    auto other = k;
    other.sha256[31] ^= 1;
    EXPECT_THROW(player.relative(k, 1, other, 1), PlayerError);
    other = k;
    ++other.decoder_version;
    EXPECT_THROW(player.relative(k, 1, other, 1), PlayerError);
    other = k;
    ++other.format;
    EXPECT_THROW(player.relative(k, 1, other, 1), PlayerError);
    auto* a = vgm_get_player_api(1, 2)->pcm(1, 0);
    double out{};
    EXPECT_EQ(VGM_INVALID_ARGUMENT, a->relative(&k, 1, nullptr, 1, &out));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, a->relative(&k, 1, &k, 1, nullptr));
}
TEST(PlayerApi, NegotiationAndShortBuffers) {
    EXPECT_EQ(nullptr, vgm_get_player_api(2, 0));
    for (unsigned minor : {5u, 99u})
        EXPECT_EQ(nullptr, vgm_get_player_api(1, minor));
    auto* api = vgm_get_player_api(1, 0);
    ASSERT_NE(nullptr, api);
    EXPECT_EQ(api->struct_size, offsetof(vgm_player_api_v1, volume));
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
TEST(PlayerApi, EqualTemperamentFromVoiceState) {
    Player player;
    vgm_voice_state_v1 s{};
    s.struct_size = sizeof(s);
    s.frequency_hz = 440;
    EXPECT_THROW(player.pitch(s), PlayerError);
    s.valid_fields = VGM_VOICE_FREQUENCY;
    auto a = player.pitch(s);
    EXPECT_EQ(a.midi, 69u);
    EXPECT_STREQ(a.name, "A");
    EXPECT_EQ(a.octave, 4);
    EXPECT_EQ(a.cents, 0.);
    s.frequency_hz = 442;
    EXPECT_GT(player.pitch(s).cents, 0.);
    EXPECT_EQ(player.pitch(s, 442).cents, 0.);
    s.frequency_hz = 261.6255653005986;
    EXPECT_NEAR(player.pitch(s).cents, 0., 1e-9);
    EXPECT_STREQ(player.pitch(s).name, "C");
    s.frequency_hz = 440 * std::exp2(1. / 24);
    auto sharp = player.pitch(s);
    EXPECT_EQ(sharp.midi, 70u);
    EXPECT_STREQ(sharp.name, "A#");
    EXPECT_NEAR(sharp.cents, -50., 1e-9);
    s.frequency_hz = std::nextafter(s.frequency_hz, 0.);
    EXPECT_EQ(player.pitch(s).midi, 69u);
    s.frequency_hz = 8.175798915643707;
    EXPECT_EQ(player.pitch(s).octave, -1);
    EXPECT_EQ(player.pitch(s).midi, 0u);
    s.frequency_hz = 12543.853951415975;
    EXPECT_EQ(player.pitch(s).midi, 127u);
    auto* api = vgm_get_player_api(1, 1);
    vgm_player* p{};
    ASSERT_EQ(api->create(&p), VGM_OK);
    vgm_player_pitch out{};
    EXPECT_EQ(api->pitch(p, &s, 440, &out), VGM_INVALID_ARGUMENT);
    out.struct_size = sizeof(out);
    EXPECT_EQ(api->pitch(p, nullptr, 440, &out), VGM_INVALID_ARGUMENT);
    EXPECT_EQ(api->pitch(p, &s, 440, nullptr), VGM_INVALID_ARGUMENT);
    for (double bad : {-1., 0., std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        s.frequency_hz = 440;
        EXPECT_EQ(api->pitch(p, &s, bad, &out), VGM_INVALID_ARGUMENT);
        s.frequency_hz = bad;
        EXPECT_EQ(api->pitch(p, &s, 440, &out), VGM_INVALID_ARGUMENT);
    }
    for (double f : {7., 13000.}) {
        s.frequency_hz = f;
        EXPECT_EQ(api->pitch(p, &s, 440, &out), VGM_OVERFLOW);
    }
    api->destroy(p);
}
TEST(PlayerApi, VolumeBeforeOpenAndMinorNegotiation) {
    auto* api = vgm_get_player_api(1, 1);
    ASSERT_NE(nullptr, api);
    ASSERT_EQ(api->struct_size, offsetof(vgm_player_api_v1, pcm));
    ASSERT_EQ(api->minor, 1u);
    ASSERT_NE(api->volume, nullptr);
    vgm_player* p{};
    ASSERT_EQ(VGM_OK, api->create(&p));
    vgm_player_volume v{};
    v.struct_size = sizeof(v);
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->volume(p, 0, &v));
    EXPECT_EQ(VGM_OK, api->probe(p, {gzip.data(), gzip.size()}, VGM_PLAYER_COMPAT, nullptr));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->volume(p, 1, &v));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->volume(p, 0, nullptr));
    --v.struct_size;
    EXPECT_EQ(VGM_INVALID_ARGUMENT, api->volume(p, 0, &v));
    ++v.struct_size;
    EXPECT_EQ(VGM_OK, api->volume(p, 0, &v));
    EXPECT_EQ(v.has_ssg, 0u);
    EXPECT_EQ(v.main_mode, VGM_VOLUME_DEFAULT);
    EXPECT_EQ(v.effective_main, 1.);
    api->destroy(p);
}
TEST(PlayerApi, FileVolumesInOrderPerInstanceAndBuiltinSsg) {
    auto b = file({0x66}, 0x170, 240);
    put(b, 0x44, 0x40000000 | 4000000);
    put(b, 0x48, 8000000);
    put(b, 0x4c, 8000000);
    b[124] = 32;
    put(b, 188, 4);
    put(b, 192, 12);
    put(b, 200, 4);
    b[204] = 4;
    put(b, 205, 0x00800006); // First YM2203 main = 0.5
    put(b, 209, 0x80800006); // then multiply by 0.5
    put(b, 213, 0x82000086); // SSG x2
    put(b, 217, 0x00400186); // Second YM2203 SSG = 0.25
    Player p;
    p.probe(b, VGM_PLAYER_STRICT);
    const auto a = p.volume(0);
    EXPECT_EQ(a.modifier, 32);
    EXPECT_EQ(a.master, 2.);
    EXPECT_EQ(a.main_mode, VGM_VOLUME_ABSOLUTE | VGM_VOLUME_RELATIVE);
    EXPECT_EQ(a.main, .25);
    EXPECT_EQ(a.effective_main, .5);
    EXPECT_EQ(a.ssg_mode, VGM_VOLUME_RELATIVE);
    EXPECT_EQ(a.ssg, 2.);
    EXPECT_EQ(a.builtin_ssg, 1.);
    EXPECT_EQ(a.effective_ssg, 4.);
    EXPECT_EQ(p.volume(1).ssg_mode, VGM_VOLUME_ABSOLUTE);
    EXPECT_EQ(p.volume(1).effective_ssg, .5);
    EXPECT_EQ(p.volume(1).effective_main, 2.);
    EXPECT_EQ(p.volume(2).builtin_ssg, 1.);
    EXPECT_EQ(p.volume(2).effective_ssg, 2.);
    EXPECT_EQ(p.volume(3).builtin_ssg, 1.);
    Player compat;
    compat.probe(b);
    EXPECT_EQ(compat.volume(0).ssg, 2.);
    EXPECT_EQ(compat.volume(0).effective_ssg, .25);
    EXPECT_EQ(compat.volume(1).ssg, .25);
    EXPECT_EQ(compat.volume(1).effective_ssg, 1.);
    EXPECT_EQ(compat.volume(2).effective_ssg, 1.);
    EXPECT_EQ(compat.volume(3).effective_ssg, 2.);
    put(b, 213, 0x80000086); // Muted SSG on first chip
    put(b, 217, 0x00000106); // Muted FM on second chip
    Player muted;
    muted.probe(b);
    EXPECT_EQ(muted.volume(0).effective_ssg, 0.);
    EXPECT_EQ(muted.volume(1).effective_main, 0.);
    EXPECT_EQ(muted.volume(1).effective_ssg, .5);
    put(b, 217, 0x00000007);
    Player opna;
    opna.probe(b);
    EXPECT_EQ(opna.volume(2).effective_main, 0.);
    EXPECT_EQ(opna.volume(2).effective_ssg, 1.);
    b[124] = 0xc1;
    put(b, 209, 0x01000006);
    Player q;
    q.probe(b);
    EXPECT_EQ(q.volume(0).modifier, -64);
    EXPECT_EQ(q.volume(0).main_mode, VGM_VOLUME_ABSOLUTE);
    EXPECT_EQ(q.volume(0).effective_main, .25);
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
TEST(PlayerApi, ExternalOpl4Rom) {
    // Wave zero points at 16 bytes of RAM directly above the ROM.
    Bytes rom(0x200000);
    rom[0] = 0x20;
    rom[5] = 0xff;
    rom[6] = rom[8] = 0xf0;
    auto score = [&](bool embedded, bool dual) {
        Bytes commands;
        for (unsigned i = 0; i <= unsigned(dual); ++i) {
            const auto chip = static_cast<uint8_t>(i << 7);
            if (embedded) {
                commands.insert(commands.end(), {0x67,0x66,0x84, 8,0,32,chip, 0,0,32,0, 0,0,0,0});
                commands.insert(commands.end(), rom.begin(), rom.end());
            }
            commands.insert(commands.end(), {0x67,0x66,0x87, 24,0,0,chip, 16,0,0,0, 0,0,0,0});
            commands.insert(commands.end(), 16, 64);
            const auto port = static_cast<uint8_t>(2 | chip);
            commands.insert(commands.end(), {0xd0,static_cast<uint8_t>(1 | chip),5,3, 0xd0,port,8,0,
                                             0xd0,port,0x50,1, 0xd0,port,0x68,0x90});
        }
        commands.insert(commands.end(), {0x62,0x62,0x66});
        auto bytes = file(commands, 0x171, 256);
        put(bytes, 0x60, 33868800u | (dual ? 0x40000000u : 0u));
        return bytes;
    };
    // CRC32 of the synthetic ROM above, computed independently with Node.js zlib.
    constexpr uint32_t crc = 0x4dde438e;
    const auto* api = vgm_get_player_api(1, 4);
    ASSERT_NE(api, nullptr);
    ASSERT_NE(api->open_with_opl4_rom, nullptr);
    const vgm_player_bytes image{rom.data(), rom.size()};
    EXPECT_EQ(api->open_with_opl4_rom(nullptr, nullptr, image, &crc), VGM_INVALID_ARGUMENT);
    vgm_player* handle{};
    ASSERT_EQ(api->create(&handle), VGM_OK);
    std::unique_ptr<vgm_player, decltype(api->destroy)> owner(handle, api->destroy);
    ASSERT_EQ(api->add_standard(handle), VGM_OK);
    EXPECT_EQ(api->open_with_opl4_rom(handle, nullptr, image, &crc), VGM_INVALID_ARGUMENT);
    const auto input = score(false, false);
    ASSERT_EQ(api->probe(handle, {input.data(), input.size()}, VGM_PLAYER_COMPAT, nullptr), VGM_OK);
    EXPECT_EQ(api->open_with_opl4_rom(handle, nullptr, {nullptr, image.size}, &crc), VGM_INVALID_ARGUMENT);
    ASSERT_EQ(api->open_with_opl4_rom(handle, nullptr, image, &crc), VGM_OK);
    EXPECT_EQ(api->open_with_opl4_rom(handle, nullptr, image, &crc), VGM_INVALID_ARGUMENT);

    Player other;
    other.add_standard();
    other.probe(file({0x62,0x66}));
    EXPECT_THROW(other.open(other.options(), rom), PlayerError);
    for (bool dual : {false, true}) {
        Player p, reference;
        p.add_standard();
        reference.add_standard();
        p.probe(score(false, dual), VGM_PLAYER_STRICT);
        reference.probe(score(true, dual));
        auto options = p.options();
        EXPECT_THROW(reference.open(options, rom), PlayerError);
        EXPECT_THROW(p.open(options, Bytes(1)), PlayerError);
        EXPECT_THROW(p.open(options, rom, 0u), PlayerError);
        reference.open(options);
        if (dual)
            p.open(options, Bytes(rom), crc);
        else
            p.open(options, Bytes(rom));
        std::vector<float> a(1024), b(1024);
        ASSERT_EQ(reference.pull(a), 512u);
        ASSERT_TRUE(std::ranges::any_of(a, [](float x) { return x != 0; }));
        ASSERT_EQ(p.pull(b), 512u);
        EXPECT_EQ(a, b);
        p.seek(0);
        ASSERT_EQ(p.pull(b), 512u);
        EXPECT_EQ(a, b);
    }
}

Bytes peakScore(unsigned seconds) {
    Bytes commands{0xa0, 7, 63, 0xa0, 8, 15, 0x31, 1,
                   0x54, 0x20, 0x47, 0x54, 0x28, 0x4a, 0x54, 0x58, 1, 0x54, 0x98, 31, 0x54, 8, 0x40,
                   0x67, 0x66, 0x8d, 12,0,0,0, 4,0,0,0, 0,0,0,0, 128,128,64,0,
                   0xd4,0,0,96, 0xd4,0,1,255, 0xd4,0,2,128, 0xd4,0,9,3, 0xd4,0,5,0x90};
    for (uint8_t i = 0; i < 32; ++i)
        commands.insert(commands.end(), {0xd2, 0, i, 128});
    commands.insert(commands.end(), {0xd2,1,0,15, 0xd2,2,0,15, 0xd2,3,0,1});
    for (unsigned i = 0; i < seconds; ++i)
        commands.insert(commands.end(), {0x61, 0x44, 0xac});
    commands.push_back(0x66);
    auto bytes = file(commands, 0x171, 256);
    put(bytes, 0x30, 3579545);
    put(bytes, 0x74, 1789772);
    put(bytes, 0x9c, 3579545);
    put(bytes, 0xa8, 12288000);
    return bytes;
}

TEST(PlayerApi, PreviousMinorsRenderSamePcmWithoutPeakTable) {
    const auto score = peakScore(1);
    std::vector<float> reference;
    for (unsigned minor : {4u, 3u, 2u, 1u, 0u}) {
        SCOPED_TRACE(minor);
        const auto* api = vgm_get_player_api(1, minor);
        ASSERT_NE(api, nullptr);
        ASSERT_EQ(api->minor, minor);
        vgm_player* p{};
        ASSERT_EQ(api->create(&p), VGM_OK);
        std::unique_ptr<vgm_player, decltype(api->destroy)> owner(p, api->destroy);
        ASSERT_EQ(api->add_standard(p), VGM_OK);
        ASSERT_EQ(api->probe(p, {score.data(), score.size()}, VGM_PLAYER_COMPAT, nullptr), VGM_OK);
        vgm_player_options options{};
        options.struct_size = sizeof(options);
        ASSERT_EQ(api->defaults(nullptr, &options), VGM_OK);
        options.rate = 48000;
        ASSERT_EQ(api->open(p, &options), VGM_OK);
        std::vector<float> pcm(1024);
        uint64_t frames{};
        ASSERT_EQ(api->pull(p, pcm.data(), 512, &frames, nullptr, 0), VGM_OK);
        ASSERT_EQ(frames, 512u);
        if (minor == 4) {
            ASSERT_TRUE(std::ranges::any_of(pcm, [](float v) { return v != 0; }));
            reference = pcm;
        } else {
            EXPECT_EQ(std::memcmp(pcm.data(), reference.data(), pcm.size() * sizeof(float)), 0);
        }
    }
}

TEST(PlayerApi, Opn2PeakExcludesDacBias) {
    constexpr vgm_player_key key{VGM_CHIP_YM2612, 0};
    for (unsigned variant : {0u, 0x80000000u}) {
        // Signed 9-bit DAC, including the test register's low bit.
        for (unsigned code : {0u, 256u, 257u, 511u}) {
            for (unsigned pan : {0u, 64u, 128u, 192u}) {
                auto bytes = file({0x53, 0xb6, uint8_t(pan), 0x52, 0x2a, uint8_t(code / 2),
                                   0x52, 0x2c, uint8_t((code & 1) * 8), 0x52, 0x2b, 128,
                                   0x62, 0x52, 0x2b, 0, 0x62, 0x66}, 0x171, 128);
                put(bytes, 0x2c, variant | 7670454);
                Player p, plain;
                for (auto* q : {&p, &plain}) {
                    q->add_standard();
                    q->probe(bytes, VGM_PLAYER_STRICT);
                    q->open();
                }
                ASSERT_EQ(p.peak_count(key), 6u);
                p.enable_peaks(key, true);
                std::vector<float> a(3200), b(3200);
                ASSERT_EQ(p.pull(a), 1600u);
                ASSERT_EQ(plain.pull(b), 1600u);
                ASSERT_EQ(a, b);
                auto peak = p.voice_peak(key, 5);
                ASSERT_EQ(peak.valid_mask, 3u);
                double magnitude = std::abs(int(code) - 256) / (256. * 6) * (variant ? 1. : 64. / 65);
                EXPECT_NEAR(peak.peak[0], pan & 128 ? magnitude : 0., 1e-6);
                EXPECT_NEAR(peak.peak[1], pan & 64 ? magnitude : 0., 1e-6);
                for (unsigned i = 0; i < 5; ++i) {
                    auto idle = p.voice_peak(key, i);
                    EXPECT_EQ(idle.peak[0], 0);
                    EXPECT_EQ(idle.peak[1], 0);
                }
            }
        }
    }
}

TEST(PlayerApi, Opn2Fm6AndDacShareOneSlot) {
    constexpr vgm_player_key key{VGM_CHIP_YM2612, 0};
    for (unsigned variant : {0u, 0x80000000u}) {
        auto bytes = file({0x53,0xb2,7, 0x53,0xb6,128, 0x53,0x32,1, 0x53,0x42,0, 0x53,0x52,31,
                           0x53,0xa6,0x22, 0x53,0xa2,0, 0x52,0x28,0x16, 0x62,
                           0x53,0xb6,64, 0x52,0x2a,0, 0x52,0x2b,128, 0x62, 0x66}, 0x171, 128);
        put(bytes, 0x2c, variant | 7670454);
        Player p, plain;
        for (auto* q : {&p, &plain}) {
            q->add_standard();
            q->probe(bytes);
            q->open();
        }
        p.enable_peaks(key, true);
        std::vector<float> a(3200), b(3200);
        ASSERT_EQ(p.pull(a), 1600u);
        ASSERT_EQ(plain.pull(b), 1600u);
        EXPECT_EQ(a, b);
        auto peak = p.voice_peak(key, 5);
        EXPECT_GT(peak.peak[0], 0);
        EXPECT_NEAR(peak.peak[1], (variant ? 1. : 64. / 65) / 6, 1e-6);
        p.seek(0);
        ASSERT_EQ(p.pull(a), 1600u);
        EXPECT_EQ(a, b);
        EXPECT_EQ(p.voice_peak(key, 5).peak[0], peak.peak[0]);
    }
}

TEST(PlayerApi, NativePeakWindows) {
    const auto* api = vgm_get_player_api(1, 3);
    ASSERT_NE(api, nullptr);
    const auto* peaks = api->peaks(1, 0);
    ASSERT_NE(peaks, nullptr);
    constexpr vgm_player_key ay{VGM_CHIP_AY8910, 0}, scc{VGM_CHIP_SCC, 0},
        c140{VGM_CHIP_C140, 0}, opm{VGM_CHIP_YM2151, 0};
    auto bytes = peakScore(1);
    {
        vgm_player* p{};
        ASSERT_EQ(api->create(&p), VGM_OK);
        std::unique_ptr<vgm_player, decltype(api->destroy)> owner(p, api->destroy);
        uint32_t n{};
        EXPECT_EQ(peaks->count(nullptr, ay, &n), VGM_INVALID_ARGUMENT);
        EXPECT_EQ(peaks->count(p, ay, &n), VGM_INVALID_ARGUMENT);
        ASSERT_EQ(api->add_standard(p), VGM_OK);
        ASSERT_EQ(api->probe(p, {bytes.data(), bytes.size()}, VGM_PLAYER_COMPAT, nullptr), VGM_OK);
        vgm_player_options opts{};
        opts.struct_size = sizeof(opts);
        ASSERT_EQ(api->defaults(nullptr, &opts), VGM_OK);
        ASSERT_EQ(api->open(p, &opts), VGM_OK);
        EXPECT_EQ(peaks->count(p, ay, nullptr), VGM_INVALID_ARGUMENT);
        EXPECT_EQ(peaks->count(p, {VGM_CHIP_AY8910, 1}, &n), VGM_INVALID_ARGUMENT);
        EXPECT_EQ(peaks->enable(p, ay, 2), VGM_INVALID_ARGUMENT);
        vgm_peak_info_v1 info{};
        vgm_voice_peak_v1 reading{};
        EXPECT_EQ(peaks->info(p, ay, 0, &info), VGM_INVALID_ARGUMENT);
        EXPECT_EQ(peaks->read(p, ay, 0, &reading), VGM_INVALID_ARGUMENT);
        info.struct_size = sizeof(info);
        reading.struct_size = sizeof(reading);
        ASSERT_EQ(peaks->count(p, ay, &n), VGM_OK);
        EXPECT_EQ(peaks->info(p, ay, n, &info), VGM_INVALID_ARGUMENT);
        EXPECT_EQ(peaks->read(p, ay, UINT32_MAX, &reading), VGM_INVALID_ARGUMENT);
        EXPECT_EQ(peaks->clear(p, ay), VGM_OK);
    }
    {
        auto unsupported = file({0xb2, 0x14, 0, 0xb4, 0x11, 17, 0x62, 0x66}, 0x171, 256);
        put(unsupported, 0x70, 23011361);
        put(unsupported, 0x84, 1789773);
        put(unsupported, 24, 735);
        vgm_player* p{};
        ASSERT_EQ(api->create(&p), VGM_OK);
        std::unique_ptr<vgm_player, decltype(api->destroy)> owner(p, api->destroy);
        ASSERT_EQ(api->add_standard(p), VGM_OK);
        ASSERT_EQ(api->probe(p, {unsupported.data(), unsupported.size()}, VGM_PLAYER_COMPAT, nullptr), VGM_OK);
        vgm_player_options opts{};
        opts.struct_size = sizeof(opts);
        ASSERT_EQ(api->defaults(nullptr, &opts), VGM_OK);
        ASSERT_EQ(api->open(p, &opts), VGM_OK);
        uint32_t n{};
        for (auto id : {VGM_CHIP_PWM, VGM_CHIP_NES_APU}) {
            EXPECT_EQ(peaks->count(p, {uint32_t(id), 0}, &n), VGM_UNSUPPORTED);
            vgm_player_diagnostic d{};
            d.struct_size = sizeof(d);
            ASSERT_EQ(api->last_error(p, &d), VGM_OK);
            EXPECT_EQ(d.status, VGM_UNSUPPORTED);
            EXPECT_STREQ(d.message, "unsupported player operation");
        }
    }
    for (unsigned rate : {44100, 48000, 96000}) {
        for (unsigned block : {1, 127, 512}) {
            SCOPED_TRACE(rate);
            SCOPED_TRACE(block);
            Player player, reference;
            for (auto* p : {&player, &reference}) {
                p->add_standard();
                p->probe(bytes);
                auto o = p->options();
                o.rate = rate;
                p->open(o);
            }
            for (auto k : {ay, scc, c140, opm}) {
                ASSERT_EQ(player.peak_count(k), player.voice_count(k));
                EXPECT_EQ(player.voice_peak(k, 0).state, VGM_PEAK_DISABLED);
                player.enable_peaks(k, true);
                EXPECT_EQ(player.voice_peak(k, 0).state, VGM_PEAK_EMPTY);
                EXPECT_THROW(player.peak_info(k, player.peak_count(k)), PlayerError);
                EXPECT_THROW(player.voice_peak(k, UINT32_MAX), PlayerError);
            }
            auto info = player.peak_info(ay, 0);
            ASSERT_EQ(info.bus_mask, 3u);
            EXPECT_EQ(info.channel_roles[0], VGM_OUTPUT_LEFT);
            EXPECT_EQ(info.channel_roles[1], VGM_OUTPUT_RIGHT);
            std::vector<float> a(2 * block), b(2 * block);
            uint64_t total = 0;
            while (auto n = player.pull(a)) {
                ASSERT_EQ(reference.pull(b), n);
                ASSERT_EQ(a, b);
                total += n;
            }
            ASSERT_EQ(total, rate);
            for (auto k : {ay, scc, c140, opm}) {
                auto p = player.voice_peak(k, 0);
                EXPECT_EQ(p.state, VGM_PEAK_VALID);
                EXPECT_EQ(p.begin, 0u);
                EXPECT_GT(p.peak[0], 0);
                auto silent = player.voice_peak(k, 1);
                EXPECT_EQ(silent.state, VGM_PEAK_VALID);
                EXPECT_EQ(silent.peak[0], 0);
                EXPECT_EQ(silent.end, p.end);
                player.enable_peaks(k, true);
                EXPECT_EQ(player.voice_peak(k, 0).peak[0], p.peak[0]);
            }
            auto tone = player.voice_peak(ay, 0);
            EXPECT_EQ(tone.end, 1789772u / 8);
            EXPECT_EQ(tone.peak[0], 255.f / 2048);
            EXPECT_EQ(tone.peak[1], 0);
            EXPECT_EQ(player.voice_peak(scc, 0).peak[0], 120.f / 1024);
            auto sample = player.voice_peak(c140, 0);
            EXPECT_EQ(sample.peak[0], 1360.f / 4096);
            EXPECT_EQ(sample.peak[1], 512.f / 4096);
            EXPECT_EQ(player.voice_peak(opm, 0).peak[1], 0);
            player.clear_peaks(ay);
            EXPECT_EQ(player.voice_peak(ay, 0).begin, tone.end);
            EXPECT_EQ(player.voice_peak(ay, 0).state, VGM_PEAK_EMPTY);
            player.seek(rate / 2);
            reference.seek(rate / 2);
            auto empty = player.voice_peak(scc, 0);
            EXPECT_EQ(empty.state, VGM_PEAK_EMPTY);
            EXPECT_GT(empty.begin, 0u);
            EXPECT_EQ(player.pull(a), reference.pull(b));
            EXPECT_EQ(a, b);
            player.seek_seconds(0);
            EXPECT_EQ(player.voice_peak(opm, 0).end, 0u);
            player.control(ay, VGM_PLAYER_MUTE, 1);
            ASSERT_GT(player.pull(a), 0u);
            EXPECT_EQ(player.voice_peak(ay, 0).peak[0], tone.peak[0]);
            player.enable_peaks(ay, false);
            EXPECT_EQ(player.voice_peak(ay, 0).state, VGM_PEAK_DISABLED);
        }
    }
}

TEST(PlayerApi, PcmRamTickets) {
    for (bool second : {false, true}) {
        uint8_t b = second ? 0xb1 : 0xb0, m = second ? 0xc2 : 0xc1;
        auto score = file({b,7,0x80,m,0,0,0xc1,b,7,0xc0,b,0,32,b,1,1,b,8,0xfe,
                           0x62,m,0,0,2,0x62,0x66}, 0x161, 256);
        put(score, second ? 0x6c : 0x40, 44100 * 384);
        put(score, 24, 1470);
        vgm_player_key key{uint32_t(second ? VGM_CHIP_RF5C164 : VGM_CHIP_RF5C68), 0};
        Player p, plain;
        for (auto* player : {&p, &plain}) {
            player->add_standard();
            player->probe(score);
            player->open();
        }
        ASSERT_EQ(p.voice_count(key), 8u);
        p.enable_peaks(key, true);
        unsigned notifications{};
        p.observe_pcm([](void* ctx, const vgm_player_pcm_state*, vgm_player_pcm_read) {
            ++*static_cast<unsigned*>(ctx);
        }, &notifications);
        std::vector<float> a(400), b2(400);
        ASSERT_EQ(p.pull(a), plain.pull(b2));
        EXPECT_EQ(a, b2);
        auto peak = p.voice_peak(key, 0);
        EXPECT_EQ(peak.peak[0], 65.f / 32768);
        EXPECT_EQ(peak.peak[1], 0);
        auto old = p.pcm_state(key, 0);
        int16_t copy[1]{};
        p.copy_samples(old, 0, copy);
        EXPECT_EQ(copy[0], 65 * 256);
        EXPECT_THROW(p.identify(old), PlayerError);
        for (int i = 0; i < 5; ++i) {
            ASSERT_EQ(p.pull(a), plain.pull(b2));
            EXPECT_EQ(a, b2);
        }
        EXPECT_EQ(notifications, 2u);
        EXPECT_THROW(p.copy_samples(old, 0, copy), PlayerError);
        p.copy_samples(p.pcm_state(key, 0), 0, copy);
        EXPECT_EQ(copy[0], -512);
    }
}
TEST(PlayerApi, PcmShortNotesAndSeek) {
    auto score = file({0x67,0x66,0x8d,12,0,0,0,4,0,0,0,0,0,0,0,0,64,192,0,
                       0xd4,0,1,192, 0xd4,0,2,96, 0xd4,0,7,2, 0xd4,0,9,3, 0xd4,0,11,1,
                       0xd4,0,5,0x90, 0xd4,0,5,0, 0xd4,0,5,0x90, 0x62,0x66}, 0x161, 256);
    put(score, 0xa8, 12288000);
    constexpr vgm_player_key k{VGM_CHIP_C140, 0};
    Player p, reference;
    for (auto* player : {&p, &reference}) {
        player->add_standard();
        player->probe(score);
        player->open();
    }
    struct Events {
        unsigned count{};
        vgm_player_pcm_state first{};
        int16_t data[2]{};
        vgm_status result{};
    } events;
    ASSERT_EQ(24u, p.voice_count(k));
    EXPECT_THROW(p.pcm_state(k, 24), PlayerError);
    p.observe_pcm([](void* context, const vgm_player_pcm_state* state, vgm_player_pcm_read read) {
        auto& e = *static_cast<Events*>(context);
        if (!e.count++) {
            e.first = *state;
            e.result = read(state, 0, 2, e.data);
        }
    }, &events);
    std::vector<float> observed(800), expected(800);
    ASSERT_EQ(reference.pull(expected), p.pull(observed));
    EXPECT_EQ(expected, observed);
    EXPECT_TRUE(std::ranges::any_of(expected, [](float v) { return v != 0; }));
    ASSERT_EQ(2u, events.count);
    ASSERT_EQ(VGM_OK, events.result);
    EXPECT_EQ(events.data[0], 16384);
    EXPECT_EQ(events.data[1], -16384);
    EXPECT_EQ(events.first.state.voice.time.tick, 0u);
    EXPECT_THROW(p.identify(events.first), PlayerError);
    auto current = p.pcm_state(k, 0);
    EXPECT_EQ(current.state.speed, 16000);
    EXPECT_EQ(current.state.start - current.state.origin, 1u);
    EXPECT_EQ(current.state.loop - current.state.origin, 0u);
    EXPECT_THROW(reference.identify(current), PlayerError);
    int16_t untouched = 123;
    uint64_t needed{};
    auto* pcm = vgm_get_player_api(1, 2)->pcm(1, 0);
    EXPECT_EQ(VGM_OVERFLOW, pcm->copy(current.owner, &current, 0, 2, &untouched, 1, &needed));
    EXPECT_EQ(untouched, 123);
    EXPECT_EQ(needed, 2u);
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->copy(current.owner, &current, UINT64_MAX, 2, &untouched, 1, &needed));
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->copy(current.owner, &events.first, 0, 2, &untouched, 1, &needed));
    auto direct = p.identify(current);
    const auto definition = p.define_reference(direct, current.state, 440, current.state.speed);
    auto copied = p.identify_copy(VGM_PCM_SIGNED_8, events.data);
    EXPECT_EQ(direct.sample_count, 2u);
    EXPECT_TRUE(std::ranges::equal(direct.sha256, copied.sha256));
    int16_t values[2]{};
    p.copy_samples(current, 0, values);
    EXPECT_TRUE(std::ranges::equal(values, events.data));
    p.seek(200);
    EXPECT_EQ(events.count, 2u);
    EXPECT_THROW(p.identify(current), PlayerError);
    auto replay = p.pcm_state(k, 0);
    auto restored = p.identify(replay);
    EXPECT_DOUBLE_EQ(p.resolve_pcm(restored, replay.state, definition).frequency_hz, 440);
    EXPECT_TRUE(std::ranges::equal(restored.sha256, direct.sha256));
    p.seek_seconds(0);
    auto reset = p.pcm_state(k, 0);
    EXPECT_EQ(reset.state.trigger, 0u);
    EXPECT_EQ(reset.state.material, 0u);
    ASSERT_GT(p.pull(observed), 0u);
    EXPECT_EQ(events.count, 4u);
    p.observe_pcm(nullptr);
}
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
        if (c.chip == VGM_CHIP_UPD7759 && c.variant == VGM_VARIANT_UPD7759_SLAVE)
            EXPECT_EQ(c.capabilities, uint64_t(VGM_CAP_REG8 | VGM_CAP_TIMING_SAMPLE));
        else
            EXPECT_EQ(c.capabilities, row->caps);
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
        if (t.offset == 0x48) {
            std::vector<uint8_t> rhythm(8192);
            auto opts = p.options();
            opts.opna_rhythm = {rhythm.data(), rhythm.size()};
            opts.check_crc = 1;
            opts.opna_crc32 = 1;
            EXPECT_THROW(p.open(opts), PlayerError);
            opts.opna_crc32 = 0xd8f49994; // CRC-32 of 8192 zero bytes
            p.open(opts);
        } else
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
    for (auto format : {VGM_PLAYER_S16, VGM_PLAYER_F32}) {
        Player p;
        p.add_standard();
        p.probe(bytes);
        EXPECT_EQ(p.required_bank(), VGM_PLAYER_NO_BANK);
        auto key = p.chip(0).key;
        p.initial_gain(key, .5);
        auto opts = p.options();
        opts.quality = VGM_PLAYER_LINEAR;
        opts.rate = 44100;
        opts.limit_ticks = 441;
        opts.fade_seconds = .005;
        p.open(opts);
        EXPECT_EQ(p.position().total_frames, 441u);
        EXPECT_EQ(p.track(0).gain, .5);
        p.control(key, VGM_PLAYER_GAIN, .25);
        p.control(key, VGM_PLAYER_MUTE, 1);
        EXPECT_TRUE(p.track(0).mute);
        EXPECT_EQ(p.track(0).gain, .25);
        p.control(key, VGM_PLAYER_MUTE, 0);
        p.voice_control(key, 0, VGM_PLAYER_SOLO, true);
        EXPECT_TRUE(p.voice(key, 0).solo);
        std::vector<float> master(882), before(882);
        vgm_player_tap taps[]{{key, VGM_PLAYER_BEFORE, before.data(), 441}};
        ASSERT_EQ(p.pull(master, taps), 441u);
        EXPECT_TRUE(std::ranges::any_of(before, [](float x) { return x != 0; }));
        p.seek_seconds(0);
        std::vector<uint8_t> wav;
        p.write_wav(format, [](void* user, const uint8_t* data, uint64_t n) -> vgm_status {
            auto& dest = *static_cast<std::vector<uint8_t>*>(user);
            dest.insert(dest.end(), data, data + n);
            return VGM_OK;
        }, &wav);
        ASSERT_EQ(wav.size(), format == VGM_PLAYER_F32 ? 58u + 441 * 8 : 44u + 441 * 4);
        EXPECT_EQ(wav[20], format == VGM_PLAYER_F32 ? 3 : 1);
    }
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
    p.observe(nullptr);
    p.seek(100);
    EXPECT_EQ(3u, writes);
    EXPECT_EQ(700u, p.pull(pcm));
    EXPECT_TRUE(std::equal(ref.begin() + 200, ref.end(), pcm.begin()));
    ASSERT_GT(p.voice_count(key), 0u);
    auto voice = p.voice(key, 0);
    EXPECT_EQ(p.voice_state(key, voice.id).struct_size, sizeof(vgm_voice_state_v1));
    EXPECT_LE(p.pitch(p.voice_state(key, voice.id)).midi, 127u);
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
