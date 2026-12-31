// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/format.hpp>
#include <string_view>

namespace vgm {
// Borrowed output of a format-specific header parser. Selectors are zero based.
struct ProgramSpec {
    uint32_t format, version, first, last, initial;
    std::optional<uint32_t> count;
    size_t ram;
    std::vector<std::string_view> resources;
    size_t queue_bytes{}; // peak storage for pending machine actions
};

struct ProgramState {
    uint32_t song;
    std::vector<uint8_t> ram;
};

class ProgramImage {
public:
    static Result<ProgramImage> probe(std::span<const uint8_t>, const ProgramSpec&, const Limits&);
    Status add(std::string_view, std::span<const uint8_t>);
    size_t missing() const;
    size_t ram_bytes() const { return ram_; }
    uint32_t resource_count() const { return uint32_t(resources_.size()); }
    bool supplied(size_t i) const { return resources_[i].loaded; }
    std::span<const uint8_t> bytes() const { return data_; }
    std::string_view name(size_t i) const { return resources_[i].name; }
    std::span<const uint8_t> resource(size_t i) const { return resources_[i].data; }

    template<class Init>
    Result<ProgramState> start(std::optional<uint32_t> selection, Init&& initialize) const {
        const auto song = selection.value_or(initial);
        if (song < first || song > last)
            return Diagnostic{ErrorCode::invalid_input, "song selector out of range", {}, {}};
        for (const auto& entry : resources_)
            if (!entry.loaded)
                return Diagnostic{ErrorCode::invalid_input, "missing resource: " + entry.name, {}, {}};
        ProgramState state{song, std::vector<uint8_t>(ram_)};
        if (auto error = initialize(*this, state))
            return std::move(*error);
        return state;
    }
    uint32_t format, version, first, last, initial;
    std::optional<uint32_t> count;
private:
    friend struct PsfImage;
    friend struct MdxImage;
    explicit ProgramImage(const ProgramSpec&);
    struct Resource {
        std::string name;
        std::vector<uint8_t> data;
        bool loaded;
    };
    Result<Resource*> pending(std::string_view name, size_t required);
    void finish(Resource&);
    size_t ram_, remaining_{};
    std::vector<uint8_t> data_;
    std::vector<Resource> resources_;
};
}
