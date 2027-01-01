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
TEST(PlayerApi, PlaylistResolutionAndLifetime) {
    Player p;
    p.add_standard();
    Bytes b{'K','S','S','X',0,64,1,0,0,64,0,64,0,0,16,4,1};
    b.resize(32);
    b[24]=b[26]=3;
    b.insert(b.end(),{0xc9,'I','N','F','O',0,0,0,0,1,0,0,0,0,0,0,0,
                      3,7,25,0,0,0,0xb8,11,0,0,'a',0});
    p.probe(b);
    EXPECT_EQ(p.resolve().title,"a");
    {
        std::string rows="x.kss,3,first,90,1-,0,2\nx.kss,,second,90\nx.kss,4\nx.nsf,1";
        auto list=Playlist::parse({reinterpret_cast<const uint8_t*>(rows.data()),rows.size()},VGM_M3U8);
        rows.clear();
        auto s=p.resolve(&list,1);
        EXPECT_EQ(s.title,"second");
        EXPECT_EQ(s.title_source,VGM_TIME_PLAYLIST);
        EXPECT_EQ(s.song_id,3u);
        EXPECT_EQ(s.duration_ms,90000u);
        EXPECT_EQ(s.duration_source,VGM_TIME_PLAYLIST);
        EXPECT_EQ(s.fade_ms,3000u);
        EXPECT_EQ(s.fade_source,VGM_TIME_TAG);
        EXPECT_EQ(s.raw_type,7u);
        EXPECT_EQ(p.resolve(&list,0).repeat_count,2u);
        EXPECT_EQ(p.resolve(&list,0).fade_ms,0u);
        EXPECT_THROW(p.resolve(&list,2),PlayerError);
        EXPECT_THROW(p.resolve(&list,3),PlayerError);
        EXPECT_THROW(p.resolve(&list,4),PlayerError);
        vgm_player_program_options o{};
        o.fields=VGM_PROGRAM_FADE;
        EXPECT_EQ(p.resolve(&list,1,o).fade_source,VGM_TIME_EXPLICIT);
        EXPECT_EQ(p.resolve(&list,1,o).fade_ms,0u);
        o.fields=VGM_PROGRAM_SONG;
        o.song=2;
        EXPECT_THROW(p.open_entry(p.options(),list,0,o),PlayerError);
#ifdef TEST_KSS_AY
        p.open_entry(p.options(),list,1);
#endif
    }
#ifdef TEST_KSS_AY
    EXPECT_EQ(p.program_info().duration_source,VGM_TIME_PLAYLIST);
    EXPECT_EQ(p.position().total_frames,4464000u);
    std::vector<float> pcm(96);
    EXPECT_EQ(p.pull(pcm),48u);
    p.seek(0);
    EXPECT_EQ(p.pull(pcm),48u);
#endif
}
TEST(PlayerApi, PlaylistDialectAndLimits) {
    auto parse = [](std::string_view s, uint32_t encoding = VGM_M3U8) {
        return Playlist::parse({reinterpret_cast<const uint8_t*>(s.data()),s.size()},encoding);
    };
    auto list = parse("# skipped\r\na.kss::KSS,1,Title\\, A,1:02.3,2.3-,0,2\r\n"
                      "a.kss,$01,B,12,-\nb.hes,1\nc.nsf,$01\nc.nsf,1\na.kss");
    ASSERT_EQ(list.size(),6u);
    auto a=list.entry(0);
    EXPECT_EQ(a.file,"a.kss");
    EXPECT_EQ(a.song.title,"Title, A");
    EXPECT_EQ(a.song.duration_ms,62300u);
    EXPECT_EQ(a.song.intro_ms,2300u);
    EXPECT_EQ(a.song.loop_ms,60000u);
    EXPECT_EQ(a.song.repeat_count,2u);
    EXPECT_EQ(a.song.fade_source,VGM_TIME_PLAYLIST);
    EXPECT_EQ(a.song.fade_ms,0u);
    EXPECT_EQ(a.song.song_id,1u);
    EXPECT_EQ(list.entry(1).song.song_id,1u);
    EXPECT_EQ(list.entry(1).number,"$01");
    EXPECT_EQ(list.entry(1).song.loop_ms,12000u);
    EXPECT_EQ(list.entry(2).song.song_id,0u);
    EXPECT_EQ(list.entry(3).song.song_id,1u);
    EXPECT_EQ(list.entry(4).song.song_id,0u);
    EXPECT_FALSE(list.entry(5).has_song);
    EXPECT_THROW(list.entry(6),PlayerError);
    EXPECT_EQ(parse("a.kss,0,\x83\x5c",VGM_M3U).entry(0).song.title,"\xe3\x82\xbd");
    EXPECT_EQ(parse("\xef\xbb\xbf" "a.kss,1,\xe3\x81\x82",VGM_M3U).entry(0).song.title,"\xe3\x81\x82");
    for (auto bad : {"","a.nsf,0","a.hes,0","a.kss,$","a.kss,256","a.kss,1,,1:60",
                     "a.kss,1,,2,3-","a.kss,1,,18446744073709552","a.kss,1,,0.0001",
                     "a.kss,1,\xff","a.kss,0,,,1,,2,3","a.kss,0,abc\\","a.kss\na.xyz"})
        EXPECT_THROW(parse(bad),PlayerError);
    EXPECT_THROW(parse(std::string_view("a.kss\0x",7)),PlayerError);
    EXPECT_THROW(parse("a.kss,1," + std::string(4097,'x')),PlayerError);
    EXPECT_THROW(parse(std::string(4*1024*1024+1,'x')),PlayerError);
    auto api = vgm_get_player_api(1,6)->songs(1,0);
    vgm_playlist* pl{};
    vgm_playlist_diagnostic d{};
    d.struct_size=sizeof(d);
    Bytes broken{'a','.','k','s','s','\n','b','.','h','e','s',',','0'};
    EXPECT_EQ(api->parse_playlist({broken.data(),broken.size()},VGM_M3U8,&pl,&d),VGM_INVALID_ARGUMENT);
    EXPECT_EQ(d.line,2u);
    EXPECT_EQ(d.offset,6u);
    for (std::string line : {"a.kss,1,,307445734561825860:16", "a.kss,1,,18446744073709552"}) {
        Bytes big(line.begin(),line.end());
        EXPECT_EQ(api->parse_playlist({big.data(),big.size()},VGM_M3U8,&pl,&d),VGM_OVERFLOW);
    }
    EXPECT_EQ(pl,nullptr);
}
TEST(PlayerApi, SongCatalogAndNegotiation) {
    auto api = vgm_get_player_api(1,6);
    ASSERT_NE(api,nullptr);
    ASSERT_NE(api->nsf_mix,nullptr);
    EXPECT_EQ(api->nsf_mix(nullptr,nullptr),VGM_INVALID_ARGUMENT);
    ASSERT_NE(api->songs,nullptr);
    EXPECT_EQ(api->songs(2,0),nullptr);
    EXPECT_EQ(api->songs(1,1),nullptr);
    auto songs = api->songs(1,0);
    ASSERT_NE(songs,nullptr);
    EXPECT_EQ(songs->struct_size,sizeof(*songs));
    EXPECT_EQ(songs->catalog(nullptr,nullptr),VGM_INVALID_ARGUMENT);
    Player p;
    EXPECT_THROW(p.nsf_mix(),PlayerError);
    EXPECT_THROW(p.catalog(),PlayerError);
    Bytes data{'K','S','C','C',0,64,1,0,0,64,0,64,0,0,0,4,0xc9};
    p.probe(data);
    EXPECT_THROW(p.nsf_mix(),PlayerError);
    EXPECT_FALSE(p.catalog().has_count);
    EXPECT_EQ(p.catalog().list_count,0u);
    EXPECT_EQ(p.song_info(255).song_id,255u);
    EXPECT_EQ(p.song_info(0).valid_fields,0u);
    EXPECT_THROW(p.song_info(256),PlayerError);
    EXPECT_THROW(p.song_at(0),PlayerError);
    EXPECT_THROW(p.probe(data),PlayerError);
    EXPECT_EQ(p.song_info(1).song_id,1u);
    Player x;
    data[2]='S';
    data[3]='X';
    data[14]=16;
    data.insert(data.begin()+16,16,0);
    data[24]=3;
    data[26]=5;
    x.probe(data);
    EXPECT_EQ(x.catalog().list_count,3u);
    EXPECT_EQ(x.song_at(1).song_id,4u);
    EXPECT_THROW(x.song_at(3),PlayerError);
    EXPECT_THROW(x.song_info(2),PlayerError);
    Player log;
    log.probe(gzip);
    EXPECT_EQ(log.catalog().count,1u);
    EXPECT_EQ(log.song_at(0).song_id,0u);
    EXPECT_THROW(log.song_info(1),PlayerError);
}
TEST(PlayerApi, KssInfoTimeAndTitleOwnership) {
    auto song = [] {
        Bytes b{'K','S','S','X',0,64,1,0,0,64,0,64,0,0,16,4,1};
        b.resize(32);
        b.insert(b.end(),{0xc9,'I','N','F','O',0,0,0,0,1,0,0,0,0,0,0,0,
                          0,0,25,0,0,0,0,0,0,0,'a',0});
        Player p;
        p.probe(b);
        b.clear();
        auto t = p.program_info();
        EXPECT_EQ(t.duration_ms,25u);
        EXPECT_EQ(t.fade_ms,0u);
        EXPECT_EQ(t.fade_source,VGM_TIME_TAG);
#ifdef TEST_KSS_AY
        p.add_standard();
        p.open_program(p.options());
        EXPECT_EQ(p.position().total_frames,1200u);
#endif
        return p.song_at(0);
    }();
    EXPECT_EQ(song.title,"a");
    EXPECT_EQ(song.valid_fields,uint64_t(VGM_SONG_TITLE|VGM_SONG_DURATION|VGM_SONG_FADE|VGM_SONG_TYPE));
}
TEST(PlayerApi, PsfSingleSongTagsAndPlaylist) {
    // Node zlib.deflateSync, 2048-byte header and 2048 bytes of zero text.
    Bytes b{'P','S','F',1};
    b.resize(16);
    put(b,8,67);
    put(b,12,1409352659);
    b.insert(b.end(),{120,156,11,8,214,141,80,112,141,112,101,128,3,198,6,56,205,193,128,1,62,252,
                      151,111,192,20,133,0,175,196,130,196,60,92,146,163,96,20,140,130,81,48,10,70,
                      193,40,24,5,163,96,20,140,130,81,48,10,70,193,40,24,48,0,0,164,145,7,173});
    constexpr std::string_view tags="[TAG]Title=T\nARTIST=A\nlength=1:59.1\nfade=0\nvolume=-0.5";
    b.insert(b.end(),tags.begin(),tags.end());
    for (unsigned minor=0;minor<6;++minor) {
        const auto* api=vgm_get_player_api(1,minor);
        vgm_player* handle{};
        ASSERT_EQ(api->create(&handle),VGM_OK);
        EXPECT_NE(api->probe(handle,{b.data(),b.size()},VGM_PLAYER_COMPAT,nullptr),VGM_OK);
        api->destroy(handle);
    }
    Player p;
    p.probe(b);
    Player mini;
    auto root = b;
    constexpr std::string_view base="\n_lib=a";
    root.insert(root.end(),base.begin(),base.end());
    mini.probe(root);
    auto name=mini.resource_name(0).name;
    EXPECT_EQ(mini.program_info().missing,1u);
    EXPECT_THROW(mini.open_program(mini.options()),PlayerError);
    constexpr std::string_view child="\n_lib=b";
    root.resize(b.size());
    root.insert(root.end(),child.begin(),child.end());
    mini.add_resource("a",root);
    EXPECT_EQ(name,mini.resource_name(0).name);
    EXPECT_EQ(mini.program_info().resources,2u);
    EXPECT_THROW(mini.add_resource("b",root),PlayerError);
    mini.add_resource("b",b);
    EXPECT_EQ(mini.program_info().missing,0u);
    b.clear();
    EXPECT_EQ(p.format_info().format,7u);
    EXPECT_EQ(p.format_info().format_version,1u);
    EXPECT_EQ(p.catalog().list_count,1u);
    EXPECT_EQ(p.song_at(0).title,"T");
    EXPECT_EQ(p.song_info(0).artist,"A");
    EXPECT_EQ(p.program_info().duration_ms,119100u);
    EXPECT_EQ(p.program_info().fade_ms,0u);
    EXPECT_EQ(p.chip(0).key.chip,0x101u);
    EXPECT_EQ(p.volume(0).effective_main,-0.5);
    constexpr std::string_view rows="x.psf,1,X,10\nx::PSF,2";
    auto list=Playlist::parse({reinterpret_cast<const uint8_t*>(rows.data()),rows.size()},VGM_M3U8);
    EXPECT_EQ(p.resolve(&list,0).duration_ms,10000u);
    EXPECT_EQ(p.resolve(&list,0).artist,"A");
    EXPECT_THROW(p.resolve(&list,1),PlayerError);
#ifdef TEST_PSF1
    p.open_program(p.options());
    mini.open_program(mini.options());
    EXPECT_THROW(mini.add_resource("a",root),PlayerError);
    EXPECT_EQ(mini.position().total_frames,p.position().total_frames);
    EXPECT_EQ(p.position().total_frames,5716800u);
    EXPECT_EQ(p.track(0).key.chip,VGM_PLAYER_SPU);
    EXPECT_EQ(mini.voice_count({VGM_PLAYER_SPU,0}),24u);
    EXPECT_EQ(mini.peak_count({VGM_PLAYER_SPU,0}),24u);
#else
    EXPECT_THROW(p.open_program(p.options()),PlayerError);
#endif
}

