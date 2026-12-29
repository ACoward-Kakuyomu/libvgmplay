// SPDX-License-Identifier: MIT
#include "program.hpp"
#include <vgm/player.h>
#include "../machine/kss_machine.hpp"
#include "../machine/hes.hpp"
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
    if (data.size() >= 3 && data[0]=='P' && data[1]=='S' && data[2]=='F') {
        auto result = probe_psf(data, mode, limits);
        if (auto* d = std::get_if<Diagnostic>(&result))
            return *d;
        auto& s = std::get<PsfImage>(result);
        layout.warnings = std::move(s.warnings);
        layout.chips.push_back({{ChipId(VGM_PLAYER_SPU),0},Variant::standard,33868800,0});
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
            constexpr ChipKey key{ChipId(VGM_PLAYER_SPU),0};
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
        layout.chips.push_back({{ChipId(VGM_PLAYER_S_DSP),0},Variant::standard,1024000,0});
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
        !((data[2] == 'C' && data[3] == 'C') || (data[2] == 'S' && data[3] == 'X')))
        return std::nullopt;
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
