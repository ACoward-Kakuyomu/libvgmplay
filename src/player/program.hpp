// SPDX-License-Identifier: MIT
#pragma once
#include "../format/kss.hpp"
#include "../format/hes.hpp"
#include "../format/nsf.hpp"
#include "../format/spc.hpp"
#include "../format/psf.hpp"
#include "../format/mdx.hpp"
#include "../format/fmp.hpp"
#include "../format/zmd.hpp"
#include "../format/zmd3.hpp"
#include "../machine/machine.hpp"

namespace vgm {
struct ProgramSong {
    std::optional<uint64_t> duration, fade;
    std::string_view title{};
    std::optional<uint32_t> type{};
};
struct Program {
    std::variant<ProgramImage, KssImage, HesImage, NsfImage, SpcImage, PsfImage, MdxImage, FmpImage, ZmdImage, Zmd3Image> source;
    ProgramImage& image() {
        if (auto* k = std::get_if<KssImage>(&source))
            return k->image;
        if (auto* h = std::get_if<HesImage>(&source))
            return h->image;
        if (auto* n = std::get_if<NsfImage>(&source))
            return n->image;
        if (auto* s = std::get_if<SpcImage>(&source))
            return s->image;
        if (auto* p = std::get_if<PsfImage>(&source))
            return p->image;
        if (auto* m = std::get_if<MdxImage>(&source))
            return m->image;
        if (auto* f = std::get_if<FmpImage>(&source))
            return f->image;
        if (auto* z = std::get_if<ZmdImage>(&source))
            return z->image;
        if (auto* z = std::get_if<Zmd3Image>(&source))
            return z->image;
        return std::get<ProgramImage>(source);
    }
    ProgramSong (*metadata)(const Program&, uint32_t song);
    Result<ProgramRender> (*prepare)(const Program&, uint32_t song, const Limits&);
    Limits limits;
    std::optional<ScoreTime> score{};
    ProgramSong song(uint32_t id) const {
        auto s = metadata(*this,id);
        if (score) {
            s.duration = score->ms;
            if (score->faded) s.fade = 0;
        }
        return s;
    }
};
// No match delegates to the existing log parser. A recognized error is final.
std::optional<Result<Program>> probe_program(std::span<const uint8_t>, Mode, const Limits&, Song& layout);
}