#if defined(TEST_PSF1) || defined(TEST_SPC)
static void check_stereo_voices(Player& p, vgm_player_key key, unsigned count) {
    ASSERT_EQ(p.voice_count(key),count);
    ASSERT_EQ(p.peak_count(key),count);
    for (unsigned i=0;i<count;++i) {
        EXPECT_EQ(p.voice(key,i).id,i);
        auto info=p.peak_info(key,i);
        EXPECT_EQ(info.voice_id,i);
        EXPECT_EQ(info.bus_mask,3u);
        EXPECT_EQ(info.path,VGM_PEAK_DRY_ONLY);
        EXPECT_EQ(info.channel_roles[0],VGM_OUTPUT_LEFT);
        EXPECT_EQ(info.channel_roles[1],VGM_OUTPUT_RIGHT);
        EXPECT_EQ(p.voice_peak(key,i).state,VGM_PEAK_DISABLED);
        EXPECT_FALSE(p.voice_state(key,i).valid_fields & VGM_VOICE_FREQUENCY);
    }
    EXPECT_THROW(p.voice_state(key,count),PlayerError);
    EXPECT_THROW(p.voice_peak(key,count),PlayerError);
    EXPECT_THROW(p.voice_control(key,count,VGM_PLAYER_MUTE,true),PlayerError);
}
#endif

#ifdef TEST_PSF1
// Synthetic EXE: upload looping ADPCM (0700, seven 4444 words) to 0x2000,
// enable voice 1 with different L/R gains, branch to self. Node zlib.deflateSync.
static Bytes psf_tone(std::string_view volume, std::string_view length = "0.06") {
    Bytes data{80,83,70,1,0,0,0,0,157,0,0,0,223,10,146,161,120,156,11,8,214,141,
               80,112,141,112,101,128,3,198,6,56,205,193,128,1,62,252,151,111,192,20,133,0,
               175,196,130,196,60,92,146,163,96,20,140,130,81,48,10,70,193,40,24,52,160,65,
               158,209,70,224,0,147,201,42,89,165,37,12,44,76,38,203,64,52,59,147,201,10,
               89,165,37,46,46,228,209,255,237,153,76,26,160,116,19,148,22,144,81,90,194,160,
               192,100,34,4,162,5,152,76,68,100,32,246,137,201,40,45,225,103,96,50,145,144,
               81,90,114,64,158,201,68,74,70,105,9,19,3,147,73,7,72,223,127,6,129,129,
               14,159,81,48,10,70,193,40,24,5,163,96,56,2,0,70,15,49,117};
    std::string tags="[TAG]length=";
    tags+=length;
    tags+="\nfade=0\nreplaygain_track_gain=6.0 dB\nvolume=";
    tags+=volume;
    data.insert(data.end(),tags.begin(),tags.end());
    return data;
}
TEST(PlayerApi, PsfRatesSeekAndControls) {
    constexpr vgm_player_key key{VGM_PLAYER_SPU,0};
    {
        Player p;
        auto data=psf_tone("1","4.06");
        p.probe(data);
        auto o=p.options();
        o.rate=48000;
        p.open_program(o);
        constexpr unsigned point=4*48000;
        std::vector<float> linear(2*(point+1024)), chunk(1024);
        ASSERT_EQ(p.pull(linear),point+1024);
        const auto original=p.pcm_state(key,1);
        for(unsigned start:{point-1,point,point+1}) {
            p.seek(start);
            ASSERT_EQ(p.pull(chunk),512u);
            EXPECT_TRUE(std::equal(chunk.begin(),chunk.end(),linear.begin()+2*start));
            const auto current=p.pcm_state(key,1);
            EXPECT_NE(current.playback,original.playback);
            EXPECT_EQ(current.state.trigger,original.state.trigger);
            EXPECT_EQ(current.state.valid_fields,original.state.valid_fields);
        }
    }
    for(unsigned rate:{44100u,48000u,96000u}) {
        Player p;
        auto data=psf_tone("1");
        p.probe(data);
        auto o=p.options();
        o.rate=rate;
        p.open_program(o);
        EXPECT_EQ(p.track(0).rate_num,44100u);
        check_stereo_voices(p,key,24);
        EXPECT_FALSE(p.pcm_state(key,1).state.valid_fields);
        EXPECT_THROW(p.pcm_state(key,24),PlayerError);
        EXPECT_THROW(p.observe_pcm([](void*,const vgm_player_pcm_state*,vgm_player_pcm_read){}),PlayerError);
        EXPECT_EQ(p.track(0).channels,2u);
        unsigned count=rate*60/1000;
        std::vector<float> all(count*2),tap(count*2);
        vgm_player_tap t{key,VGM_PLAYER_AFTER,tap.data(),count};
        ASSERT_EQ(p.pull(all,{&t,1}),count);
        EXPECT_EQ(all,tap);
        EXPECT_NEAR(all[1000],0.498,0.002);
        EXPECT_NEAR(all[1001],0.249,0.002);
        const auto looped=p.pcm_state(key,1);
        EXPECT_EQ(looped.state.format,VGM_PLAYER_PCM_PSX_ADPCM);
        EXPECT_EQ(looped.state.speed,44100.);
        EXPECT_FALSE(looped.state.valid_fields & VGM_PCM_RANGE);
        EXPECT_THROW(p.identify(looped),PlayerError);
        const auto v=p.voice_state(key,1);
        EXPECT_EQ(v.kind,VGM_VOICE_PCM);
        EXPECT_EQ(v.pan_mask,3u);
        EXPECT_TRUE(v.valid_fields & VGM_VOICE_LEVEL);
        EXPECT_EQ(v.active,1u);
        EXPECT_EQ(v.key_on,1u);
        p.enable_peaks(key,true);
        p.seek(0);
        EXPECT_EQ(p.voice_peak(key,1).state,VGM_PEAK_EMPTY);
        ASSERT_EQ(p.pull(tap),count);
        EXPECT_EQ(tap,all);
        const auto peak=p.voice_peak(key,1);
        EXPECT_EQ(peak.valid_mask,3u);
        EXPECT_GT(peak.peak[0],0.f);
        EXPECT_NEAR(peak.peak[0],peak.peak[1]*2,0.001);
        EXPECT_EQ(p.voice_peak(key,1).peak[0],peak.peak[0]);
        p.voice_control(key,23,VGM_PLAYER_SOLO,true);
        p.seek(0);
        ASSERT_EQ(p.pull(tap),count);
        EXPECT_TRUE(std::ranges::all_of(tap,[](float x){return x==0;}));
        EXPECT_EQ(p.voice_peak(key,1).peak[0],0.f);
        EXPECT_EQ(p.voice_state(key,1).active,1u);
        p.voice_control(key,23,VGM_PLAYER_SOLO,false);
        for(unsigned n:{2047u,2048u,2049u}){
            p.seek(257);
            std::vector<float> chunk(n*2);
            ASSERT_EQ(p.pull(chunk),n);
            EXPECT_TRUE(std::equal(chunk.begin(),chunk.end(),all.begin()+514));
        }
        p.control(key,VGM_PLAYER_SOLO,1);
        p.control(key,VGM_PLAYER_MUTE,1);
        p.seek(0);
        EXPECT_TRUE(p.track(0).solo);
        ASSERT_EQ(p.pull(all),count);
        EXPECT_TRUE(std::ranges::all_of(all,[](float x){return x==0;}));
    }
}
TEST(PlayerApi, PsfFileLevelIsSignedAndAppliedOnce) {
    for(auto value:{"0","-0.5","1"}){
        Player p;
        auto data=psf_tone(value);
        p.probe(data);
        p.initial_gain({VGM_PLAYER_SPU,0},0.5);
        p.open_program(p.options());
        std::vector<float> out(2048);
        ASSERT_EQ(p.pull(out),1024u);
        EXPECT_NEAR(out[1000],0.249*std::stod(value),0.002);
    }
}
#endif

