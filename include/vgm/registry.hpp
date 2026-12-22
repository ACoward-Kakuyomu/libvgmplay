// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/plugin_api.h>
#include <vgm/types.hpp>
#include <filesystem>
#include <map>
#include <memory>
#include <vector>
namespace vgm {
struct Overrides {
    std::map<ChipId, CoreId> chip;
    std::map<ChipKey, CoreId> instance;
};
struct Choices {
    Overrides cli, config;
    const CoreId* requested(ChipKey key) const;
};
struct Factory {
    std::shared_ptr<void> module;
    const vgm_plugin_api_v1* api;
    uint32_t index;
    vgm_core_descriptor_v1 descriptor;
};
struct Destroy {
    std::shared_ptr<void> module;
    decltype(vgm_plugin_api_v1::destroy) destroy;
    void operator()(vgm_instance* p) const noexcept { destroy(p); }
};
struct Core {
    Factory factory;
    std::unique_ptr<vgm_instance, Destroy> instance;
    vgm_status query_extension(uint32_t id, uint32_t major, uint32_t minor, const void** out) const;
    vgm_pcm_format_v1 format;
    std::vector<Diagnostic> warnings;
};
class Registry {
  public:
    Status add_standard();
    Status add_builtin(vgm_get_plugin_api_fn entry) { return add(entry, {}); }
    Status load(const std::filesystem::path& trusted_absolute_path);
    std::span<const Factory> factories() const { return factories_; }
    Result<Core> create(const ChipRequirement&, const Choices& choices = {},
                        std::span<const vgm_config_option_v1> options = {}) const;

  private:
    Status add(vgm_get_plugin_api_fn, std::shared_ptr<void> module);
    std::vector<Factory> factories_;
    std::vector<std::filesystem::path> paths_;
};
} // namespace vgm
