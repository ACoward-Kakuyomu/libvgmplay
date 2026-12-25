// SPDX-License-Identifier: MIT
#include <vgm/registry.hpp>
#include "abi_validation.hpp"
#include "opll_melody.hpp"
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <string_view>
namespace vgm {
const CoreId* Choices::requested(ChipKey key) const {
    for (auto* source : {&cli, &config}) {
        auto it = source->instance.find(key);
        if (it != source->instance.end())
            return &it->second;
    }
    for (auto* source : {&cli, &config}) {
        auto it = source->chip.find(key.id);
        if (it != source->chip.end())
            return &it->second;
    }
    return nullptr;
}
vgm_status Core::query_extension(uint32_t id, uint32_t major, uint32_t minor, const void** out) const {
    if (!out)
        return VGM_INVALID_ARGUMENT;
    *out = nullptr;
    auto* api = factory.api;
    if (api->struct_size < sizeof(*api) || !api->query_extension)
        return VGM_UNSUPPORTED;
    const void* table{};
    auto rc = api->query_extension(instance.get(), id, major, minor, &table);
    if (rc == VGM_OK) {
        if (!table)
            return VGM_CORE_ERROR;
        *out = table;
    }
    return rc;
}
Status Registry::add(vgm_get_plugin_api_fn entry, std::shared_ptr<void> module) {
    constexpr vgm_host_api_v1 host{sizeof(host), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0};
    auto* api = entry ? entry(host.abi_major, host.abi_minor, &host) : nullptr;
    if (abi::validate_api(api) != VGM_OK)
        return Diagnostic{ErrorCode::unsupported, "incompatible plugin API", {}, {}};
    auto count = api->core_count();
    if (!count)
        return Diagnostic{ErrorCode::invalid_input, "plugin has no cores", {}, {}};
    std::vector<Factory> pending;
    for (uint32_t i = 0; i < count; i++) {
        vgm_core_descriptor_v1 d{};
        d.struct_size = sizeof(d);
        if (api->describe(i, &d) != VGM_OK || abi::validate_descriptor(*api, d) != VGM_OK)
            return Diagnostic{ErrorCode::invalid_input, "invalid core descriptor", {}, {}};
        auto duplicate = [&](const Factory& f) {
            return std::string_view(d.core_id) == f.descriptor.core_id;
        };
        if (std::ranges::any_of(factories_, duplicate) || std::ranges::any_of(pending, duplicate))
            return Diagnostic{
                ErrorCode::invalid_input, std::string("duplicate core ID: ") + d.core_id, {}, {}};
        pending.push_back({module, api, i, d});
    }
    factories_.insert(factories_.end(), pending.begin(), pending.end());
    return {};
}
Result<Core> Registry::create(const ChipRequirement& req, const Choices& choices,
                              std::span<const vgm_config_option_v1> options) const {
    const auto key = req.chip;
    const auto invalid = Diagnostic{ErrorCode::invalid_input, "invalid chip configuration", {}, key};
    if (key.id > ChipId::ics2115 || key.instance > 1 || !req.clock_hz || options.size() > UINT32_MAX)
        return invalid;
    for (size_t i = 0; i < options.size(); ++i) {
        const auto& o = options[i];
        if (o.struct_size != sizeof(o) || o.reserved || (o.flags & ~uint32_t(VGM_OPTION_REQUIRED)) ||
            std::ranges::any_of(options.first(i), [&](auto& first) { return first.key == o.key; }))
            return invalid;
    }
    vgm_chip_config_v1 config{sizeof(config),
                              uint32_t(key.id),
                              uint32_t(req.variant),
                              key.instance,
                              req.clock_hz,
                              req.required_caps,
                              options.data(),
                              uint32_t(options.size()),
                              0};
    auto* id = choices.requested(key);
    std::vector<Diagnostic> warnings;
    for (const auto& f : factories_) {
        const auto& d = f.descriptor;
        if (id ? id->value != d.core_id : bool(f.module))
            continue;
        if (!id && std::ranges::none_of(std::span(d.support, d.support_count),
                                        [&](auto& s) { return s.chip_id == config.chip_id; }))
            continue;
        // A paired PSG and two ordinary PSGs have different port contracts.
        if (!id && key.id == ChipId::sn76489 &&
            ((std::string_view(d.core_id) == "mame.t6w28" && config.variant != VGM_VARIANT_T6W28) ||
             (std::string_view(d.core_id) == "emu76489" && config.variant == VGM_VARIANT_T6W28)))
            continue;
        Diagnostic failure{ErrorCode::unsupported,
                           std::string(d.core_id) + ": incompatible variant or capabilities",
                           {},
                           key};
        config.required_caps = req.required_caps;
        if (needs_opll_melody(key, d.core_id))
            config.required_caps |= VGM_CAP_ROM;
        if (abi::supports(d, config)) {
            vgm_instance* raw = nullptr;
            auto rc = f.api->create(f.index, &config, &raw);
            Core core{f, {rc == VGM_OK ? raw : nullptr, Destroy{f.module, f.api->destroy}}, {}, {}};
            core.format.struct_size = sizeof(core.format);
            if (rc == VGM_OK && raw && f.api->get_pcm_format(raw, &core.format) == VGM_OK &&
                abi::validate_pcm_format(core.format) == VGM_OK) {
                core.warnings = std::move(warnings);
                return core;
            }
            failure.code = rc == VGM_UNSUPPORTED ? ErrorCode::unsupported : ErrorCode::core_failure;
            failure.message = std::string(d.core_id) +
                              (rc == VGM_OK && raw ? ": invalid PCM format"
                                                   : ": create failed (status " + std::to_string(rc) + ")");
            if (!f.module && rc == VGM_UNSUPPORTED) {
                const std::string_view name = d.core_id;
                for (const auto& o : options) {
                    if (o.key != VGM_CONFIG_CHIP_FLAGS)
                        continue;
                    if (name == "emu76489") {
                        std::ostringstream detail;
                        detail << " (feedback=0x" << std::hex << std::setfill('0') << std::setw(4)
                               << (o.value & 0xffff) << ", width=" << std::dec << ((o.value >> 16) & 255)
                               << ", flags=0x" << std::hex << std::setw(2) << ((o.value >> 24) & 255) << ")";
                        failure.message += detail.str();
                        continue;
                    }
                    if (name != "ymfm.opna" && name != "ymfm.opn")
                        continue;
                    const bool opna = name == "ymfm.opna";
                    if (o.value <= (opna ? 3u : 1u))
                        continue;
                    std::ostringstream detail;
                    detail << " (unsupported SSG flags 0x" << std::hex << std::setw(2) << std::setfill('0')
                           << o.value
                           << (opna ? " at 0x7B, only Legacy Output and Single Output are supported)"
                                    : " at 0x7A, three SSG outputs, only Legacy Output is supported)");
                    failure.message += detail.str();
                }
            }
        }
        if (id)
            return failure;
        warnings.push_back(std::move(failure));
    }
    if (!warnings.empty())
        return warnings.back();
    return Diagnostic{
        ErrorCode::unsupported, id ? "unknown core: " + id->value : "no builtin for chip", {}, key};
}
} // namespace vgm