TEST(PlayerApi, SpcSingleSongTagsAndPlaylist) {
    Bytes data(0x10200);
    constexpr std::string_view magic="SNES-SPC700 Sound File Data v0.30\x1a\x1a\x1a\x1e";
    std::ranges::copy(magic,data.begin());
    for (unsigned minor=0;minor<6;++minor) {
        const auto* api=vgm_get_player_api(1,minor);
        vgm_player* handle{};
        ASSERT_EQ(api->create(&handle),VGM_OK);
        EXPECT_NE(api->probe(handle,{data.data(),data.size()},VGM_PLAYER_COMPAT,nullptr),VGM_OK);
        api->destroy(handle);
    }
    const auto* old = vgm_get_player_api(1,6);
    const auto* next = vgm_get_player_api(1,7);
    ASSERT_NE(old,nullptr);
    ASSERT_NE(next,nullptr);
    ASSERT_EQ(old->struct_size,next->struct_size);
    vgm_player *a{}, *b{};
    ASSERT_EQ(old->create(&a),VGM_OK);
    std::unique_ptr<vgm_player, decltype(old->destroy)> first(a,old->destroy);
    ASSERT_EQ(next->create(&b),VGM_OK);
    std::unique_ptr<vgm_player, decltype(next->destroy)> second(b,next->destroy);
    for (auto* h : {a,b}) {
        const auto* api = h==a ? old : next;
        const uint32_t id = h==a ? 0xf0u : 0x100u;
        const vgm_player_key wrong{h==a ? 0x100u : 0xf0u,0};
        ASSERT_EQ(api->probe(h,{data.data(),data.size()},VGM_PLAYER_COMPAT,nullptr),VGM_OK);
        vgm_player_chip c{};
        c.struct_size=sizeof(c);
        ASSERT_EQ(api->chip(h,0,&c),VGM_OK);
        EXPECT_EQ(c.key.chip,id);
        EXPECT_EQ(api->initial_gain(h,c.key,1),VGM_OK);
        EXPECT_EQ(api->initial_gain(h,wrong,1),VGM_INVALID_ARGUMENT);
        EXPECT_EQ(api->initial_gain(h,{id+65536,0},1),VGM_INVALID_ARGUMENT);
#ifdef TEST_SPC
        vgm_player_options options{};
        options.struct_size=sizeof(options);
        ASSERT_EQ(api->defaults(nullptr,&options),VGM_OK);
        vgm_player_program_options program{};
        program.struct_size=sizeof(program);
        ASSERT_EQ(api->open_program(h,&options,&program),VGM_OK);
        vgm_player_track t{};
        t.struct_size=sizeof(t);
        ASSERT_EQ(api->track(h,0,&t),VGM_OK);
        EXPECT_EQ(t.key.chip,id);
        EXPECT_EQ(t.core.chip,id);
        uint32_t count{};
        EXPECT_EQ(api->voice_count(h,c.key,&count),VGM_OK);
        EXPECT_EQ(count,8u);
        EXPECT_EQ(next->peaks(1,0)->count(h,c.key,&count),VGM_OK);
        EXPECT_EQ(old->peaks(1,0)->count(h,wrong,&count),VGM_INVALID_ARGUMENT);
        EXPECT_EQ(api->control(h,wrong,VGM_PLAYER_MUTE,1),VGM_INVALID_ARGUMENT);
        EXPECT_EQ(api->control(h,c.key,VGM_PLAYER_MUTE,1),VGM_OK);
#endif
    }
    Player empty;
    empty.probe(data);
    EXPECT_EQ(empty.program_info().duration_ms,180000u);
    EXPECT_EQ(empty.program_info().fade_ms,5000u);
    EXPECT_EQ(empty.song_info(0).valid_fields,0u);
    data[0x2e]='T';
    data[0xb1]='A';
    data[0xac]='0';
    data.insert(data.end(),{'x','i','d','6',20,0,0,0,0x30,4,4,0,0,250,0,0,
                            0x31,4,4,0,0,125,0,0,0x35,0,2,0});
    Player p;
    p.probe(data);
    data.clear();
    EXPECT_EQ(p.format_info().format,VGM_PLAYER_FORMAT_SPC);
    EXPECT_EQ(p.format_info().format_version,30u);
    EXPECT_EQ(p.catalog().list_count,1u);
    EXPECT_EQ(p.song_at(0).title,"T");
    EXPECT_EQ(p.song_info(0).artist,"A");
    EXPECT_THROW(p.song_info(1),PlayerError);
    EXPECT_EQ(p.program_info().duration_ms,2000u);
    EXPECT_EQ(p.program_info().fade_ms,0u);
    EXPECT_EQ(p.resolve().intro_ms,1000u);
    EXPECT_EQ(p.resolve().loop_ms,500u);
    EXPECT_EQ(p.resolve().repeat_count,2u);
    constexpr std::string_view rows="x.spc,1,X,10\nx.spc,2";
    auto list=Playlist::parse({reinterpret_cast<const uint8_t*>(rows.data()),rows.size()},VGM_M3U8);
    const auto row=p.resolve(&list,0);
    EXPECT_EQ(row.title,"X");
    EXPECT_EQ(row.artist,"A");
    EXPECT_EQ(row.duration_ms,10000u);
    EXPECT_EQ(row.loop_source,VGM_TIME_TAG);
    EXPECT_THROW(p.resolve(&list,1),PlayerError);
    EXPECT_EQ(p.chip(0).key.chip,VGM_PLAYER_S_DSP);
#ifdef TEST_SPC
    p.open_program(p.options());
    EXPECT_EQ(p.position().total_frames,96000u);
    std::vector<float> silence(192000,1.f);
    ASSERT_EQ(p.pull(silence),96000u);
    EXPECT_TRUE(std::ranges::all_of(silence,[](float x){ return x==0; }));
#else
    EXPECT_THROW(p.open_program(p.options()),PlayerError);
#endif
}

#ifdef TEST_SPC
static void spc_sample_copy() {
    Bytes data(0x10200);
    constexpr std::string_view magic="SNES-SPC700 Sound File Data v0.30\x1a\x1a\x1b\x1e";
    std::ranges::copy(magic,data.begin());
    data[0x26]=8;
    data[0x900]=0x2f; data[0x901]=0xfe;
    auto* r=data.data()+0x10100;
    r[0x4c]=1; r[0x5d]=2; r[0x6c]=32;
    r[3]=16; r[7]=64;
    data[0x301]=3;
    data[0x400]=0x80;
    data[0x409]=0x81;
    std::fill_n(data.begin()+0x401,8,0x12);
    std::fill_n(data.begin()+0x40a,8,0xfe);
    Player p;
    constexpr vgm_player_key key{VGM_PLAYER_S_DSP,0};
    p.probe(data);
    p.open_program(p.options());
    std::array<float,512> out{};
    ASSERT_EQ(p.pull(out),256u);
    const auto t=p.pcm_state(key,0);
    EXPECT_EQ(t.state.format,VGM_PLAYER_PCM_SPC_BRR);
    EXPECT_EQ(t.state.speed,32000.);
    ASSERT_EQ(t.state.length,32u);
    std::array<int16_t,32> samples{};
    p.copy_samples(t,0,std::span(samples).first(17));
    p.copy_samples(t,17,std::span(samples).subspan(17));
    for (unsigned i=0;i<32;++i)
        EXPECT_EQ(samples[i], (i<16 ? 1 : -1)*(i%2 ? 512 : 256));
    EXPECT_THROW(p.copy_samples(t,1,samples),PlayerError);
    const auto k=p.identify(t);
    const auto d=p.define_reference(k,t.state,440.,32000.);
    EXPECT_FALSE(p.analyze_pcm(t.state,samples).has_pitch);
    p.seek(0);
    EXPECT_THROW(p.identify(t),PlayerError);
    ASSERT_EQ(p.pull(out),256u);
    const auto again=p.pcm_state(key,0);
    EXPECT_DOUBLE_EQ(p.resolve_pcm(p.identify(again),again.state,d).frequency_hz,440.);
}
TEST(PlayerApi, SpcRatesSeekAndControls) {
    spc_sample_copy();
    Bytes data(0x10200);
    constexpr std::string_view magic="SNES-SPC700 Sound File Data v0.30\x1a\x1a\x1b\x1e";
    std::ranges::copy(magic,data.begin());
    data[0x26]=8;
    // Timer 0 drives the left volume. Replay must restore the timer, RAM,
    // noise generator and echo history before resuming at an arbitrary frame.
    data[0x1f1]=1;
    data[0x1fa]=3;
    const Bytes loop{0xe4,0xfd,0xf0,0xfc,0xab,0x40,0xe4,0x40,0x28,0x3f,0xc4,0xf3,0x2f,0xf2};
    std::ranges::copy(loop,data.begin()+0x900);
    auto* r=data.data()+0x10100;
    r[0]=r[1]=r[12]=r[28]=64;
    r[7]=64;
    r[0x4c]=r[0x3d]=r[0x4d]=1;
    r[0x6c]=31;
    r[0x6d]=32;
    r[0x7d]=1;
    r[0x7f]=r[0x2c]=64;
    for (unsigned rate : {44100u,48000u,96000u}) {
        Player p;
        constexpr vgm_player_key key{VGM_PLAYER_S_DSP,0};
        EXPECT_THROW(p.initial_gain(key,1),PlayerError);
        p.probe(data);
        EXPECT_THROW(p.initial_gain({key.chip,1},1),PlayerError);
        p.initial_gain(key,0.5);
        auto options=p.options();
        options.rate=rate;
        p.open_program(options,{0,VGM_PROGRAM_DURATION|VGM_PROGRAM_FADE,0,0,1000,0});
        ASSERT_EQ(p.position().track_count,1u);
        const auto track=p.track(0);
        EXPECT_EQ(track.key.chip,key.chip);
        EXPECT_EQ(track.rate_num,32000u);
        check_stereo_voices(p,key,8);
        EXPECT_THROW(p.pcm_state(key,8),PlayerError);
        EXPECT_THROW(p.observe_pcm([](void*,const vgm_player_pcm_state*,vgm_player_pcm_read){}),PlayerError);
        EXPECT_EQ(track.channels,2u);
        EXPECT_EQ(track.gain,0.5);
        std::vector<float> all(rate*2), tap(rate*2);
        vgm_player_tap t{key,VGM_PLAYER_AFTER,tap.data(),rate};
        ASSERT_EQ(p.pull(all,{&t,1}),rate);
        EXPECT_EQ(all,tap);
        EXPECT_TRUE(std::ranges::any_of(all,[](float x){return x!=0;}));
        bool stereo=false;
        for (size_t i=0;i<all.size();i+=2) stereo |= all[i]!=all[i+1];
        EXPECT_TRUE(stereo);
        auto state=p.voice_state(key,0);
        EXPECT_EQ(state.kind,VGM_VOICE_NOISE);
        EXPECT_FALSE(p.pcm_state(key,0).state.valid_fields);
        EXPECT_EQ(state.level,64u);
        EXPECT_EQ(state.active,1u);
        EXPECT_EQ(state.key_on,1u);
        p.enable_peaks(key,true);
        p.seek(0);
        EXPECT_EQ(p.voice_peak(key,0).state,VGM_PEAK_EMPTY);
        ASSERT_EQ(p.pull(tap),rate);
        EXPECT_EQ(tap,all);
        auto peak=p.voice_peak(key,0);
        EXPECT_EQ(peak.valid_mask,3u);
        EXPECT_EQ(peak.end,32000u);
        EXPECT_GT(peak.peak[0],0.f);
        EXPECT_GT(peak.peak[1],0.f);
        EXPECT_EQ(p.voice_peak(key,1).peak[1],0.f);
        p.clear_peaks(key);
        EXPECT_EQ(p.voice_peak(key,0).state,VGM_PEAK_EMPTY);
        p.voice_control(key,0,VGM_PLAYER_MUTE,true);
        p.seek(0);
        ASSERT_EQ(p.pull(tap),rate);
        EXPECT_TRUE(std::ranges::all_of(tap,[](float x){return x==0;}));
        EXPECT_EQ(p.voice_peak(key,0).peak[1],0.f);
        EXPECT_EQ(p.voice_state(key,0).active,1u);
        p.voice_control(key,0,VGM_PLAYER_MUTE,false);
        for (unsigned n : {1023u,1024u,1025u}) {
            std::vector<float> block(2*n);
            p.seek(1234);
            ASSERT_EQ(p.pull(block),n);
            EXPECT_TRUE(std::equal(block.begin(),block.end(),all.begin()+2468));
        }
        p.control(key,VGM_PLAYER_GAIN,1);
        p.control(key,VGM_PLAYER_SOLO,1);
        p.control(key,VGM_PLAYER_MUTE,1);
        p.seek(0);
        EXPECT_TRUE(p.track(0).solo);
        EXPECT_TRUE(p.track(0).mute);
        ASSERT_EQ(p.pull(all),rate);
        EXPECT_TRUE(std::ranges::all_of(all,[](float x){return x==0;}));
    }
}
#endif

