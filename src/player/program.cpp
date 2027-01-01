// SPDX-License-Identifier: MIT
#include "program.hpp"
#include <vgm/player.h>
#include "../machine/kss_machine.hpp"
#include "../machine/hes.hpp"
#include "../machine/mdx.hpp"
#include "../machine/fmp.hpp"
#include "../machine/zmd.hpp"
#include "../machine/zmd3.hpp"
#include <algorithm>
#include "../machine/nsf.hpp"
#include "../machine/spc/machine.hpp"
#ifdef VGM_ENABLE_PSF1
#include "../machine/psx/machine.hpp"
#endif

namespace vgm {
namespace {
Result<ProgramRender> prepare_spc(const Program& program, uint32_t, const Limits& limits) {
#ifdef VGM_ENABLE_SPC
    return start_spc(std::get<SpcImage>(program.source),limits);
#else
    (void)program;
    (void)limits;
    return Diagnostic{ErrorCode::unsupported,"SPC execution disabled at build time",{},{}};
#endif
}

Result<ProgramRender> prepare_nsf(const Program& program, uint32_t song, const Limits& limits) {
#ifdef VGM_ENABLE_NSF
    return start_nsf(std::get<NsfImage>(program.source),song,limits);
#else
    (void)program;
    (void)song;
    (void)limits;
    return Diagnostic{ErrorCode::unsupported, "NSF execution disabled at build time", {}, {}};
#endif
}

Result<ProgramRender> prepare_hes(const Program& program, uint32_t song, const Limits& limits) {
#ifdef VGM_ENABLE_HES
    auto started = start_hes(std::get<HesImage>(program.source), song, limits);
    if (auto* d = std::get_if<Diagnostic>(&started))
        return *d;
    return ProgramRender{std::get<std::unique_ptr<Machine>>(std::move(started)), {}, 0, 0};
#else
    (void)program;
    (void)song;
    (void)limits;
    return Diagnostic{ErrorCode::unsupported, "HES execution disabled at build time", {}, {}};
#endif
}

ProgramSong metadata(const Program& program, uint32_t id) {
    const auto& songs = std::get<KssImage>(program.source).songs;
    auto it = songs.find(id);
    if (it == songs.end())
        return {};
    const auto& s = it->second;
    return {s.duration,s.fade,s.title,s.type};
}

Result<ProgramRender> prepare(const Program& program, uint32_t song, const Limits& limits) {
#ifdef VGM_ENABLE_KSS
    const auto& k = std::get<KssImage>(program.source);
    auto started = start_kss(k, song, limits);
    if (auto* d = std::get_if<Diagnostic>(&started))
        return *d;
    return ProgramRender{std::get<std::unique_ptr<Machine>>(std::move(started)), {}, 0, 0,
                         k.gains, ChipKey{ChipId::scc, 0}};
#else
    (void)program;
    (void)song;
    (void)limits;
    return Diagnostic{ErrorCode::unsupported, "KSS execution disabled at build time", {}, {}};
#endif
}
}
std::optional<Result<Program>> probe_program(std::span<const uint8_t> data, Mode mode, const Limits& limits,
                                             Song& layout) {
#if defined(VGM_ENABLE_MDX) || defined(VGM_ENABLE_FMP) || defined(VGM_ENABLE_ZMD)
    auto measure = [&](auto&& machine) -> std::optional<ScoreTime> {
        if (auto* m = std::get_if<std::unique_ptr<Machine>>(&machine)) {
            if (auto time = (*m)->measure_score(std::min(limits.commands,Limits{}.commands)))
                return time;
        }
        // A rejected score already carries its more specific probe diagnostic.
        if (std::ranges::any_of(layout.warnings,[](const auto& d){ return d.code==ErrorCode::unsupported; }))
            return {};
        layout.warnings.push_back({ErrorCode::unsupported,"score duration unavailable, using default timing",{},{}});
        return {};
    };
#endif
    if (data.size()>=7 && (data[0]==16 || data[0]==26) &&
        std::string_view(reinterpret_cast<const char*>(data.data()+1),6)=="ZmuSiC") {
#ifdef VGM_ENABLE_ZMD
        auto devices=[&](bool fm, bool pcm) {
            if (fm) layout.chips.push_back({{ChipId::ym2151,0},Variant::standard,4000000,VGM_CAP_REG8});
            if (pcm) {
                layout.metadata.oki_flags=6;
                layout.chips.push_back({{ChipId::okim6258,0},Variant::standard,4000000,
                                        VGM_CAP_REG8|VGM_CAP_RUNTIME_CLOCK|VGM_CAP_STEREO});
            }
        };
        auto metadata_zmd=[](const Program&, uint32_t) { return ProgramSong{}; };
        auto prepare_zmd=[](const Program& p, uint32_t, const Limits& caps) -> Result<ProgramRender> {
            auto* v2=std::get_if<ZmdImage>(&p.source);
            auto m=v2 ? start_zmd2(*v2,caps) : start_zmd3(std::get<Zmd3Image>(p.source),caps);
            if (auto d=std::get_if<Diagnostic>(&m)) return *d;
            return ProgramRender{std::get<std::unique_ptr<Machine>>(std::move(m)),{},0,0};
        };
        if (data[0]==16) {
            auto parsed=probe_zmd2(data,limits);
            if (auto d=std::get_if<Diagnostic>(&parsed)) return *d;
            auto& m=std::get<ZmdImage>(parsed);
            if (m.unsupported) layout.warnings.push_back(*m.unsupported);
            devices(std::ranges::any_of(m.tracks,[](const auto& t){return t.channel<8;}),m.pcm);
            auto time=measure(start_zmd2(m,limits,true));
            return Program{std::move(m),metadata_zmd,prepare_zmd,limits,time};
        }
        auto parsed=probe_zmd3(data,limits);
        if (auto d=std::get_if<Diagnostic>(&parsed)) return *d;
        auto& m=std::get<Zmd3Image>(parsed);
        bool fm=false, pcm=false;
        for (auto& t:m.tracks) {
            if (!t.active) continue;
            if (!t.type && t.channel<8) fm=true;
            else if (t.type==1 && !pcm && !t.channel && !t.no_off) pcm=true;
            else layout.warnings.push_back({ErrorCode::unsupported,"unsupported ZMD3 device or channel",
                                            FilePosition{t.start,0,0},{}});
        }
        devices(fm,pcm);
        auto time=measure(start_zmd3(m,limits,true));
        return Program{std::move(m),metadata_zmd,prepare_zmd,limits,time};
#else
        return Diagnostic{ErrorCode::unsupported,"ZMD disabled at build time",{},{}};
#endif
    }
    if (data.size() >= 3 && data[0]=='P' && data[1]=='S' && data[2]=='F') {
        auto result = probe_psf(data, mode, limits);
        if (auto* d = std::get_if<Diagnostic>(&result))
            return *d;
        auto& s = std::get<PsfImage>(result);
        layout.warnings = std::move(s.warnings);
        layout.chips.push_back({{ChipId::spu,0},Variant::standard,33868800,0});
        return Program{std::move(s), [](const Program& p, uint32_t) {
            const auto& t = std::get<PsfImage>(p.source);
            return ProgramSong{t.duration,t.fade,t.title,{}};
        }, [](const Program& owner, uint32_t, const Limits& caps) -> Result<ProgramRender> {
#ifdef VGM_ENABLE_PSF1
            const auto& image = std::get<PsfImage>(owner.source);
            for (uint32_t i = 0; i < image.image.resource_count(); ++i)
                if (!image.image.supplied(i))
                    return Diagnostic{ErrorCode::invalid_input,
                                      "missing PSF resource: " + std::string(image.image.name(i)), {}, {}};
            const auto used = image.image.bytes().size() + image.image.ram_bytes();
            if (used > caps.memory || sizeof(psx::Console) + 524288 > caps.memory - used)
                return Diagnostic{ErrorCode::overflow,"PSF machine memory limit",{},{}};
            constexpr ChipKey key{ChipId::spu,0};
            return ProgramRender{std::make_unique<psx::Console>(image,caps.same_tick),
                SynchronousTrack{key,{sizeof(vgm_pcm_format_v1),2,44100,1,
                                      {VGM_OUTPUT_LEFT,VGM_OUTPUT_RIGHT}}},0,0,{{key,image.volume}}};
#else
            (void)owner;
            (void)caps;
            return Diagnostic{ErrorCode::unsupported,"PSF1 execution disabled at build time",{},{}};
#endif
        }, limits};
    }
    if (data.size() >= 8 && std::string_view(reinterpret_cast<const char*>(data.data()),8) == "SNES-SPC") {
        auto result = probe_spc(data, mode, limits);
        if (auto* d = std::get_if<Diagnostic>(&result))
            return *d;
        auto& s = std::get<SpcImage>(result);
        layout.warnings = std::move(s.warnings);
        layout.chips.push_back({{ChipId::s_dsp,0},Variant::standard,1024000,0});
        return Program{std::move(s), [](const Program& p, uint32_t) {
            const auto& t = std::get<SpcImage>(p.source).tags;
            return ProgramSong{t.duration,t.fade,t.title,{}};
        }, prepare_spc, limits};
    }
    if (data.size() >= 4 && data[0] == 'N') {
        if (data[1] == 'S' && data[2] == 'F' && data[3] == 'E')
            return Diagnostic{ErrorCode::unsupported, "unsupported NSFe", {}, {}};
        if (data[1] == 'E' && data[2] == 'S' && data[3] == 'M') {
            auto result = probe_nsf(data,limits);
            if (auto* d = std::get_if<Diagnostic>(&result))
                return *d;
            auto& n = std::get<NsfImage>(result);
            layout.chips.push_back({{ChipId::nes_apu,0}, Variant::standard,
                                    n.pal ? 1662607u : 1789773u, VGM_CAP_REG8});
            if (n.devices & 2)
                layout.chips.push_back({{ChipId::ym2413,0}, Variant(VGM_VARIANT_VRC7), 3579545, VGM_CAP_REG8});
            if (n.devices & 0x20) {
                layout.metadata.ay_flags = 0x10;
                layout.chips.push_back({{ChipId::ay8910,0}, Variant(VGM_VARIANT_YM2149),
                                        n.pal ? 1662607u : 1789773u, VGM_CAP_REG8});
            }
            return Program{std::move(n), [](const Program&, uint32_t) { return ProgramSong{}; },
                           prepare_nsf, limits};
        }
    }
    if (data.size() >= 4 && data[0] == 'H' && data[1] == 'E' && data[2] == 'S' && data[3] == 'M') {
        auto result = probe_hes(data, mode, limits);
        if (auto* d = std::get_if<Diagnostic>(&result))
            return *d;
        auto& h = std::get<HesImage>(result);
        layout.chips.push_back({{ChipId::huc6280, 0}, Variant::standard, 3579545, VGM_CAP_REG8});
        layout.warnings = std::move(h.warnings);
        return Program{std::move(h), [](const Program&, uint32_t) { return ProgramSong{}; },
                       prepare_hes, limits};
    }
    if (data.size() < 4 || data[0] != 'K' || data[1] != 'S' ||
        !((data[2] == 'C' && data[3] == 'C') || (data[2] == 'S' && data[3] == 'X'))) {
#ifdef VGM_ENABLE_FMP
        if (data.size()>=2 && data.size()<=65535) {
            const size_t pos = data[0] | (data[1]<<8);
            std::string_view bytes(reinterpret_cast<const char*>(data.data()),data.size());
            if (pos+3<=data.size() && bytes.substr(pos,3)=="FMC" &&
                !bytes.starts_with("Vgm ") && !bytes.starts_with("S98") && !bytes.starts_with("\x1f\x8b")) {
                auto parsed = inspect_fmp(data);
                if (auto* d = std::get_if<Diagnostic>(&parsed)) return *d;
                auto& f = std::get<FmpLayout>(parsed);
                ProgramSpec spec{VGM_PLAYER_FORMAT_FMP,f.version,0,0,0,1,0,{},sizeof(FmpImage)};
                for (auto& line : f.comments) spec.queue_bytes += line.size();
                std::optional<uint32_t> opna,ppz;
                if (std::ranges::any_of(f.sample_refs,[](auto x){return x!=0;})) {
                    if (f.pvi.empty())
                        return Diagnostic{ErrorCode::invalid_input,"missing FMP PVI declaration",{},{}};
                    if (f.pvi.find('.')==std::string::npos) f.pvi += ".PVI";
                    opna=0;
                    spec.resources.push_back(f.pvi);
                }
                if (!f.ppz.empty()) {
                    if (f.ppz.find('.')==std::string::npos) f.ppz += ".PVI";
                    if (opna && f.ppz==f.pvi) ppz=opna;
                    else {
                        ppz=uint32_t(spec.resources.size());
                        spec.resources.push_back(f.ppz);
                    }
                }
                auto image = ProgramImage::probe(data,spec,limits);
                if (auto* d = std::get_if<Diagnostic>(&image)) return *d;
                layout.chips.push_back({{ChipId::ym2608,0},Variant::standard,7987200,VGM_CAP_REG8|VGM_CAP_PORT});
                if (ppz)
                    layout.chips.push_back({{ChipId::ppz8,0},Variant::standard,7987200,0});
                if (mode==Mode::compatibility && f.z8x_hint && !f.pdzf && f.ppz.empty())
                    layout.warnings.push_back({ErrorCode::invalid_input,
                        "compatibility: extra FMP comment line, checking for Z8X notes",
                        FilePosition{f.z8x_hint,0,0},{}});
                FmpImage score{std::get<ProgramImage>(std::move(image)),std::move(f),mode,opna,ppz};
                auto time=measure(start_fmp(score,limits,true));
                return Program{std::move(score),
                    [](const Program& p, uint32_t) {
                        return ProgramSong{{},{},std::get<FmpImage>(p.source).layout.comments[0],{}};
                    }, [](const Program& p, uint32_t, const Limits& caps) -> Result<ProgramRender> {
                        const auto& fmp=std::get<FmpImage>(p.source);
                        auto m = start_fmp(fmp,caps);
                        if (auto* d = std::get_if<Diagnostic>(&m)) return *d;
                        ProgramRender render{std::get<std::unique_ptr<Machine>>(std::move(m)),{},0,0};
                        render.fmp_opna = true;
                        if (fmp.ppz_index)
                            render.synchronous = SynchronousTrack{{ChipId::ppz8,0},
                                {sizeof(vgm_pcm_format_v1),2,62400,1,{VGM_OUTPUT_LEFT,VGM_OUTPUT_RIGHT}}};
                        return render;
                    }, limits,time};
            }
        }
#endif
#ifdef VGM_ENABLE_MDX
        // MDX has no magic. Never reinterpret a signed log, even when corrupt.
        if (data.size() < 26 || data.size() > limits.input)
            return std::nullopt;
        std::string_view raw(reinterpret_cast<const char*>(data.data()),data.size());
        if (raw.starts_with("Vgm ") || raw.starts_with("S98") || raw.starts_with("\x1f\x8b"))
            return std::nullopt;
        auto title = raw.substr(0,raw.find('\0'));
        if (title.find("\r\n\x1a") == title.npos)
            return std::nullopt;
        auto parsed = probe_mdx(data,mode,limits);
        if (auto* d = std::get_if<Diagnostic>(&parsed))
            return *d;
        auto& m = std::get<MdxImage>(parsed);
        layout.warnings = std::move(m.warnings);
        if (m.unsupported) layout.warnings.push_back(*m.unsupported);
        layout.chips.push_back({{ChipId::ym2151,0},Variant::standard,4000000,VGM_CAP_REG8});
        if (m.pcm8)
            layout.chips.push_back({{ChipId::pcm8,0},Variant::standard,8000000,0});
        else if (m.used.any()) {
            layout.metadata.oki_flags = 6 | 8; // MDX: 4-bit input, divider 512, 12-bit output.
            layout.chips.push_back({{ChipId::okim6258,0},Variant::standard,4000000,
                                    VGM_CAP_REG8 | VGM_CAP_RUNTIME_CLOCK | VGM_CAP_STEREO});
        }
        auto scan=start_mdx(m,0,limits,true);
        auto time=measure(scan);
        if (auto* machine=std::get_if<std::unique_ptr<Machine>>(&scan)) {
            if (auto warning=(*machine)->take_warning()) {
                layout.warnings.push_back(std::move(*warning));
                m.warned_missing_instrument=true;
            }
        }
        return Program{std::move(m), [](const Program& p, uint32_t) {
            return ProgramSong{{},{},std::get<MdxImage>(p.source).title,{}};
        }, [](const Program& p, uint32_t song, const Limits& caps) -> Result<ProgramRender> {
            auto started = start_mdx(std::get<MdxImage>(p.source),song,caps);
            if (auto* d = std::get_if<Diagnostic>(&started))
                return *d;
            ProgramRender render{std::get<std::unique_ptr<Machine>>(std::move(started)),{},0,0};
            render.mdx_opm_retrigger = true;
            if (std::get<MdxImage>(p.source).pcm8)
                render.synchronous = SynchronousTrack{{ChipId::pcm8,0},
                    {sizeof(vgm_pcm_format_v1),2,62500,1,{VGM_OUTPUT_LEFT,VGM_OUTPUT_RIGHT}}};
            return render;
        }, limits,time};
#else
        return std::nullopt;
#endif
    }
    auto result = probe_kss(data, mode, limits);
    if (auto* d = std::get_if<Diagnostic>(&result))
        return *d;
    auto& k = std::get<KssImage>(result);
    layout.chips.push_back({{ChipId::ay8910, 0}, Variant::standard, 1789773, VGM_CAP_REG8});
    if (!k.ram_mode || k.banks)
        layout.chips.push_back({{ChipId::scc, 0}, Variant(VGM_VARIANT_SCC_PLUS), 3579545, VGM_CAP_PORT});
    if (k.fmpac)
        layout.chips.push_back({{ChipId::ym2413, 0}, Variant::standard, 3579545, VGM_CAP_REG8});
    layout.warnings = std::move(k.warnings);
    return Program{std::move(k), metadata, prepare, limits};
}
}
