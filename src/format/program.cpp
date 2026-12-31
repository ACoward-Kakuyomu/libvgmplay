// SPDX-License-Identifier: MIT
#include "program.hpp"
#include "decoder.hpp"
#include <algorithm>

namespace vgm {
namespace {
bool virtual_name(std::string_view name) {
    if (name.find_first_of("\\:\0", 0, 3) != name.npos || !valid_utf8(name))
        return false;
    for (;;) {
        auto slash = name.find('/');
        auto part = name.substr(0, slash);
        if (part.empty() || part == "." || part == "..")
            return false;
        if (slash == name.npos)
            return true;
        name.remove_prefix(slash + 1);
    }
}
}

ProgramImage::ProgramImage(const ProgramSpec& s)
    : format(s.format), version(s.version), first(s.first), last(s.last), initial(s.initial),
      count(s.count), ram_(s.ram) {}

Result<ProgramImage> ProgramImage::probe(std::span<const uint8_t> bytes, const ProgramSpec& s,
                                         const Limits& limits) {
    if (bytes.empty() || s.first > s.initial || s.initial > s.last ||
        (s.count && (!*s.count || *s.count > uint64_t(s.last) - s.first + 1)))
        return Diagnostic{ErrorCode::invalid_input, "invalid program image or song range", {}, {}};
    if (s.resources.size() > 64 || s.ram > limits.memory)
        return Diagnostic{ErrorCode::overflow, "program RAM or resource count limit", {}, {}};
    auto free = limits.memory - s.ram;
    if (s.queue_bytes > free)
        return Diagnostic{ErrorCode::overflow, "machine queue limit", {}, {}};
    free -= s.queue_bytes;
    for (size_t i = 0; i < s.resources.size(); ++i) {
        auto name = s.resources[i];
        if (name.size() > free)
            return Diagnostic{ErrorCode::overflow, "resource name limit", {}, {}};
        free -= name.size();
        if (!virtual_name(name) || std::find(s.resources.begin(), s.resources.begin() + i, name)
                                      != s.resources.begin() + i)
            return Diagnostic{ErrorCode::invalid_input, "invalid or duplicate virtual name", {}, {}};
    }
    auto available = std::min({limits.input, limits.decoded, free});
    if (bytes.size() > available)
        return Diagnostic{ErrorCode::overflow, "program image limit", {}, {}};
    ProgramImage image(s);
    image.remaining_ = available - bytes.size();
    image.data_.assign(bytes.begin(), bytes.end());
    if (!s.resources.empty())
        image.resources_.reserve(64); // Keep borrowed names stable when more libraries are discovered.
    for (auto name : s.resources)
        image.resources_.push_back({std::string(name), {}, false});
    return image;
}

Result<ProgramImage::Resource*> ProgramImage::pending(std::string_view name, size_t required) {
    auto it = std::ranges::find(resources_, name, &Resource::name);
    if (it == resources_.end() || it->loaded)
        return Diagnostic{ErrorCode::invalid_input, "unknown or duplicate resource", {}, {}};
    if (required > remaining_)
        return Diagnostic{ErrorCode::overflow, "program resource limit", {}, {}};
    return &*it;
}

void ProgramImage::finish(Resource& entry) {
    remaining_ -= entry.data.size();
    entry.loaded = true;
}

Status ProgramImage::add(std::string_view name, std::span<const uint8_t> bytes) {
    auto slot = pending(name,bytes.size());
    if (auto* d = std::get_if<Diagnostic>(&slot)) return *d;
    auto& entry = *std::get<Resource*>(slot);
    entry.data.assign(bytes.begin(), bytes.end());
    finish(entry);
    return {};
}

size_t ProgramImage::missing() const {
    return std::ranges::count(resources_, false, &Resource::loaded);
}
}