TEST(PlayerApi, NsfProbeAndPlaylist) {
    Bytes data{'N','E','S','M',26,1,3,2,0,128,0,128,0,128,'T'};
    data.resize(129);
    data.back() = 0x60;
    for (unsigned minor = 0; minor < 6; ++minor) {
        auto api = vgm_get_player_api(1, minor);
        vgm_player* handle{};
        ASSERT_EQ(VGM_OK, api->create(&handle));
        EXPECT_NE(VGM_OK, api->probe(handle, {data.data(),data.size()}, VGM_PLAYER_COMPAT, nullptr));
        api->destroy(handle);
    }
    Player p;
    p.probe(data);
    EXPECT_EQ(p.format_info().format, VGM_PLAYER_FORMAT_NSF);
    EXPECT_EQ(p.format_info().format_version, 1u);
    EXPECT_EQ(p.catalog().list_count, 3u);
    EXPECT_EQ(p.song_at(2).song_id, 2u);
    EXPECT_EQ(p.song_info(1).valid_fields, 0u);
    EXPECT_EQ(p.resolve().song_id, 1u);
    constexpr std::string_view rows = "x.nsf,1,A,10,,0\nx.nsf,$01\nx.nsf,4\nx.hes,1";
    auto list = Playlist::parse({reinterpret_cast<const uint8_t*>(rows.data()), rows.size()}, VGM_M3U8);
    EXPECT_EQ(p.resolve(&list,0).song_id, 0u);
    EXPECT_EQ(p.resolve(&list,0).duration_ms, 10000u);
    EXPECT_EQ(p.resolve(&list,1).song_id, 1u);
    EXPECT_THROW(p.resolve(&list,2), PlayerError);
    EXPECT_THROW(p.resolve(&list,3), PlayerError);
    data[123] = 63;
    data[9] = data[11] = 0x60;
    for (auto mode : {VGM_PLAYER_COMPAT, VGM_PLAYER_STRICT}) {
        Player expanded;
        expanded.probe(data,mode);
        EXPECT_EQ(expanded.warning_count(),0u);
        EXPECT_EQ(expanded.info().chip_count,3u);
        // No VRC7 or 5B core registered: never play a partial arrangement.
        EXPECT_THROW(expanded.open_program(expanded.options()), PlayerError);
    }
}

#if defined(TEST_NSF) && defined(TEST_NSF_VRC7) && defined(TEST_NSF_AY)
static void check_expansion_playback(Bytes data) {
    for (unsigned region : {0u,1u}) {
        data[122] = uint8_t(region);
        for (unsigned rate : {44100u,48000u,96000u}) {
            SCOPED_TRACE(region);
            SCOPED_TRACE(rate);
            Player p;
            p.add_standard();
            p.probe(data);
            auto options = p.options();
            options.rate = rate;
            p.open_program(options,{0,VGM_PROGRAM_FADE | VGM_PROGRAM_DURATION,0,0,100,0});
            const size_t frames = rate/10;
            std::vector<float> reference(2*frames), out(2*frames);
            ASSERT_EQ(p.pull(reference),frames);
            for (unsigned i=0; i<3; ++i)
                p.enable_peaks(p.track(i).key,true);
            for (size_t block : {1u,257u,4096u}) {
                p.seek(0);
                for (size_t i=0; i<frames; i+=block) {
                    auto count = std::min(block,frames-i);
                    ASSERT_EQ(p.pull(std::span(out).subspan(2*i,2*count)),count);
                }
                EXPECT_EQ(out,reference);
                for (size_t start : {block-1,block,block+1}) {
                    p.seek(start);
                    ASSERT_EQ(p.pull(out),frames-start);
                    EXPECT_TRUE(std::equal(reference.begin()+2*start,reference.end(),out.begin()));
                }
            }
            p.seek(0);
            for (unsigned i=0; i<3; ++i)
                p.control(p.track(i).key,VGM_PLAYER_MUTE,1);
            const size_t ramp = rate/200;
            ASSERT_EQ(p.pull(std::span(out).first(4*ramp)),2*ramp);
            EXPECT_TRUE(std::ranges::all_of(std::span(out).subspan(2*ramp,2*ramp),[](float x){return x==0;}));
            for (unsigned i=0; i<3; ++i)
                p.control(p.track(i).key,VGM_PLAYER_MUTE,0);
            ASSERT_EQ(p.pull(out),frames-2*ramp);
            EXPECT_TRUE(std::equal(reference.begin()+6*ramp,reference.end(),out.begin()+2*ramp));
        }
    }
}
#endif

TEST(PlayerApi, NsfExpansionCombinations) {
    for (unsigned mask=0; mask<64; ++mask) {
        SCOPED_TRACE(mask);
        Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,0,128};
        data.resize(128);
        data[123] = uint8_t(mask);
        // Keep every write at the same CPU cycle, using scratch RAM for absent devices.
        auto write = [&](unsigned bit, uint16_t port, uint8_t value) {
            if (!(mask & bit))
                port = 0;
            data.insert(data.end(),{0xa9,value,0x8d,uint8_t(port),uint8_t(port>>8)});
        };
        write(1,0x9000,0x4f);
        write(1,0x9001,160);
        write(1,0x9002,128);
        write(2,0x9010,0x30);
        write(2,0x9030,0x10);
        write(2,0x9010,0x10);
        write(2,0x9030,0x80);
        write(2,0x9010,0x20);
        write(2,0x9030,0x19);
        write(4,0x4089,128);
        write(4,0x4040,63);
        write(4,0x4089,0);
        write(4,0x4080,0xa0);
        write(4,0x4082,0x80);
        write(4,0x4083,1);
        write(8,0x5011,64);
        write(16,0xf800,0x7f);
        write(16,0x4800,15);
        write(32,0xc000,0);
        write(32,0xe000,80);
        write(32,0xc000,7);
        write(32,0xe000,0x3e);
        write(32,0xc000,8);
        write(32,0xe000,15);
        data[12] = uint8_t(data.size()-128);
        data.insert(data.end(),{0x60,0xea});
#if defined(TEST_NSF) && defined(TEST_NSF_VRC7) && defined(TEST_NSF_AY)
        if (mask == 63)
            check_expansion_playback(data);
#endif
        std::vector<float> reference;
        for (auto mode : {VGM_PLAYER_COMPAT,VGM_PLAYER_STRICT}) {
            Player p;
            p.add_standard();
            p.probe(data,mode);
            const auto mix = p.nsf_mix();
            EXPECT_EQ(mix.declared_mask,mask);
            EXPECT_EQ(mix.synchronous_mask,mask & 0x1du);
            EXPECT_EQ(mix.apu_gain,1.);
            constexpr double gains[]{1.,4.,1.5,1.5,4.,4.};
            for (unsigned bit=0; bit<6; ++bit)
                EXPECT_EQ(mix.expansion_gain[bit],(mask & (1u<<bit)) ? gains[bit] : 0.);
            const unsigned count = 1u + bool(mask & 2) + bool(mask & 32);
            EXPECT_EQ(p.warning_count(),0u);
            EXPECT_EQ(p.info().chip_count,count);
            for (unsigned i=0; i<count; ++i) {
                const auto volume = p.volume(i);
                EXPECT_EQ(volume.main_mode,VGM_VOLUME_DEFAULT);
                EXPECT_EQ(volume.main,i==0 ? 1. : 4.);
                EXPECT_EQ(volume.effective_main,volume.main);
            }
            bool available = true;
#ifndef TEST_NSF
            available = false;
#endif
#ifndef TEST_NSF_AY
            if (mask & 32)
                available = false;
#endif
#ifdef TEST_NSF_VRC7
            EXPECT_EQ(p.required_bank(),(mask & 2) ? VGM_PLAYER_VRC7 : VGM_PLAYER_NO_BANK);
#else
            EXPECT_EQ(p.required_bank(),VGM_PLAYER_NO_BANK);
            if (mask & 2)
                available = false;
#endif
            vgm_player_program_options opt{};
            opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
            opt.duration_ms = 30;
            if (!available) {
                EXPECT_THROW(p.open_program(p.options(),opt),PlayerError);
                continue;
            }
            p.open_program(p.options(),opt);
            ASSERT_EQ(p.position().track_count,count);
            EXPECT_EQ(p.track(0).key.chip,VGM_CHIP_NES_APU);
            if (mask & 2)
                EXPECT_EQ(p.track(1).key.chip,VGM_CHIP_YM2413);
            if (mask & 32)
                EXPECT_EQ(p.track(count-1).key.chip,VGM_CHIP_AY8910);
            const auto apu = p.track(0).key;
            std::vector<unsigned> ids{0,1,2,3,4};
            if (mask & 1) ids.insert(ids.end(),{5,6,7});
            if (mask & 4) ids.push_back(8);
            if (mask & 8) ids.insert(ids.end(),{9,10,11});
            if (mask & 16)
                for (unsigned i=12;i<20;++i)
                    ids.push_back(i);
            ASSERT_EQ(p.voice_count(apu),ids.size());
            ASSERT_EQ(p.peak_count(apu),ids.size());
            for (unsigned i=0;i<ids.size();++i) {
                EXPECT_EQ(p.voice(apu,i).id,ids[i]);
                EXPECT_EQ(p.peak_info(apu,i).voice_id,ids[i]);
            }
            EXPECT_THROW(p.voice_control(apu,20,VGM_PLAYER_MUTE,true),PlayerError);
            if (mask & 2)
                EXPECT_EQ(p.voice_count(p.track(1).key),6u);
            if (mask & 32)
                EXPECT_EQ(p.voice_count(p.track(count-1).key),3u);
            std::vector<float> pcm(2880);
            ASSERT_EQ(p.pull(pcm),1440u);
            EXPECT_TRUE(std::ranges::all_of(pcm,[](float x){return std::isfinite(x);}));
            if (mask)
                EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x!=0;}));
            if (reference.empty())
                reference = pcm;
            else
                EXPECT_EQ(reference,pcm);
            if (mask == 63) {
                p.seek(123);
                ASSERT_EQ(p.pull(pcm),1317u);
                EXPECT_TRUE(std::equal(reference.begin()+246,reference.end(),pcm.begin()));
                p.voice_control(apu,19,VGM_PLAYER_SOLO,true);
                p.enable_peaks(apu,true);
                for (unsigned i=1;i<3;++i)
                    p.enable_peaks(p.track(i).key,true);
                p.seek(0);
                ASSERT_EQ(p.pull(pcm),1440u);
                for (auto id : ids)
                    EXPECT_EQ(p.voice_peak(apu,id).peak[0],0.f);
                for (unsigned i=1;i<3;++i)
                    EXPECT_GT(p.voice_peak(p.track(i).key,0).peak[0],0.f);
            }
        }
    }
}

