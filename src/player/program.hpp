// SPDX-License-Identifier: MIT
#pragma once
#include "../format/kss.hpp"
#include "../format/hes.hpp"
#include "../format/nsf.hpp"
#include "../format/spc.hpp"
#include "../format/psf.hpp"
#include "../machine/machine.hpp"

namespace vgm {
struct ProgramSong {
    std::optional<uint64_t> duration, fade;
    std::string_view title{};
    std::optional<uint32_t> type{};
};
struct Program {
    std::variant<ProgramImage, KssImage, HesImage, NsfImage, SpcImage, PsfImage> source;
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
        return std::get<ProgramImage>(source);
    }
    ProgramSong (*metadata)(const Program&, uint32_t song);
    Result<ProgramRender> (*prepare)(const Program&, uint32_t song, const Limits&);
    Limits limits;
};
// No match delegates to the existing log parser. A recognized error is final.
std::optional<Result<Program>> probe_program(std::span<const uint8_t>, Mode, const Limits&, Song& layout);
}