TEST(PlayerApi, HesProbeAndPlaylist) {
    Bytes data{'H','E','S','M',0,14,0,0xe1,0xff,0xf8,0,0,0,0x1b,0,0,
               'D','A','T','A',1,0,0,0,0,1,0,0,0,0,0,0,0x60};
    for (unsigned minor = 0; minor < 6; ++minor) {
        auto api = vgm_get_player_api(1, minor);
        ASSERT_NE(api, nullptr);
        vgm_player* handle{};
        ASSERT_EQ(VGM_OK, api->create(&handle));
        EXPECT_NE(VGM_OK, api->probe(handle, {data.data(),data.size()}, VGM_PLAYER_COMPAT, nullptr));
        api->destroy(handle);
    }
    Player p;
    EXPECT_THROW(p.probe(std::span(data).first(16)), PlayerError);
    p.probe(data, VGM_PLAYER_STRICT);
    EXPECT_EQ(p.format_info().format, VGM_PLAYER_FORMAT_HES);
    EXPECT_EQ(p.format_info().format_version, 0u);
    EXPECT_EQ(p.chip(0).key.chip, VGM_CHIP_HUC6280);
    EXPECT_EQ(p.chip(0).clock_hz, 3579545u);
    EXPECT_THROW(p.nsf_mix(),PlayerError);
    EXPECT_FALSE(p.catalog().has_count);
    EXPECT_EQ(p.catalog().list_count, 0u);
    EXPECT_EQ(p.resolve().song_id, 14u);
    EXPECT_EQ(p.song_info(255).valid_fields, 0u);
    EXPECT_THROW(p.song_info(256), PlayerError);
    constexpr std::string_view rows = "x.hes,1,Start,29,,0\nx.hes,$0F\nx.hes\nx.kss,1";
    auto list = Playlist::parse({reinterpret_cast<const uint8_t*>(rows.data()), rows.size()}, VGM_M3U8);
    auto first = p.resolve(&list, 0);
    EXPECT_EQ(first.song_id, 0u);
    EXPECT_EQ(first.duration_ms, 29000u);
    EXPECT_EQ(first.fade_ms, 0u);
    EXPECT_EQ(p.resolve(&list, 1).song_id, 15u);
    EXPECT_EQ(p.resolve(&list, 2).song_id, 14u);
    EXPECT_THROW(p.resolve(&list, 3), PlayerError);
    EXPECT_THROW(p.open_program(p.options()), PlayerError);
}
#if defined(TEST_NSF) && defined(ORIGINAL_OPLL_DIR)
TEST(PlayerApi, NsfVrc7IndependentClockAndPlaylistBank) {
    std::ifstream file(ORIGINAL_OPLL_DIR "/vrc7-melody.bin", std::ios::binary);
    Bytes bank(std::istreambuf_iterator<char>(file), {});
    ASSERT_EQ(bank.size(),120u);
    constexpr std::string_view rows = "fm.nsf,1,Test,0.05,,0";
    auto list = Playlist::parse({reinterpret_cast<const uint8_t*>(rows.data()),rows.size()},VGM_M3U8);
    for (uint8_t region : {uint8_t{0},uint8_t{1}}) {
        Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,0,128};
        data.resize(128);
        data[122] = region;
        data[123] = 2;
        auto reg = [&](uint8_t a, uint8_t v) {
            data.insert(data.end(),{0xa9,a,0x8d,0x10,0x90,0xa9,v,0x8d,0x30,0x90});
        };
        reg(0x35,0x10);
        reg(0x15,0x80);
        reg(0x25,0x19);
        data[12] = uint8_t(data.size()-128);
        data.insert(data.end(),{0x60,0xea});
        std::vector<float> expected(4800), custom(4800);
        for (bool external : {false,true}) {
            Player p;
            p.add_standard();
            p.probe(data);
            EXPECT_EQ(p.required_bank(),VGM_PLAYER_VRC7);
            auto o = p.options();
            if (external) {
                o.vrc7_melody = {bank.data(),120};
                EXPECT_THROW(p.open_entry(o,list,0),PlayerError); // reference CRC
                o.melody_mode = 1;
                p.open_entry(o,list,0);
            } else {
                vgm_player_program_options opt{};
                opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
                opt.duration_ms = 50;
                p.open_program(o,opt);
            }
            constexpr vgm_player_key fm{VGM_CHIP_YM2413,0};
            EXPECT_EQ(p.voice_count(fm),6u);
            const auto t = p.track(1);
            EXPECT_EQ(t.rate_num*72,3579545*t.rate_den);
            EXPECT_STREQ(t.core.id,"emu2413");
            auto& pcm = external ? custom : expected;
            ASSERT_EQ(p.pull(pcm),2400u);
            p.seek(0);
            std::vector<float> replay(4800);
            ASSERT_EQ(p.pull(replay),2400u);
            EXPECT_EQ(pcm,replay);
        }
        EXPECT_TRUE(std::ranges::any_of(expected,[](float x){return x!=0;}));
        EXPECT_EQ(expected,custom);
    }
}
#endif

TEST(PlayerApi, NsfSunsoftClockLevelNoiseAndEnvelope) {
    auto play = [](uint8_t region, uint8_t period, uint8_t mixer, uint8_t level) {
        Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,0,128};
        data.resize(128);
        data[122] = region;
        data[123] = 0x20;
        auto reg = [&](uint8_t address, uint8_t value) {
            data.insert(data.end(),{0xa9,address,0x8d,0,0xc0,0xa9,value,0x8d,0,0xe0});
        };
        reg(0,period);
        reg(6,3);
        reg(7,mixer);
        reg(11,30);
        reg(13,12);
        reg(8,level);
        reg(0x18,0); // Must not mute channel A.
        data[12] = uint8_t(data.size()-128); // PLAY reuses INIT's RTS at $8000 + payload length.
        data.insert(data.end(),{0x60,0xea});
        Player p;
        p.add_standard();
        p.probe(data);
        constexpr vgm_player_key ay{VGM_CHIP_AY8910,0};
        EXPECT_EQ(p.chip(1).key.chip,ay.chip);
        EXPECT_EQ(p.chip(1).variant,VGM_VARIANT_YM2149);
        vgm_player_program_options opt{};
        opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
        opt.duration_ms = 50;
        std::vector<float> out(4800);
#if defined(TEST_NSF) && defined(TEST_NSF_AY)
        p.open_program(p.options(),opt);
        const auto t = p.track(1);
        const auto hz = region ? 1662607u : 1789773u;
        EXPECT_STREQ(t.core.id,"emu2149");
        EXPECT_EQ(t.rate_num*16,hz*t.rate_den);
        EXPECT_EQ(p.voice_count(ay),3u);
        p.enable_peaks(ay,true);
        EXPECT_EQ(p.pull(out),2400u);
        EXPECT_EQ(p.voice_state(ay,0).level,level);
        if (period && mixer == 0x3e)
            EXPECT_DOUBLE_EQ(p.voice_state(ay,0).frequency_hz,hz/(32.*period));
        EXPECT_GT(p.voice_peak(ay,0).peak[0],0.f);
        EXPECT_TRUE(std::ranges::any_of(out,[](float x){return x!=0;}));
        p.voice_control(ay,0,VGM_PLAYER_MUTE,true);
        p.seek(0);
        std::vector<float> quiet(4800);
        EXPECT_EQ(p.pull(quiet),2400u);
        EXPECT_EQ(p.voice_peak(ay,0).peak[0],0.f);
        EXPECT_EQ(p.voice_state(ay,0).level,level);
        p.voice_control(ay,0,VGM_PLAYER_MUTE,false);
        p.seek(17);
        std::vector<float> tail(4766);
        EXPECT_EQ(p.pull(tail),2383u);
        EXPECT_TRUE(std::equal(tail.begin(),tail.end(),out.begin()+34));
#else
        EXPECT_THROW(p.open_program(p.options(),opt),PlayerError);
#endif
        return out;
    };
    for (uint8_t region : {uint8_t{0},uint8_t{1}}) {
        EXPECT_EQ(play(region,0,0x3e,15),play(region,1,0x3e,15));
        play(region,127,0x3e,15);
        play(region,0,0x37,15);
        play(region,0,0x3f,16);
    }
}

#ifdef TEST_NSF
static void check_single_expansion(Player& p, const std::vector<float>& reference,
                                   unsigned id, unsigned count, double hz) {
    auto k = p.track(0).key;
    ASSERT_EQ(p.voice_count(k),count);
    ASSERT_EQ(p.peak_count(k),count);
    auto s = p.voice_state(k,id);
    EXPECT_TRUE(s.valid_fields & VGM_VOICE_FREQUENCY);
    EXPECT_DOUBLE_EQ(s.frequency_hz,hz);
    EXPECT_TRUE(s.active);
    EXPECT_TRUE(s.key_on);
    EXPECT_EQ(bool(s.valid_fields & VGM_VOICE_LEVEL),id!=7);
    p.enable_peaks(k,true);
    p.seek(0);
    std::vector<float> pcm(reference.size());
    ASSERT_EQ(p.pull(pcm),reference.size()/2);
    EXPECT_EQ(pcm,reference);
    for (unsigned i=0;i<count;++i) {
        auto voice = p.voice(k,i);
        EXPECT_EQ(p.peak_info(k,i).voice_id,voice.id);
        EXPECT_EQ(p.voice_peak(k,voice.id).peak[0]>0,voice.id==id);
    }
    p.voice_control(k,id,VGM_PLAYER_MUTE,true);
    p.seek(0);
    ASSERT_EQ(p.pull(pcm),reference.size()/2);
    EXPECT_TRUE(std::ranges::all_of(pcm,[](float v){return v==0;}));
    EXPECT_EQ(p.voice_peak(k,id).peak[0],0.f);
    EXPECT_EQ(p.voice_state(k,id).frequency_hz,hz);
    p.voice_control(k,id,VGM_PLAYER_MUTE,false);
}

TEST(PlayerApi, NsfFdsWaveOnlyAndSeek) {
    Bytes data{'N','E','S','M',26,1,1,1,0,0x60,0,0x60,0,0x60};
    data.resize(128);
    data[123] = 4;
    auto write = [&](uint8_t reg, uint8_t value) {
        data.insert(data.end(),{0xa9,value,0x8d,reg,0x40});
    };
    write(0x89,128);
    for (int i=0; i<64; ++i)
        write(uint8_t(0x40+i),uint8_t(i));
    write(0x89,0);
    write(0x80,0xa0);
    write(0x82,0);
    write(0x83,4);
    const auto play = 0x6000+data.size()-128;
    data[12] = uint8_t(play);
    data[13] = uint8_t(play>>8);
    data.insert(data.end(),{0x60,0xea});
    for (uint8_t region : {uint8_t{0},uint8_t{1}}) {
        data[122] = region;
        Player p;
        p.probe(data);
        vgm_player_program_options opt{};
        opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
        opt.duration_ms = 50;
        p.open_program(p.options(),opt);
        EXPECT_EQ(p.position().track_count,1u);
        EXPECT_EQ(p.track(0).key.chip,VGM_CHIP_NES_APU);
        std::vector<float> pcm(4800), replay(4800);
        ASSERT_EQ(p.pull(pcm),2400u);
        EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x > 0.1f;}));
        EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x < -0.05f;}));
        check_single_expansion(p,pcm,8,6,(region ? 26601712./16 : 21477272./12)/4096);
        EXPECT_EQ(p.voice_state(p.track(0).key,8).level,32u);
        EXPECT_THROW(p.voice_state(p.track(0).key,5),PlayerError);
        p.seek(121);
        ASSERT_EQ(p.pull(replay),2279u);
        EXPECT_TRUE(std::equal(pcm.begin()+242,pcm.end(),replay.begin()));
    }
}

TEST(PlayerApi, NsfMmc5PulseOnlyAndSeek) {
    Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,20,128};
    data.resize(128);
    data[123] = 8;
    data.insert(data.end(),{0xa9,1,0x8d,0x15,0x50,0xa9,0xbf,0x8d,0,0x50,
                            0xa9,200,0x8d,2,0x50,0xa9,0,0x8d,3,0x50,0x60,0xea});
    Player p;
    p.probe(data);
    vgm_player_program_options opt{};
    opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
    opt.duration_ms = 50;
    p.open_program(p.options(),opt);
    EXPECT_EQ(p.position().track_count,1u);
    EXPECT_EQ(p.track(0).key.chip,VGM_CHIP_NES_APU);
    std::vector<float> pcm(4800), replay(4800);
    ASSERT_EQ(p.pull(pcm),2400u);
    EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x < -0.1f;}));
    check_single_expansion(p,pcm,9,8,21477272./12/(16*201));
    p.seek(121);
    ASSERT_EQ(p.pull(replay),2279u);
    EXPECT_TRUE(std::equal(pcm.begin()+242,pcm.end(),replay.begin()));
}

TEST(PlayerApi, NsfN163WaveOnlyAndSeek) {
    Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,0,128};
    data.resize(128);
    data[123] = 0x10;
    auto write = [&](uint8_t port, uint8_t value) {
        data.insert(data.end(),{0xa9,value,0x8d,0,port});
    };
    write(0xf8,0x80);
    write(0x48,0x00);
    write(0x48,0xff);
    write(0xf8,0xf8);
    // Four samples, increment 1/64 of a sample, volume 15.
    for (auto b : std::array<uint8_t,8>{0,0,4,0,0xfc,0,0,15})
        write(0x48,b);
    data[12] = uint8_t(data.size()-128);
    data.insert(data.end(),{0x60,0xea});
    for (uint8_t region : {uint8_t{0},uint8_t{1}}) {
        data[122] = region;
        Player p;
        p.probe(data);
        vgm_player_program_options opt{};
        opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
        opt.duration_ms = 50;
        p.open_program(p.options(),opt);
        EXPECT_EQ(p.position().track_count,1u);
        EXPECT_EQ(p.track(0).key.chip,VGM_CHIP_NES_APU);
        std::vector<float> pcm(4800), replay(4800);
        ASSERT_EQ(p.pull(pcm),2400u);
        EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x>0.1f;}));
        EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x< -0.1f;}));
        const auto key = p.track(0).key;
        auto s = p.voice_state(key,12);
        EXPECT_EQ(s.level,15u);
        EXPECT_TRUE(s.valid_fields & VGM_VOICE_FREQUENCY);
        EXPECT_DOUBLE_EQ(s.frequency_hz,(region ? 26601712./16 : 21477272./12)/(15*64*4));
        p.enable_peaks(key,true);
        p.voice_control(key,12,VGM_PLAYER_MUTE,true);
        p.seek(0);
        ASSERT_EQ(p.pull(replay),2400u);
        EXPECT_EQ(p.voice_peak(key,12).peak[0],0.f);
        EXPECT_TRUE(std::ranges::all_of(replay,[](float v){return v==0;}));
        p.voice_control(key,12,VGM_PLAYER_MUTE,false);
        p.seek(121);
        ASSERT_EQ(p.pull(replay),2279u);
        EXPECT_TRUE(std::equal(pcm.begin()+242,pcm.end(),replay.begin()));
    }
}

TEST(PlayerApi, NsfVrc6SharesApuAndReplaysAfterSeek) {
    // No internal APU writes. Enable just one expansion voice at a time.
    for (uint8_t port : {uint8_t{0x90},uint8_t{0xa0},uint8_t{0xb0}}) {
        Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,15,128};
        data.resize(128);
        data[123] = 1;
        data.insert(data.end(),{0xa9,0x78,0x8d,0,port,0xa9,0x80,0x8d,1,port,
                                0xa9,0x80,0x8d,2,port,0x60,0xea});
        for (uint8_t region : {uint8_t{0},uint8_t{1}}) {
            data[122] = region;
            Player p;
            p.probe(data);
            vgm_player_program_options opt{};
            opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
            opt.duration_ms = 50;
            p.open_program(p.options(),opt);
            EXPECT_EQ(p.position().track_count,1u);
            EXPECT_EQ(p.track(0).key.chip,VGM_CHIP_NES_APU);
            std::vector<float> pcm(4800), replay(4800);
            ASSERT_EQ(p.pull(pcm),2400u);
            EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x>0.01f;}));
            EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x< -0.01f;}));
            check_single_expansion(p,pcm,5+(port-0x90)/16,8,
                                   (region ? 26601712./16 : 21477272./12)/((port==0xb0?14:16)*129));
            p.seek(121);
            ASSERT_EQ(p.pull(replay),2279u);
            EXPECT_TRUE(std::equal(pcm.begin()+242,pcm.end(),replay.begin()));
        }
    }
}
#endif

#ifdef TEST_NSF
TEST(PlayerApi, NsfTriangleInterpolatedFullScale) {
    Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,15,128};
    data.resize(128);
    // Period 511 holds the interpolated crest across a full 96 kHz sample.
    data.insert(data.end(),{0xa9,0xff,0x8d,8,0x40, 0xa9,0xff,0x8d,10,0x40,
                            0xa9,9,0x8d,11,0x40, 0x60,0xea});
    Player p;
    p.probe(data);
    p.open_program(p.options(),{0,VGM_PROGRAM_FADE | VGM_PROGRAM_DURATION,0,0,100,0});
    auto k = p.track(0).key;
    p.enable_peaks(k,true);
    std::vector<float> pcm(9600);
    ASSERT_EQ(p.pull(pcm),4800u);
    EXPECT_EQ(p.voice_peak(k,2).peak[0],1.f);
}

TEST(PlayerApi, NsfFiveVoicesObserveMuteAndSeek) {
    Bytes data{'N','E','S','M',26,1,1,1,0,128,0,128,0,128};
    data.resize(128);
    auto write = [&](uint8_t address,uint8_t value) {
        data.insert(data.end(),{0xa9,value,0x8d,address,0x40});
    };
    write(0,0xbf); write(2,99); write(3,8);
    write(8,0xff); write(10,49); write(11,8);
    write(12,0x3a); write(14,1); write(15,8);
    write(17,64);
    data[12] = uint8_t(data.size()-128);
    data.insert(data.end(),{0x60,0xea});
    for (unsigned region : {0u,1u}) {
        data[122] = uint8_t(region);
        Player p;
        p.probe(data);
        p.open_program(p.options(),{0,VGM_PROGRAM_FADE | VGM_PROGRAM_DURATION,0,0,100,0});
        auto k = p.track(0).key;
        ASSERT_EQ(p.voice_count(k),5u);
        ASSERT_EQ(p.peak_count(k),5u);
        for (unsigned i=0;i<5;++i) {
            EXPECT_EQ(p.voice(k,i).id,i);
            EXPECT_EQ(p.peak_info(k,i).voice_id,i);
        }
        EXPECT_THROW(p.voice_state(k,5),PlayerError);
        EXPECT_THROW(p.voice_peak(k,5),PlayerError);
        EXPECT_EQ(p.voice_peak(k,4).state,VGM_PEAK_DISABLED);
        std::vector<float> ref(9600), pcm(9600);
        ASSERT_EQ(p.pull(ref),4800u);
        p.seek(0);
        p.enable_peaks(k,true);
        EXPECT_EQ(p.voice_peak(k,4).state,VGM_PEAK_EMPTY);
        ASSERT_EQ(p.pull(pcm),4800u);
        EXPECT_EQ(pcm,ref);
        double hz = (region ? 26601712./16 : 21477272./12)/1600;
        for (unsigned i : {0u,2u}) {
            auto s = p.voice_state(k,i);
            EXPECT_TRUE(s.valid_fields & VGM_VOICE_FREQUENCY);
            EXPECT_DOUBLE_EQ(s.frequency_hz,hz);
            EXPECT_TRUE(s.active);
            EXPECT_TRUE(s.key_on);
            EXPECT_GT(s.time.tick,0u);
            EXPECT_GT(p.voice_peak(k,i).peak[0],0.f);
        }
        EXPECT_EQ(p.voice_state(k,0).level,15u);
        EXPECT_FLOAT_EQ(p.voice_peak(k,0).peak[0],1.f);
        EXPECT_EQ(p.voice_peak(k,1).peak[0],0.f);
        EXPECT_FALSE(p.voice_state(k,1).valid_fields & VGM_VOICE_FREQUENCY);
        EXPECT_FALSE(p.voice_state(k,2).valid_fields & VGM_VOICE_LEVEL);
        EXPECT_EQ(p.voice_state(k,3).level,10u);
        EXPECT_EQ(p.voice_state(k,4).level,64u);
        for (unsigned i : {3u,4u})
            EXPECT_FALSE(p.voice_state(k,i).valid_fields & VGM_VOICE_FREQUENCY);
        auto peak = p.voice_peak(k,4);
        EXPECT_EQ(peak.state,VGM_PEAK_VALID);
        EXPECT_EQ(peak.end,9600u);
        EXPECT_EQ(peak.valid_mask,1u);
        EXPECT_FLOAT_EQ(peak.peak[0],64.f/127);
        EXPECT_EQ(p.voice_peak(k,4).peak[0],peak.peak[0]);
        p.clear_peaks(k);
        EXPECT_EQ(p.voice_peak(k,4).state,VGM_PEAK_EMPTY);
        p.voice_control(k,4,VGM_PLAYER_SOLO,true);
        p.voice_control(k,4,VGM_PLAYER_MUTE,true);
        p.seek(0);
        ASSERT_EQ(p.pull(pcm),4800u);
        EXPECT_TRUE(std::ranges::all_of(pcm,[](float x){return x==0;}));
        EXPECT_EQ(p.voice_state(k,4).level,64u);
        for (unsigned i=0;i<5;++i)
            EXPECT_EQ(p.voice_peak(k,i).peak[0],0.f);
        p.voice_control(k,4,VGM_PLAYER_MUTE,false);
        p.voice_control(k,4,VGM_PLAYER_SOLO,false);
        p.seek(123);
        EXPECT_EQ(p.voice_peak(k,4).state,VGM_PEAK_EMPTY);
        ASSERT_EQ(p.pull(pcm),4677u);
        EXPECT_TRUE(std::equal(ref.begin()+246,ref.end(),pcm.begin()));
    }
}
#endif

TEST(PlayerApi, NsfSynchronousTrackAndReplay) {
    Bytes data{'N','E','S','M',26,1,3,2,0,128,0,128,6,128};
    data.resize(128);
    // Use selected song as initial DAC, then change it on every PLAY.
    data.insert(data.end(),{0x8d,0x11,0x40,0x85,0,0x60,
                            0xe6,0,0xa5,0,0x8d,0x11,0x40,0x60});
    vgm_player_program_options opt{};
    opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
    opt.duration_ms = 50;
    for (auto rate : {44100u,48000u,96000u}) {
        for (unsigned region : {0u,1u}) {
            data[122] = uint8_t(region);
            Player p;
            p.probe(data);
            auto o = p.options();
            o.rate = rate;
#ifdef TEST_NSF
            p.open_program(o,opt);
            auto t = p.track(0);
            EXPECT_EQ(t.key.chip,VGM_CHIP_NES_APU);
            EXPECT_EQ(t.channels,1u);
            EXPECT_EQ(t.rate_num,96000u);
            EXPECT_EQ(t.rate_den,1u);
            EXPECT_STREQ(t.core.id,"");
            EXPECT_STREQ(t.core.version,"");
            EXPECT_STREQ(t.core.revision,"");
            EXPECT_STREQ(t.core.license,"");
            EXPECT_EQ(t.core.capabilities,0u);
            EXPECT_EQ(t.required_caps,0u);
            EXPECT_EQ(p.program_info().selected,1u);
            std::vector<float> pcm(rate/10), split(rate/10);
            ASSERT_EQ(p.pull(pcm),rate/20);
            EXPECT_TRUE(std::ranges::any_of(pcm,[](float x){return x!=0;}));
            p.seek(0);
            for (size_t i=0; i<pcm.size();) {
                const size_t size = std::min<size_t>(514,pcm.size()-i);
                ASSERT_EQ(p.pull(std::span(split).subspan(i,size)),size/2);
                i+=size;
            }
            EXPECT_EQ(pcm,split);
            p.seek(121);
            ASSERT_EQ(p.pull(split),rate/20-121);
            EXPECT_TRUE(std::equal(pcm.begin()+242,pcm.end(),split.begin()));
#else
            EXPECT_THROW(p.open_program(o,opt),PlayerError);
#endif
        }
    }
}

TEST(PlayerApi, HesDdaSongAndSeek) {
    // Song ID is the first DDA value. Each timer IRQ increments it.
    Bytes data{'H','E','S','M',0,14,0,0xe1,0xff,0xf8,0,0,0,0,0,0,
               'D','A','T','A',0,32,0,0,0,0,0,0,0,0,0,0};
    data.resize(32+8192);
    Bytes init{0x48,0xa9,255,0x8d,1,8,0x8d,5,8,0xa9,223,0x8d,4,8,
               0xa9,1,0x8d,1,12,0x68,0x8d,6,8,0x58,0x60};
    Bytes timer{0x1a,0x8d,6,8,0x9c,3,20,0x40};
    std::ranges::copy(init,data.begin()+32+256);
    std::ranges::copy(timer,data.begin()+32+512);
    data[32+0x1ffb] = 0xe2;
    Player p;
    p.add_standard();
    p.probe(data);
    vgm_player_program_options opt{};
    opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
    opt.duration_ms = 50;
#ifdef TEST_HES_PSG
    p.open_program(p.options(),opt);
    EXPECT_EQ(p.program_info().selected,14u);
    std::vector<float> pcm(4800), split(4800);
    ASSERT_EQ(p.pull(pcm),2400u);
    ASSERT_TRUE(std::ranges::any_of(pcm, [](float v) { return v != 0; }));
    for (unsigned frame : {6,7,8,1000}) {
        p.seek(frame);
        ASSERT_EQ(p.pull(split),2400u-frame);
        EXPECT_TRUE(std::equal(pcm.begin()+frame*2,pcm.end(),split.begin()));
    }
    constexpr std::string_view rows = "input.hes,2,Other,0.05,,0";
    auto list = Playlist::parse({reinterpret_cast<const uint8_t*>(rows.data()),rows.size()},VGM_M3U8);
    Player other;
    other.add_standard();
    other.probe(data);
    other.open_entry(other.options(),list,0);
    EXPECT_EQ(other.program_info().selected,1u);
    ASSERT_EQ(other.pull(split),2400u);
    EXPECT_NE(pcm,split);
#else
    EXPECT_THROW(p.open_program(p.options(),opt),PlayerError);
#endif
}
#ifdef TEST_HES_PSG
TEST(PlayerApi, HesResidentLimitAndUnmappedBios) {
    // Only E100..E102 is supplied. BRA -2 never returns, JSR E000 needs absent code.
    for (bool bios : {false,true}) {
        Bytes data{'H','E','S','M',0,0,0,0xe1,0xff,0xf8,0,0,0,0,0,0,
                   'D','A','T','A',3,0,0,0,0,1,0,0,0,0,0,0,0x80,0xfe,0};
        if (bios) {
            data[32] = 0x20;
            data[33] = 0;
            data[34] = 0xe0;
        }
        Player p;
        p.add_standard();
        p.probe(data);
        vgm_player_program_options opt{};
        opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
        opt.duration_ms = 10;
        p.open_program(p.options(),opt);
        std::vector<float> pcm(1024);
        if (bios) {
            EXPECT_THROW((void)p.pull(pcm),PlayerError);
        } else {
            EXPECT_EQ(p.pull(pcm),480u);
            EXPECT_EQ(p.pull(pcm),0u);
        }
    }
}
#endif
TEST(PlayerApi, KssProbeAndExecution) {
    // The selected song becomes the channel A level via WRTPSG.
    std::vector<uint8_t> data{'K','S','S','X',0,64,18,0,0,64,17,64,0,0,16,4};
    data.resize(32);
    data[26] = 15;
    data[28] = 1;
    data.insert(data.end(), {0x5f,0x3e,8,0xcd,0x93,0,0x3e,0,0xd3,0xa0,0x3e,125,0xd3,0xa1,0,0,0xc9,0xc9});
    for (unsigned minor = 0; minor < 6; ++minor) {
        auto api = vgm_get_player_api(1, minor);
        ASSERT_NE(api, nullptr);
        vgm_player* p{};
        ASSERT_EQ(VGM_OK, api->create(&p));
        EXPECT_NE(VGM_OK, api->probe(p, {data.data(), data.size()}, VGM_PLAYER_COMPAT, nullptr));
        api->destroy(p);
    }
    Player p;
    p.add_standard();
    p.probe(data);
    EXPECT_EQ(VGM_PLAYER_FORMAT_KSS, p.format_info().format);
    EXPECT_EQ(16u, p.program_info().count);
    EXPECT_EQ(1789773u, p.chip(0).clock_hz);
    auto v = p.volume(0);
    EXPECT_EQ(0u, v.raw_modifier);
    EXPECT_EQ(VGM_VOLUME_ABSOLUTE, v.main_mode);
    EXPECT_DOUBLE_EQ(std::exp2(1./16), v.main);
    EXPECT_EQ(v.main, v.effective_main);
    EXPECT_THROW(p.open(), PlayerError);
    vgm_player_program_options opt{};
    opt.fields = VGM_PROGRAM_SONG | VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
    opt.duration_ms = 50;
    opt.song = 16;
    EXPECT_THROW(p.open_program(p.options(), opt), PlayerError);
    opt.song = 15;
#ifdef TEST_KSS_AY
    p.open_program(p.options(), opt);
    EXPECT_EQ(15u, p.program_info().selected);
    std::vector<float> pcm(4800), split(4800);
    ASSERT_EQ(2400u, p.pull(pcm));
    ASSERT_TRUE(std::ranges::any_of(pcm, [](float x) { return x != 0; }));
    p.seek(1000);
    ASSERT_EQ(1400u, p.pull(split));
    EXPECT_TRUE(std::equal(pcm.begin()+2000, pcm.end(), split.begin()));
    constexpr std::string_view row = "tone.kss,15,Test,0.01,,0";
    auto list = Playlist::parse({reinterpret_cast<const uint8_t*>(row.data()), row.size()}, VGM_M3U8);
    Player stream;
    stream.add_standard();
    stream.probe(data);
    auto options = stream.options();
    options.loop_mode = VGM_PLAYER_UNBOUNDED;
    EXPECT_THROW(stream.open_entry(options, list, 0, opt), PlayerError);
    stream.open_entry(options, list, 0);
    auto times = stream.program_info();
    EXPECT_TRUE(times.unbounded);
    EXPECT_EQ(times.duration_source, VGM_TIME_ABSENT);
    EXPECT_EQ(times.fade_source, VGM_TIME_ABSENT);
    // A finite SRC tail is zero-padded. Compare against direct playback with the same unbounded horizon.
    Player direct;
    direct.add_standard();
    direct.probe(data);
    vgm_player_program_options selector{};
    selector.fields = VGM_PROGRAM_SONG;
    selector.song = 15;
    direct.open_program(options, selector);
    std::vector<float> reference(4800);
    ASSERT_EQ(2400u, direct.pull(reference));
    ASSERT_EQ(2400u, stream.pull(split));
    EXPECT_EQ(reference, split);
    stream.seek(1000);
    ASSERT_EQ(1400u, stream.pull(std::span(split).first(2800)));
    EXPECT_TRUE(std::equal(reference.begin()+2000, reference.end(), split.begin()));

    data[28] = 0;
    Player other;
    other.add_standard();
    other.probe(data);
    other.open_program(other.options(), opt);
    ASSERT_EQ(20u, other.pull(std::span(split).first(40)));
    ASSERT_EQ(2380u, other.pull(std::span(split).subspan(40)));
    for (size_t i = 0; i < pcm.size(); ++i)
        ASSERT_NEAR(split[i] * v.main, pcm[i], 1e-7);
#else
    try {
        p.open_program(p.options(), opt);
        FAIL() << "Missing CPU or AY core";
    } catch (const PlayerError& e) {
        EXPECT_EQ(VGM_UNSUPPORTED, e.diagnostic().status);
    }
#endif
}
#ifdef TEST_KSS_SCC
TEST(PlayerApi, KssSccWaveSharingAndGain) {
    auto play = [](unsigned wave, int gain) {
        std::vector<uint8_t> data{'K','S','S','X',0,64,0,0,0,64,0,64,0,0,16,0};
        data.resize(32);
        data[29] = uint8_t(gain);
        auto write = [&](unsigned a, uint8_t v) {
            data.insert(data.end(), {0x3e,v,0x32,uint8_t(a),uint8_t(a >> 8)});
        };
        for (unsigned i = 0; i < 32; ++i)
            write(wave+i, i < 16 ? 156 : 100);
        const unsigned base = wave < 0xb800 ? 0x9880 : 0xb8a0;
        write(base+8,125);
        write(base+9,0);
        write(base+14,15);
        write(base+15,16);
        data[10] = uint8_t(data.size()-32);
        data.insert(data.end(), {0xc9,0xc9});
        data[6] = uint8_t(data.size()-32);
        Player p;
        p.add_standard();
        p.probe(data);
        constexpr vgm_player_key key{VGM_CHIP_SCC,0};
        EXPECT_EQ(p.chip(1).key.chip, key.chip);
        EXPECT_EQ(p.volume(0).main, 1.);
        EXPECT_EQ(p.volume(1).main, std::exp2(gain/16.));
        vgm_player_program_options opt{};
        opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
        opt.duration_ms = 50;
        p.open_program(p.options(), opt);
        EXPECT_EQ(p.voice_count(key), 5u);
        p.enable_peaks(key, true);
        std::vector<float> pcm(4800);
        EXPECT_EQ(p.pull(pcm), 2400u);
        EXPECT_EQ(p.voice_peak(key,4).peak[0] > 0, wave != 0xb860);
        return pcm;
    };
    auto shared = play(0x9860,0);
    EXPECT_TRUE(std::ranges::any_of(shared, [](float x){ return x != 0; }));
    EXPECT_EQ(shared, play(0xb880,0));
    EXPECT_EQ(play(0xb860,0), std::vector<float>(4800));
    auto half = play(0xb880,-16);
    for (size_t i = 0; i < shared.size(); ++i)
        ASSERT_EQ(half[i], shared[i] * .5f);
}
#endif
#if defined(TEST_KSS_AY) && defined(ORIGINAL_OPLL_DIR)
TEST(PlayerApi, KssFmpacMelodyAndRhythm) {
    std::ifstream file(ORIGINAL_OPLL_DIR "/ym2413.bin", std::ios::binary);
    Bytes bank(std::istreambuf_iterator<char>(file), {});
    ASSERT_EQ(bank.size(), 144u);
    for (auto id : {"emu2413", "ymfm.opll"}) {
        for (bool rhythm : {false,true}) {
            Bytes data{'K','S','S','X',0,64,0,0,0,64,0,64,0,0,16,5};
            data.resize(32);
            data[30] = 0xf0;
            auto reg = [&](uint8_t a, uint8_t v) {
                data.insert(data.end(), {0x3e,a,0xd3,0x7c,0x3e,v,0xd3,0x7d});
            };
            if (rhythm) {
                reg(0x16,89);
                reg(0x26,9);
                reg(0x0e,0x30);
            } else {
                reg(0x30,16);
                reg(0x10,89);
                reg(0x20,0x19);
            }
            data[10] = uint8_t(data.size()-32);
            data.insert(data.end(), {0xc9,0xc9});
            data[6] = uint8_t(data.size()-32);
            std::vector<float> pcm(4800), other(4800);
            for (bool external : {false,true}) {
                Player p;
                p.add_standard();
                p.probe(data);
                p.choose({VGM_CHIP_YM2413,0}, id);
                EXPECT_EQ(p.required_bank(), VGM_PLAYER_YM2413);
                EXPECT_EQ(p.volume(1).main, .5);
                vgm_player_program_options opt{};
                opt.fields = VGM_PROGRAM_DURATION | VGM_PROGRAM_FADE;
                opt.duration_ms = 50;
                auto o = p.options();
                o.opll_bank = {bank.data(),143};
                EXPECT_THROW(p.open_program(o,opt), PlayerError);
                o.opll_bank = {bank.data(),144};
                o.opll_rhythm = {bank.data()+120,24};
                EXPECT_THROW(p.open_program(o,opt), PlayerError);
                o.opll_rhythm = {};
                p.open_program(external ? o : p.options(), opt);
                EXPECT_EQ(p.pull(external ? other : pcm), 2400u);
            }
            EXPECT_TRUE(std::ranges::any_of(pcm, [](float x){ return x != 0; }));
            EXPECT_EQ(pcm,other);
        }
    }
}
#endif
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
    ASSERT_EQ(offsetof(vgm_player_api_v1, format_info), current->struct_size);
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
    EXPECT_EQ(VGM_INVALID_ARGUMENT, pcm->identify_copy(VGM_PCM_RF_SIGN_MAGNITUDE, data, 5, &key));
    for (unsigned f : {1u,2u,3u,4u,VGM_PLAYER_PCM_SPC_BRR,VGM_PLAYER_PCM_PSX_ADPCM})
        EXPECT_EQ(VGM_OK, pcm->identify_copy(f, data, 5, &key));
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
TEST(PlayerApi, S98FormatAndOldProbeContracts) {
    Bytes input(32);
    put(input, 0, 0x33383953);
    put(input, 20, 32);
    input.insert(input.end(), {0xff, 0xfd});
    for (unsigned minor = 0; minor <= VGM_PLAYER_MINOR; ++minor) {
        const auto* api = vgm_get_player_api(1, minor);
        ASSERT_NE(nullptr, api);
        vgm_player* p{};
        ASSERT_EQ(VGM_OK, api->create(&p));
        std::unique_ptr<vgm_player, decltype(api->destroy)> owner(p, api->destroy);
        vgm_player_format_info f{sizeof(f), 0, 0, 0};
        if (minor >= 5) {
            ASSERT_EQ(minor == 5 ? offsetof(vgm_player_api_v1, program_info) : sizeof(*api), api->struct_size);
            ASSERT_NE(nullptr, api->format_info);
            EXPECT_EQ(VGM_INVALID_ARGUMENT, api->format_info(p, &f));
        }
        auto rc = api->probe(p, {input.data(), input.size()}, VGM_PLAYER_STRICT, nullptr);
        if (minor < 5) {
            EXPECT_NE(VGM_OK, rc);
            EXPECT_EQ(VGM_OK, api->probe(p, {gzip.data(), gzip.size()}, VGM_PLAYER_STRICT, nullptr));
            continue;
        }
#ifdef VGM_DISABLE_S98
        EXPECT_NE(VGM_OK, rc);
        EXPECT_EQ(VGM_OK, api->probe(p, {gzip.data(), gzip.size()}, VGM_PLAYER_STRICT, nullptr));
#else
        ASSERT_EQ(VGM_OK, rc);
        EXPECT_EQ(VGM_INVALID_ARGUMENT, api->format_info(p, nullptr));
        --f.struct_size;
        EXPECT_EQ(VGM_INVALID_ARGUMENT, api->format_info(p, &f));
        f.struct_size = sizeof(f);
        ASSERT_EQ(VGM_OK, api->format_info(p, &f));
        EXPECT_EQ(VGM_PLAYER_FORMAT_S98, f.format);
        EXPECT_EQ(3u, f.format_version);
        EXPECT_EQ(0u, f.reserved);
#endif
    }
#ifndef VGM_DISABLE_S98
    Player s98;
    s98.probe(input);
    EXPECT_EQ(0u, s98.info().version);
    EXPECT_EQ(441u, s98.info().ticks);
    EXPECT_EQ(VGM_PLAYER_FORMAT_S98, s98.format_info().format);
    input[3] = '1';
    Player original;
    original.probe(input);
    EXPECT_EQ(1u, original.format_info().format_version);
    EXPECT_EQ(original.volume(0).effective_ssg, .25);
    input[3] = '3';
    put(input, 16, 34);
    for (const auto* system : {"NEC PC-8801", "NEC PC-9801"}) {
        auto tagged = input;
        const auto tags = std::string("[S98]\ntitle=PC-88\nsystem=") + system + "\n";
        tagged.insert(tagged.end(), tags.begin(), tags.end());
        tagged.push_back(0);
        Player p;
        p.probe(tagged);
        EXPECT_EQ(p.volume(0).effective_ssg, std::string_view(system)=="NEC PC-8801" ? .5 : .25);
    }
#endif
    Player vgz;
    vgz.probe(gzip);
    EXPECT_EQ(VGM_PLAYER_FORMAT_VGM, vgz.format_info().format);
    EXPECT_EQ(0x150u, vgz.format_info().format_version);
}
TEST(PlayerApi, NegotiationAndShortBuffers) {
    EXPECT_EQ(nullptr, vgm_get_player_api(2, 0));
    for (unsigned minor : {VGM_PLAYER_MINOR + 1u, 99u})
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
    EXPECT_EQ(compat.volume(0).effective_ssg, .125);
    EXPECT_EQ(compat.volume(1).ssg, .25);
    EXPECT_EQ(compat.volume(1).effective_ssg, .5);
    EXPECT_EQ(compat.volume(2).effective_ssg, .5);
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

TEST(PlayerApi, NesTrianglePeakIsIndependentOfLevel) {
    auto bytes = file({0xb4,0x15,4, 0xb4,8,0xff, 0xb4,10,99, 0xb4,11,0,
                       0x61,0x22,0x56,0x66}, 0x171, 256);
    put(bytes, 0x84, 1789773);
    put(bytes, 24, 22050);
    Player p;
    p.add_standard();
    p.probe(bytes);
    p.open();
    const auto k = p.track(0).key;
    std::vector<float> pcm(8192), reference(8192);
    ASSERT_EQ(p.pull(reference), 4096u);
    p.enable_peaks(k, true);
    EXPECT_EQ(p.voice_peak(k, 2).state, VGM_PEAK_EMPTY);
    ASSERT_EQ(p.pull(pcm), 4096u);
    const auto s = p.voice_state(k, 2);
    EXPECT_TRUE(s.valid_fields & VGM_VOICE_FREQUENCY);
    EXPECT_FALSE(s.valid_fields & VGM_VOICE_LEVEL);
    EXPECT_EQ(p.voice_peak(k, 2).peak[0], 255.f / 256);
    p.voice_control(k, 2, VGM_PLAYER_MUTE, true);
    p.clear_peaks(k);
    ASSERT_EQ(p.pull(pcm), 4096u);
    EXPECT_EQ(p.voice_peak(k, 2).peak[0], 0.f);
    p.voice_control(k, 2, VGM_PLAYER_MUTE, false);
    p.seek(0);
    ASSERT_EQ(p.pull(pcm), 4096u);
    EXPECT_EQ(pcm, reference);
    EXPECT_EQ(p.voice_peak(k, 2).peak[0], 255.f / 256);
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
        constexpr vgm_player_key nes{VGM_CHIP_NES_APU, 0};
        ASSERT_EQ(peaks->count(p, nes, &n), VGM_OK);
        EXPECT_EQ(n, 5u);
        vgm_peak_info_v1 info{};
        info.struct_size = sizeof(info);
        EXPECT_EQ(peaks->info(p, nes, 5, &info), VGM_INVALID_ARGUMENT);
        EXPECT_EQ(peaks->count(p, {VGM_CHIP_PWM, 0}, &n), VGM_UNSUPPORTED);
        vgm_player_diagnostic d{};
        d.struct_size = sizeof(d);
        ASSERT_EQ(api->last_error(p, &d), VGM_OK);
        EXPECT_EQ(d.status, VGM_UNSUPPORTED);
        EXPECT_STREQ(d.message, "unsupported player operation");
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
